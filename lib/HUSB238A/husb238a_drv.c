/* husb238a_drv.c — HUSB238A USB PD 3.1 & EPR Sink driver */
#include "husb238a_drv.h"
#include "system_init.h"
#include <string.h>

static uint8_t husb_i2c_addr = 0x62;

/* Cached EPR capabilities captured when source is EPR-capable so 28V/36V/48V
 * remain visible in the UI even after returning to SPR (for PPS support).
 */
static bool                   epr_cache_valid = false;
static husb_fixed_pdo_info_t  epr_cached_fixed[3]; /* 28V, 36V, 48V */
static husb_avs_pdo_info_t    epr_cached_avs;

/* Track last requested APDO voltage so contract_voltage_mv stays informative */
static uint16_t last_apdo_target_mv = 0;

/* Fixed voltage definitions table */
static const uint16_t fixed_voltages[HUSB_FIXED_COUNT] = {
    5000, 9000, 12000, 15000, 20000, 28000, 36000, 48000
};

static const uint8_t fixed_pdo_regs[HUSB_FIXED_COUNT] = {
    HUSB_REG_SRC_PDO_5V,  HUSB_REG_SRC_PDO_9V,  HUSB_REG_SRC_PDO_12V,
    HUSB_REG_SRC_PDO_15V, HUSB_REG_SRC_PDO_20V, HUSB_REG_SRC_PDO_28V,
    HUSB_REG_SRC_PDO_36V, HUSB_REG_SRC_PDO_48V
};

static const uint8_t fixed_sel_codes[HUSB_FIXED_COUNT] = {
    HUSB_SEL_5V,  HUSB_SEL_9V,  HUSB_SEL_12V,
    HUSB_SEL_15V, HUSB_SEL_20V, HUSB_SEL_28V,
    HUSB_SEL_36V, HUSB_SEL_48V
};

/* ---- I2C helpers ---- */

static bool husb_read_byte(uint8_t reg, uint8_t *val)
{
    return HAL_I2C_Mem_Read(&hi2c1, (uint16_t)(husb_i2c_addr << 1), reg,
                            I2C_MEMADD_SIZE_8BIT, val, 1, 25) == HAL_OK;
}

static bool husb_write_byte(uint8_t reg, uint8_t val)
{
    return HAL_I2C_Mem_Write(&hi2c1, (uint16_t)(husb_i2c_addr << 1), reg,
                             I2C_MEMADD_SIZE_8BIT, &val, 1, 25) == HAL_OK;
}

static uint16_t decode_pps_max_voltage(uint8_t code)
{
    switch (code & 0x03U) {
        case 0: return 5900;
        case 1: return 11000;
        case 2: return 16000;
        case 3: return 21000;
        default: return 5900;
    }
}

/* Map SRC_PDO select code (0x19[7:3]) to expected CONTRACT_STATUS0[7:4] */
static uint8_t sel_code_to_contract_code(uint8_t sel_code)
{
    switch (sel_code) {
        case HUSB_SEL_5V:      return 0x01;
        case HUSB_SEL_9V:      return 0x02;
        case HUSB_SEL_12V:     return 0x03;
        case HUSB_SEL_15V:     return 0x04;
        case HUSB_SEL_20V:     return 0x05;
        case HUSB_SEL_PPS1:    return 0x06;
        case HUSB_SEL_PPS2:    return 0x07;
        case HUSB_SEL_PPS3:    return 0x08;
        case HUSB_SEL_AVS:     return 0x09;
        case HUSB_SEL_28V:     return 0x0A;
        case HUSB_SEL_36V:     return 0x0B;
        case HUSB_SEL_48V:     return 0x0C;
        case HUSB_SEL_EPR_AVS: return 0x0D;
        default:               return 0xFF;
    }
}

/* Wait for AMS_PROCESS (STATUS[7]) to clear; checks I_Go_Fail & AMS_SUCC */
static bool husb_wait_ams_done(uint16_t timeout_ms)
{
    uint32_t start = HAL_GetTick();
    HAL_Delay(15); /* Allow HUSB238A to latch AMS_PROCESS=1 */

    while ((HAL_GetTick() - start) < timeout_ms) {
        Watchdog_Refresh();
        uint8_t st = 0, st1 = 0, irq0 = 0;
        if (husb_read_byte(HUSB_REG_STATUS, &st)) {
            if ((st & (1U << 7)) == 0) {
                husb_read_byte(HUSB_REG_INTERRUPT, &irq0);
                husb_read_byte(HUSB_REG_STATUS1, &st1);
                if (irq0 & (1U << 2)) {
                    /* I_Go_Fail set — clear and fail */
                    husb_write_byte(HUSB_REG_INTERRUPT, (1U << 2));
                    return false;
                }
                /* AMS_SUCC bit 2 indicates GO_COMMAND accepted */
                return (st1 & (1U << 2)) != 0 || (st1 & (1U << 4)) != 0;
            }
        }
        HAL_Delay(20);
    }
    return false;
}

/* ---- Pure register decoders (per HUSB238A_register.md) ---- */

uint16_t husb238a_decode_bc_lvl_ma(uint8_t bc_lvl)
{
    /* Table 33: 01b=DEF_COMP (500mA), 10b=1P5_COMP (1500mA), 11b=3P0_COMP (3000mA) */
    switch (bc_lvl & 0x03U) {
        case 1:  return 500;
        case 2:  return 1500;
        case 3:  return 3000;
        default: return 500;
    }
}

uint16_t husb238a_decode_contract_current_ma(uint8_t contract_code, uint8_t contract1_reg, uint8_t bc_lvl)
{
    /* Table 38:
     * APDO (PPS1..3 = 0x06..0x08, AVS = 0x09, EPR AVS = 0x0D): 50 mA/LSB, 0 A offset.
     * FPDO (0x01..0x05, 0x0A..0x0C):
     *   0x00..0x7D -> 500 mA + val * 20 mA (0x7D = 3000 mA)
     *   0x7E..0xFF -> 3000 mA + (val - 0x7D) * 40 mA (0x7E = 3040 mA, ...)
     */
    if ((contract_code >= 0x06 && contract_code <= 0x09) || contract_code == 0x0D) {
        return (uint16_t)contract1_reg * 50U;
    }
    if (contract_code == 0x00 || contract_code > 0x0D) {
        return husb238a_decode_bc_lvl_ma(bc_lvl);
    }
    if (contract1_reg <= 0x7DU) {
        return 500U + ((uint16_t)contract1_reg * 20U);
    }
    return 3000U + ((uint16_t)(contract1_reg - 0x7DU) * 40U);
}

uint16_t husb238a_decode_pps_min_mv(uint8_t pps_v_reg)
{
    /* Table 51: [1:0] 00b=3.0V, 01b=3.3V, 10b=5.0V, 11b=Reserved */
    switch (pps_v_reg & 0x03U) {
        case 0:  return 3000;
        case 1:  return 3300;
        default: return 5000;
    }
}

uint16_t husb238a_decode_avs_min_mv(uint8_t avs_reg)
{
    /* Tables 52 & 55: [1:0] 00b=5V, 01b=9V, 10b=15V */
    switch (avs_reg & 0x03U) {
        case 0:  return 5000;
        case 1:  return 9000;
        default: return 15000;
    }
}

/* ---- Public API ---- */

uint8_t husb238a_get_i2c_addr(void)
{
    return husb_i2c_addr;
}

bool husb238a_is_present(void)
{
    return (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(husb_i2c_addr << 1), 2, 20) == HAL_OK);
}

void husb238a_invalidate_epr_cache(void)
{
    epr_cache_valid = false;
    memset(epr_cached_fixed, 0, sizeof(epr_cached_fixed));
    memset(&epr_cached_avs, 0, sizeof(epr_cached_avs));
}

bool husb238a_refresh_source_caps(void)
{
    husb_write_byte(HUSB_REG_INTERRUPT, 0x0F);
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_GET_SRC_CAP)) return false;
    husb_wait_ams_done(500);
    return true;
}

bool husb238a_init(void)
{
    husb238a_invalidate_epr_cache();
    last_apdo_target_mv = 0;

    /* Auto-detect I2C address: 0x62 (VDD) or 0x42 (GND) */
    if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(0x62 << 1), 2, 20) == HAL_OK) {
        husb_i2c_addr = 0x62;
    } else if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(0x42 << 1), 2, 20) == HAL_OK) {
        husb_i2c_addr = 0x42;
    } else {
        return false;
    }

    /* 1. Enable I2C mode (CONTROL1 0x02 bit 3 ENABLE = 1) */
    uint8_t ctrl1 = 0;
    if (husb_read_byte(HUSB_REG_CONTROL1, &ctrl1)) {
        ctrl1 |= (1U << 3);
        husb_write_byte(HUSB_REG_CONTROL1, ctrl1);
    }

    /* 2. Advertise Sink Operational PDP so strict PD 3.1 EPR sources accept EPR entry:
     *    SNK_PDP (0x21) = 100 W (max SPR), EPR_PDP (0x22) = 240 W (max EPR 48V 5A)
     */
    husb_write_byte(HUSB_REG_SNK_PDP, 100U);
    husb_write_byte(HUSB_REG_EPR_PDP, 240U);

    /* 3. Enable PPS, AVS, EPR AVS Sink capabilities & 3.3V min voltage (USER_CFG3 0x0F) */
    uint8_t cfg3 = 0;
    if (husb_read_byte(HUSB_REG_USER_CFG3, &cfg3)) {
        cfg3 |= (1U << 6) | (1U << 5) | (1U << 3) | (1U << 2);
        husb_write_byte(HUSB_REG_USER_CFG3, cfg3);
    }

    /* 4. Clear stale interrupt flags */
    husb_write_byte(HUSB_REG_INTERRUPT,  0x0FU);
    husb_write_byte(HUSB_REG_INTERRUPT1, 0xFFU);
    husb_write_byte(HUSB_REG_INTERRUPT2, 0xFFU);

    /* 5. Request fresh Source_Capabilities */
    husb238a_refresh_source_caps();

    return true;
}

bool husb238a_enter_epr(void)
{
    uint8_t st = 0;
    if (husb_read_byte(HUSB_REG_STATUS, &st) && (st & (1U << 6))) {
        return true; /* Already in EPR mode */
    }

    /* Clear EPR & Go_Fail interrupt latches */
    husb_write_byte(HUSB_REG_INTERRUPT, 0x0FU);

    /* 1. Per USB PD 3.1: Send EPR_MODE_ENTER FIRST (0x19) */
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_EPR_MODE_ENTER)) return false;

    /* 2. Wait for STATUS.PD_EPR_SNK (bit 6) to assert while AMS finishes */
    uint32_t start = HAL_GetTick();
    bool entered = false;
    while ((HAL_GetTick() - start) < 2000U) {
        Watchdog_Refresh();
        HAL_Delay(40);
        uint8_t irq0 = 0;
        if (husb_read_byte(HUSB_REG_STATUS, &st)) {
            if ((st & (1U << 6)) && ((st & (1U << 7)) == 0)) {
                entered = true;
                break;
            }
        }
        if (husb_read_byte(HUSB_REG_INTERRUPT, &irq0)) {
            if (irq0 & (1U << 2)) { /* I_Go_Fail */
                husb_write_byte(HUSB_REG_INTERRUPT, (1U << 2));
                return false;
            }
        }
    }
    if (!entered) return false;

    /* 3. Allow source's automatic EPR_Source_Capabilities to arrive; if EPR PDOs
     *    are not populated yet, explicitly issue EPR_GET_SRC_CAP *after* entering EPR.
     */
    HAL_Delay(150);
    uint8_t p28 = 0, p36 = 0, p48 = 0, pavs = 0;
    husb_read_byte(HUSB_REG_SRC_PDO_28V, &p28);
    husb_read_byte(HUSB_REG_SRC_PDO_36V, &p36);
    husb_read_byte(HUSB_REG_SRC_PDO_48V, &p48);
    husb_read_byte(HUSB_REG_SRC_EPR_AVS, &pavs);
    if (((p28 | p36 | p48 | pavs) & 0x80U) == 0) {
        husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_EPR_GET_SRC_CAP);
        husb_wait_ams_done(600);
    }

    return true;
}

bool husb238a_exit_epr(void)
{
    uint8_t st = 0;
    if (husb_read_byte(HUSB_REG_STATUS, &st) && ((st & (1U << 6)) == 0)) {
        return true; /* Already in SPR */
    }

    husb_write_byte(HUSB_REG_INTERRUPT, 0x0FU);
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_EPR_MODE_EXIT)) return false;

    uint32_t start = HAL_GetTick();
    while ((HAL_GetTick() - start) < 1500U) {
        Watchdog_Refresh();
        HAL_Delay(30);
        if (husb_read_byte(HUSB_REG_STATUS, &st)) {
            if (((st & (1U << 6)) == 0) && ((st & (1U << 7)) == 0)) {
                HAL_Delay(80); /* Allow SPR Source_Capabilities to settle */
                return true;
            }
        }
    }
    return false;
}

/* Briefly enter EPR at 5V (caller MUST guarantee LOAD_SW is OFF) to discover
 * 28V / 36V / 48V / EPR AVS PDOs, cache them, and exit back to SPR so SPR PPS
 * remains available while EPR pills show true capabilities.
 */
bool husb238a_discover_epr_caps(void)
{
    husb238a_caps_t tmp;
    if (!husb238a_read_caps(&tmp)) return false;
    if (!tmp.attached || !tmp.epr_mode_capable) {
        husb238a_invalidate_epr_cache();
        return false;
    }

    bool was_in_epr = tmp.in_epr_mode;
    if (!was_in_epr) {
        if (!husb238a_enter_epr()) return false;
    }

    /* Reading caps while in_epr_mode refreshes epr_cached_* */
    bool ok = husb238a_read_caps(&tmp);

    if (!was_in_epr) {
        husb238a_exit_epr();
    }
    return ok && epr_cache_valid;
}

bool husb238a_read_caps(husb238a_caps_t *caps)
{
    if (!caps) return false;
    memset(caps, 0, sizeof(husb238a_caps_t));
    caps->contract_name = "No Source";

    uint8_t status = 0, status1 = 0, contract0 = 0, contract1 = 0, src_cap_info = 0;

    if (!husb_read_byte(HUSB_REG_STATUS, &status)) return false;
    husb_read_byte(HUSB_REG_STATUS1, &status1);
    husb_read_byte(HUSB_REG_CONTRACT_STATUS0, &contract0);
    husb_read_byte(HUSB_REG_CONTRACT_STATUS1, &contract1);
    husb_read_byte(HUSB_REG_SOURCECAP_INFO, &src_cap_info);

    caps->attached         = (status & (1U << 0)) != 0;
    caps->in_epr_mode      = (status & (1U << 6)) != 0;
    caps->ams_busy         = (status & (1U << 7)) != 0;
    caps->epr_mode_capable = (src_cap_info & (1U << 0)) != 0;

    if (!caps->attached || !caps->epr_mode_capable) {
        husb238a_invalidate_epr_cache();
    }

    uint8_t bc_lvl = (status >> 1) & 0x03U;

    /* Decode Active Contract */
    caps->contract_code = (contract0 >> 4) & 0x0FU;
    switch (caps->contract_code) {
        case 0x00: caps->contract_name = "Type-C 5V";     caps->contract_voltage_mv = 5000;  break;
        case 0x01: caps->contract_name = "PD 5V Fixed";   caps->contract_voltage_mv = 5000;  break;
        case 0x02: caps->contract_name = "PD 9V Fixed";   caps->contract_voltage_mv = 9000;  break;
        case 0x03: caps->contract_name = "PD 12V Fixed";  caps->contract_voltage_mv = 12000; break;
        case 0x04: caps->contract_name = "PD 15V Fixed";  caps->contract_voltage_mv = 15000; break;
        case 0x05: caps->contract_name = "PD 20V Fixed";  caps->contract_voltage_mv = 20000; break;
        case 0x06: caps->contract_name = "PD PPS 1";      caps->contract_voltage_mv = last_apdo_target_mv; break;
        case 0x07: caps->contract_name = "PD PPS 2";      caps->contract_voltage_mv = last_apdo_target_mv; break;
        case 0x08: caps->contract_name = "PD PPS 3";      caps->contract_voltage_mv = last_apdo_target_mv; break;
        case 0x09: caps->contract_name = "PD AVS";        caps->contract_voltage_mv = last_apdo_target_mv; break;
        case 0x0A: caps->contract_name = "EPR 28V Fixed"; caps->contract_voltage_mv = 28000; break;
        case 0x0B: caps->contract_name = "EPR 36V Fixed"; caps->contract_voltage_mv = 36000; break;
        case 0x0C: caps->contract_name = "EPR 48V Fixed"; caps->contract_voltage_mv = 48000; break;
        case 0x0D: caps->contract_name = "EPR AVS";       caps->contract_voltage_mv = last_apdo_target_mv; break;
        default:   caps->contract_name = "No Contract";   caps->contract_voltage_mv = 5000;  break;
    }

    caps->contract_current_ma = husb238a_decode_contract_current_ma(caps->contract_code, contract1, bc_lvl);

    uint32_t sig = 2166136261UL; /* FNV-1a signature for display change detection */

    /* Read all 8 Fixed PDOs */
    for (uint8_t i = 0; i < HUSB_FIXED_COUNT; i++) {
        uint8_t reg_val = 0;
        husb_read_byte(fixed_pdo_regs[i], &reg_val);

        caps->fixed_pdos[i].voltage_mv      = fixed_voltages[i];
        caps->fixed_pdos[i].detected        = (reg_val & 0x80U) != 0;
        caps->fixed_pdos[i].current_ma      = (uint16_t)(reg_val & 0x7FU) * 100U;
        caps->fixed_pdos[i].is_epr          = (i >= 5);
        caps->fixed_pdos[i].pdo_select_code = fixed_sel_codes[i];

        if (i >= 5) {
            if (caps->in_epr_mode) {
                epr_cached_fixed[i - 5] = caps->fixed_pdos[i];
            } else if (epr_cache_valid && !caps->fixed_pdos[i].detected) {
                caps->fixed_pdos[i] = epr_cached_fixed[i - 5];
            }
        }

        if (caps->fixed_pdos[i].detected) {
            caps->fixed_count++;
        }
        sig = (sig ^ (uint32_t)(caps->fixed_pdos[i].detected ? (0x80U | (caps->fixed_pdos[i].current_ma / 100U)) : 0U)) * 16777619UL;
    }

    /* Read PPS PDOs (0x72..0x74) and PPS voltage limits (0x75) */
    uint8_t pps_v_reg = 0;
    husb_read_byte(HUSB_REG_SRC_PPS_VOLTAGE, &pps_v_reg);
    uint16_t pps_min_mv = husb238a_decode_pps_min_mv(pps_v_reg);

    for (uint8_t p = 0; p < 3; p++) {
        uint8_t pps_reg = 0;
        husb_read_byte((uint8_t)(HUSB_REG_SRC_PDO_PPS1 + p), &pps_reg);

        caps->pps_pdos[p].detected        = (pps_reg & 0x80U) != 0;
        caps->pps_pdos[p].max_current_ma  = (uint16_t)(pps_reg & 0x7FU) * 100U;
        caps->pps_pdos[p].min_mv          = pps_min_mv;
        caps->pps_pdos[p].pdo_select_code = (uint8_t)(HUSB_SEL_PPS1 + p);

        uint8_t max_v_shift = (uint8_t)(6U - (p * 2U));
        caps->pps_pdos[p].max_mv = decode_pps_max_voltage((pps_v_reg >> max_v_shift) & 0x03U);

        if (caps->pps_pdos[p].detected) {
            caps->pps_count++;
        }
        sig = (sig ^ (uint32_t)pps_reg) * 16777619UL;
    }

    /* Read Standard AVS (0x76, 0x77) */
    uint8_t avs_reg = 0, avs_pdp = 0;
    husb_read_byte(HUSB_REG_SRC_PDO_AVS, &avs_reg);
    husb_read_byte(HUSB_REG_SRC_AVS_PDP, &avs_pdp);
    caps->avs_pdo.detected        = (avs_reg & 0x80U) != 0;
    caps->avs_pdo.min_mv          = husb238a_decode_avs_min_mv(avs_reg);
    caps->avs_pdo.max_mv          = (uint16_t)(5U + ((avs_reg >> 3) & 0x0FU)) * 1000U;
    caps->avs_pdo.max_pdp_w       = avs_pdp;
    caps->avs_pdo.is_epr          = false;
    caps->avs_pdo.pdo_select_code = HUSB_SEL_AVS;

    /* Read EPR AVS (0x78, 0x79) */
    uint8_t epr_avs_reg = 0, epr_avs_pdp = 0;
    husb_read_byte(HUSB_REG_SRC_EPR_AVS, &epr_avs_reg);
    husb_read_byte(HUSB_REG_EPR_AVS_PDP, &epr_avs_pdp);
    caps->epr_avs_pdo.detected        = (epr_avs_reg & 0x80U) != 0;
    caps->epr_avs_pdo.min_mv          = husb238a_decode_avs_min_mv(epr_avs_reg);
    caps->epr_avs_pdo.max_mv          = (uint16_t)(20U + ((epr_avs_reg >> 2) & 0x1FU)) * 1000U;
    caps->epr_avs_pdo.max_pdp_w       = epr_avs_pdp;
    caps->epr_avs_pdo.is_epr          = true;
    caps->epr_avs_pdo.pdo_select_code = HUSB_SEL_EPR_AVS;

    if (caps->in_epr_mode) {
        epr_cached_avs = caps->epr_avs_pdo;
        epr_cache_valid = true;
    } else if (epr_cache_valid && !caps->epr_avs_pdo.detected) {
        caps->epr_avs_pdo = epr_cached_avs;
    }

    caps->epr_caps_cached = epr_cache_valid;
    caps->caps_signature  = sig;
    return true;
}

bool husb238a_read_faults(husb238a_faults_t *faults)
{
    if (!faults) return false;
    memset(faults, 0, sizeof(husb238a_faults_t));

    uint8_t st = 0, st1 = 0, irq0 = 0, irq1 = 0, irq2 = 0, alert = 0;
    if (!husb_read_byte(HUSB_REG_STATUS, &st)) return false;
    husb_read_byte(HUSB_REG_STATUS1,    &st1);
    husb_read_byte(HUSB_REG_INTERRUPT,  &irq0);
    husb_read_byte(HUSB_REG_INTERRUPT1, &irq1);
    husb_read_byte(HUSB_REG_INTERRUPT2, &irq2);

    faults->attached       = (st & (1U << 0)) != 0;
    faults->tsd            = (st & (1U << 3)) != 0 || (irq2 & (1U << 7)) != 0;
    faults->chip_fault     = (st1 & (1U << 1)) != 0;
    faults->vbus_ov        = (irq1 & (1U << 3)) != 0;
    faults->vbus_uv        = (irq2 & (1U << 6)) != 0;
    faults->detach_event   = (irq1 & (1U << 1)) != 0;
    faults->exit_epr_event = (irq0 & (1U << 3)) != 0;

    if ((st1 & (1U << 3)) || (irq2 & (1U << 3))) {
        if (husb_read_byte(HUSB_REG_SRC_ALERT, &alert)) {
            faults->src_alert_ovp = (alert & (1U << 6)) != 0;
            faults->src_alert_otp = (alert & (1U << 3)) != 0;
            faults->src_alert_ocp = (alert & (1U << 2)) != 0;
        }
    }

    /* Clear latched interrupt flags we observed */
    if (irq0 & 0x0FU) husb_write_byte(HUSB_REG_INTERRUPT,  irq0 & 0x0FU);
    if (irq1 & 0x2AU) husb_write_byte(HUSB_REG_INTERRUPT1, irq1 & 0x2AU);
    if (irq2 & 0xC8U) husb_write_byte(HUSB_REG_INTERRUPT2, irq2 & 0xC8U);

    return true;
}

bool husb238a_request_fixed_pdo(uint8_t pdo_select_code)
{
    bool need_epr = (pdo_select_code == HUSB_SEL_28V ||
                     pdo_select_code == HUSB_SEL_36V ||
                     pdo_select_code == HUSB_SEL_48V);

    if (need_epr) {
        if (!husb238a_enter_epr()) return false;
    }

    husb_write_byte(HUSB_REG_INTERRUPT, 0x0FU);

    /* Set SRC_PDO[7:3] */
    uint8_t src_pdo_val = (uint8_t)(pdo_select_code << 3);
    if (!husb_write_byte(HUSB_REG_SRC_PDO, src_pdo_val)) return false;
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_SELECT_PDO)) return false;

    if (!husb_wait_ams_done(1500)) return false;

    /* Verify resulting contract matches requested PDO */
    uint8_t expected = sel_code_to_contract_code(pdo_select_code);
    uint8_t c0 = 0;
    if (husb_read_byte(HUSB_REG_CONTRACT_STATUS0, &c0)) {
        uint8_t actual = (c0 >> 4) & 0x0FU;
        if (expected != 0xFF && actual != expected) {
            return false;
        }
    }
    return true;
}

bool husb238a_request_pps(uint8_t pps_num, uint16_t target_mv, uint16_t target_ma)
{
    if (pps_num < 1 || pps_num > 3) return false;
    if (target_mv < 3000) target_mv = 3000;

    /* Per USB PD 3.1: SPR PPS APDOs cannot be requested while in EPR mode */
    uint8_t st = 0;
    if (husb_read_byte(HUSB_REG_STATUS, &st) && (st & (1U << 6))) {
        if (!husb238a_exit_epr()) return false;
    }

    uint16_t v_steps = (uint16_t)((target_mv - 3000U) / 20U);
    if (v_steps > 0x3FFU) v_steps = 0x3FFU;

    uint8_t v_low  = (uint8_t)(v_steps & 0xFFU);
    uint8_t v_high = (uint8_t)((v_steps >> 8) & 0x03U);

    uint8_t i_steps = (uint8_t)(target_ma / 50U);
    if (i_steps > 0x7FU) i_steps = 0x7FU;

    uint8_t pdo_code    = (uint8_t)(HUSB_SEL_PPS1 + (pps_num - 1U));
    uint8_t src_pdo_val = (uint8_t)((pdo_code << 3) | v_high);

    husb_write_byte(HUSB_REG_INTERRUPT, 0x0FU);
    if (!husb_write_byte(HUSB_REG_SNK_PPS_VOLTAGE, v_low)) return false;
    if (!husb_write_byte(HUSB_REG_SNK_PPS_CURRENT, i_steps)) return false;
    if (!husb_write_byte(HUSB_REG_SRC_PDO, src_pdo_val)) return false;
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_SELECT_PDO)) return false;

    if (!husb_wait_ams_done(1500)) return false;

    uint8_t expected = sel_code_to_contract_code(pdo_code);
    uint8_t c0 = 0;
    if (husb_read_byte(HUSB_REG_CONTRACT_STATUS0, &c0)) {
        if (((c0 >> 4) & 0x0FU) != expected) return false;
    }

    last_apdo_target_mv = target_mv;
    return true;
}

bool husb238a_request_epr_avs(uint16_t target_mv, uint16_t target_ma)
{
    if (target_mv < 15000U) target_mv = 15000U;
    if (target_mv > 48000U) target_mv = 48000U;

    if (!husb238a_enter_epr()) return false;

    /* Tables 29-30: 100 mV/LSB (9-bit: 0x1E[7:0] + 0x20[7]), 50 mA/LSB (0x20[6:0]) */
    uint16_t v_steps = (uint16_t)(target_mv / 100U);
    if (v_steps > 0x1FFU) v_steps = 0x1FFU;

    uint8_t v_low  = (uint8_t)(v_steps & 0xFFU);
    uint8_t v_msb  = (uint8_t)((v_steps >> 8) & 0x01U);

    uint8_t i_steps = (uint8_t)(target_ma / 50U);
    if (i_steps > 0x7FU) i_steps = 0x7FU;

    uint8_t cur_reg = (uint8_t)((v_msb << 7) | i_steps);

    husb_write_byte(HUSB_REG_INTERRUPT, 0x0FU);
    if (!husb_write_byte(HUSB_REG_EPR_AVS_VOLTAGE, v_low)) return false;
    if (!husb_write_byte(HUSB_REG_EPR_AVS_CURRENT, cur_reg)) return false;
    if (!husb_write_byte(HUSB_REG_SRC_PDO, (uint8_t)(HUSB_SEL_EPR_AVS << 3))) return false;
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_SELECT_PDO)) return false;

    if (!husb_wait_ams_done(1500)) return false;

    uint8_t c0 = 0;
    if (husb_read_byte(HUSB_REG_CONTRACT_STATUS0, &c0)) {
        if (((c0 >> 4) & 0x0FU) != 0x0DU) return false;
    }

    last_apdo_target_mv = target_mv;
    return true;
}

bool husb238a_read_adapter_info(husb238a_adapter_info_t *info)
{
    if (!info) return false;
    memset(info, 0, sizeof(husb238a_adapter_info_t));

    husb238a_caps_t caps;
    if (!husb238a_read_caps(&caps)) return false;

    uint8_t status = 0, status1 = 0, type_reg = 0, src_cap_info = 0;
    husb_read_byte(HUSB_REG_STATUS, &status);
    husb_read_byte(HUSB_REG_STATUS1, &status1);
    husb_read_byte(HUSB_REG_TYPE, &type_reg);
    husb_read_byte(HUSB_REG_SOURCECAP_INFO, &src_cap_info);

    info->attached         = caps.attached;
    info->in_epr_mode      = caps.in_epr_mode;
    info->epr_mode_capable = caps.epr_mode_capable;
    info->pd_active        = (status1 & (1U << 4)) != 0;

    /* Table 35: TYPE[7] CC_RX_ACTIVE indicates PD line activity (not plug polarity) */
    info->cc_pd_busy       = (type_reg & (1U << 7)) != 0;

    /* Table 33: BC_LVL [2:1] */
    info->cc_advertised_ma = husb238a_decode_bc_lvl_ma((status >> 1) & 0x03U);

    /* Source Capability Flags from SOURCECAP_INFO (0x69) */
    info->drd               = (src_cap_info & (1U << 1)) != 0;
    info->usb_comms         = (src_cap_info & (1U << 2)) != 0;
    info->drp               = (src_cap_info & (1U << 4)) != 0;
    info->unconstrained_pwr = (src_cap_info & (1U << 5)) != 0;
    info->vdm_supported     = (src_cap_info & (1U << 6)) != 0;

    /* Active Contract */
    info->contract_name       = caps.contract_name;
    info->contract_voltage_mv = caps.contract_voltage_mv;
    info->contract_current_ma = caps.contract_current_ma;
    info->contract_power_mw   = ((uint32_t)caps.contract_voltage_mv * caps.contract_current_ma) / 1000UL;

    /* Counts */
    info->fixed_count      = caps.fixed_count;
    info->pps_count        = caps.pps_count;
    info->avs_detected     = caps.avs_pdo.detected;
    info->epr_avs_detected = caps.epr_avs_pdo.detected;

    uint32_t max_p_w = 0;
    uint16_t max_v   = 0;
    uint16_t max_c   = 0;

    for (uint8_t i = 0; i < HUSB_FIXED_COUNT; i++) {
        if (caps.fixed_pdos[i].detected) {
            if (caps.fixed_pdos[i].voltage_mv > max_v) max_v = caps.fixed_pdos[i].voltage_mv;
            if (caps.fixed_pdos[i].current_ma > max_c) max_c = caps.fixed_pdos[i].current_ma;
            uint32_t pw = ((uint32_t)caps.fixed_pdos[i].voltage_mv * caps.fixed_pdos[i].current_ma) / 1000000UL;
            if (pw > max_p_w) max_p_w = pw;
        }
    }

    for (uint8_t p = 0; p < 3; p++) {
        if (caps.pps_pdos[p].detected) {
            if (caps.pps_pdos[p].max_mv > max_v) max_v = caps.pps_pdos[p].max_mv;
            if (caps.pps_pdos[p].max_current_ma > max_c) max_c = caps.pps_pdos[p].max_current_ma;
            uint32_t pw = ((uint32_t)caps.pps_pdos[p].max_mv * caps.pps_pdos[p].max_current_ma) / 1000000UL;
            if (pw > max_p_w) max_p_w = pw;
        }
    }

    if (caps.avs_pdo.detected && caps.avs_pdo.max_pdp_w > max_p_w) {
        max_p_w = caps.avs_pdo.max_pdp_w;
    }
    if (caps.epr_avs_pdo.detected && caps.epr_avs_pdo.max_pdp_w > max_p_w) {
        max_p_w = caps.epr_avs_pdo.max_pdp_w;
    }

    info->max_source_power_w = max_p_w;
    info->max_voltage_mv     = max_v;
    info->max_current_ma     = max_c;

    if (caps.epr_mode_capable || max_v >= 28000 || caps.epr_avs_pdo.detected) {
        info->cable_max_voltage_v  = 50;
        info->cable_max_current_ma = (max_c > 3000) ? max_c : 5000;
        info->cable_type_str       = "EPR 240W (50V 5A)";
    } else if (max_c > 3000) {
        info->cable_max_voltage_v  = 20;
        info->cable_max_current_ma = max_c;
        info->cable_type_str       = "e-Marked 5A (100W)";
    } else {
        info->cable_max_voltage_v  = 20;
        info->cable_max_current_ma = 3000;
        info->cable_type_str       = "Standard 3A (60W)";
    }

    /* Request Manufacturer Info (0x08) if PD is active and registers are still blank */
    uint8_t mnf0 = 0, mnf1 = 0, mnf2 = 0, mnf3 = 0;
    if (info->pd_active) {
        husb_read_byte(HUSB_REG_MNF_OFST0, &mnf0);
        husb_read_byte(HUSB_REG_MNF_OFST1, &mnf1);
        if (mnf0 == 0 && mnf1 == 0) {
            if (husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_GET_MANUFACTURER_INFO)) {
                husb_wait_ams_done(300);
            }
        }
    }
    husb_read_byte(HUSB_REG_MNF_OFST0, &mnf0);
    husb_read_byte(HUSB_REG_MNF_OFST1, &mnf1);
    husb_read_byte(HUSB_REG_MNF_OFST2, &mnf2);
    husb_read_byte(HUSB_REG_MNF_OFST3, &mnf3);

    info->vid = ((uint16_t)mnf1 << 8) | mnf0;
    info->pid = ((uint16_t)mnf3 << 8) | mnf2;

    return true;
}
