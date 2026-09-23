#include "husb238a_drv.h"
#include "system_init.h"
#include <string.h>

static uint8_t husb_i2c_addr = 0x62;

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
                             I2C_MEMADD_SIZE_8BIT, val, 1, 30) == HAL_OK;
}

static bool husb_write_byte(uint8_t reg, uint8_t val)
{
    return HAL_I2C_Mem_Write(&hi2c1, (uint16_t)(husb_i2c_addr << 1), reg,
                              I2C_MEMADD_SIZE_8BIT, &val, 1, 30) == HAL_OK;
}

static uint16_t decode_pps_max_voltage(uint8_t code)
{
    switch (code & 0x03) {
        case 0: return 5900;
        case 1: return 11000;
        case 2: return 16000;
        case 3: return 21000;
        default: return 5900;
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

bool husb238a_refresh_source_caps(void)
{
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_GET_SRC_CAP)) return false;
    HAL_Delay(350);
    return true;
}

bool husb238a_init(void)
{
    /* Auto-detect I2C address: 0x62 (VDD) or 0x42 (GND) */
    if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(0x62 << 1), 2, 20) == HAL_OK) {
        husb_i2c_addr = 0x62;
    } else if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(0x42 << 1), 2, 20) == HAL_OK) {
        husb_i2c_addr = 0x42;
    } else {
        return false;
    }

    /* 1. Enable I2C mode (CONTROL1 register 0x02: bit 3 ENABLE = 1) */
    uint8_t ctrl1 = 0;
    if (husb_read_byte(HUSB_REG_CONTROL1, &ctrl1)) {
        ctrl1 |= (1 << 3);  /* Set ENABLE bit */
        husb_write_byte(HUSB_REG_CONTROL1, ctrl1);
    }

    /* 2. Enable PPS, AVS, and EPR AVS Sink capabilities (USER_CFG3 register 0x0F)
     * Bit 6: PPS_CAP_SNK = 1
     * Bit 5: AVS_CAP_SNK = 1
     * Bit 3: EPR_AVS_CAP_SNK = 1
     */
    uint8_t cfg3 = 0;
    husb_read_byte(HUSB_REG_USER_CFG3, &cfg3);
    cfg3 |= (1 << 6) | (1 << 5) | (1 << 3);
    husb_write_byte(HUSB_REG_USER_CFG3, cfg3);

    /* 3. Re-negotiate / request Source Capabilities so charger advertises PPS */
    husb238a_refresh_source_caps();

    return true;
}

bool husb238a_read_caps(husb238a_caps_t *caps)
{
    if (!caps) return false;
    memset(caps, 0, sizeof(husb238a_caps_t));

    uint8_t status = 0, status1 = 0, contract0 = 0, contract1 = 0, src_cap_info = 0;

    if (!husb_read_byte(HUSB_REG_STATUS, &status)) return false;
    husb_read_byte(HUSB_REG_STATUS1, &status1);
    husb_read_byte(HUSB_REG_CONTRACT_STATUS0, &contract0);
    husb_read_byte(HUSB_REG_CONTRACT_STATUS1, &contract1);
    husb_read_byte(HUSB_REG_SOURCECAP_INFO, &src_cap_info);

    caps->attached = (status & (1 << 0)) != 0;
    caps->in_epr_mode = (status & (1 << 6)) != 0;
    caps->ams_busy = (status & (1 << 7)) != 0;
    caps->epr_mode_capable = (src_cap_info & (1 << 0)) != 0;

    /* Decode Active Contract */
    caps->contract_code = (contract0 >> 4) & 0x0F;
    switch (caps->contract_code) {
        case 0x00: caps->contract_name = "Type-C 5V";     caps->contract_voltage_mv = 5000;  break;
        case 0x01: caps->contract_name = "PD 5V Fixed";   caps->contract_voltage_mv = 5000;  break;
        case 0x02: caps->contract_name = "PD 9V Fixed";   caps->contract_voltage_mv = 9000;  break;
        case 0x03: caps->contract_name = "PD 12V Fixed";  caps->contract_voltage_mv = 12000; break;
        case 0x04: caps->contract_name = "PD 15V Fixed";  caps->contract_voltage_mv = 15000; break;
        case 0x05: caps->contract_name = "PD 20V Fixed";  caps->contract_voltage_mv = 20000; break;
        case 0x06: caps->contract_name = "PD PPS 1";      caps->contract_voltage_mv = 0;     break;
        case 0x07: caps->contract_name = "PD PPS 2";      caps->contract_voltage_mv = 0;     break;
        case 0x08: caps->contract_name = "PD PPS 3";      caps->contract_voltage_mv = 0;     break;
        case 0x09: caps->contract_name = "PD AVS";        caps->contract_voltage_mv = 0;     break;
        case 0x0A: caps->contract_name = "EPR 28V Fixed"; caps->contract_voltage_mv = 28000; break;
        case 0x0B: caps->contract_name = "EPR 36V Fixed"; caps->contract_voltage_mv = 36000; break;
        case 0x0C: caps->contract_name = "EPR 48V Fixed"; caps->contract_voltage_mv = 48000; break;
        case 0x0D: caps->contract_name = "EPR AVS";       caps->contract_voltage_mv = 0;     break;
        default:   caps->contract_name = "No Contract";   caps->contract_voltage_mv = 5000;  break;
    }

    if (contract1 <= 0x7D) {
        caps->contract_current_ma = 500 + ((uint16_t)contract1 * 20);
    } else {
        caps->contract_current_ma = 500 + ((uint16_t)contract1 * 40);
    }

    /* Read all 8 Fixed PDOs */
    for (uint8_t i = 0; i < HUSB_FIXED_COUNT; i++) {
        uint8_t reg_val = 0;
        husb_read_byte(fixed_pdo_regs[i], &reg_val);
        
        caps->fixed_pdos[i].voltage_mv = fixed_voltages[i];
        caps->fixed_pdos[i].detected = (reg_val & 0x80) != 0;
        caps->fixed_pdos[i].current_ma = (reg_val & 0x7F) * 100;
        caps->fixed_pdos[i].is_epr = (i >= 5);
        caps->fixed_pdos[i].pdo_select_code = fixed_sel_codes[i];
        
        if (caps->fixed_pdos[i].detected) {
            caps->fixed_count++;
        }
    }

    /* Read PPS PDOs (0x72, 0x73, 0x74) and PPS voltage limits (0x75) */
    uint8_t pps_v_reg = 0;
    husb_read_byte(HUSB_REG_SRC_PPS_VOLTAGE, &pps_v_reg);
    uint16_t pps_min_mv = (pps_v_reg & 0x01) ? 5000 : 3300;

    for (uint8_t p = 0; p < 3; p++) {
        uint8_t pps_reg = 0;
        husb_read_byte(HUSB_REG_SRC_PDO_PPS1 + p, &pps_reg);

        caps->pps_pdos[p].detected = (pps_reg & 0x80) != 0;
        caps->pps_pdos[p].max_current_ma = (pps_reg & 0x7F) * 100;
        caps->pps_pdos[p].min_mv = pps_min_mv;
        caps->pps_pdos[p].pdo_select_code = HUSB_SEL_PPS1 + p;

        uint8_t max_v_shift = 6 - (p * 2);
        caps->pps_pdos[p].max_mv = decode_pps_max_voltage((pps_v_reg >> max_v_shift) & 0x03);

        if (caps->pps_pdos[p].detected) {
            caps->pps_count++;
        }
    }

    /* Read Standard AVS (0x76, 0x77) */
    uint8_t avs_reg = 0, avs_pdp = 0;
    husb_read_byte(HUSB_REG_SRC_PDO_AVS, &avs_reg);
    husb_read_byte(HUSB_REG_SRC_AVS_PDP, &avs_pdp);
    caps->avs_pdo.detected = (avs_reg & 0x80) != 0;
    caps->avs_pdo.min_mv = 5000;
    caps->avs_pdo.max_mv = (5 + ((avs_reg >> 3) & 0x0F)) * 1000;
    caps->avs_pdo.max_pdp_w = avs_pdp;
    caps->avs_pdo.is_epr = false;
    caps->avs_pdo.pdo_select_code = HUSB_SEL_AVS;

    /* Read EPR AVS (0x78, 0x79) */
    uint8_t epr_avs_reg = 0, epr_avs_pdp = 0;
    husb_read_byte(HUSB_REG_SRC_EPR_AVS, &epr_avs_reg);
    husb_read_byte(HUSB_REG_EPR_AVS_PDP, &epr_avs_pdp);
    caps->epr_avs_pdo.detected = (epr_avs_reg & 0x80) != 0;
    caps->epr_avs_pdo.min_mv = 20000;
    caps->epr_avs_pdo.max_mv = (20 + ((epr_avs_reg >> 2) & 0x1F)) * 1000;
    caps->epr_avs_pdo.max_pdp_w = epr_avs_pdp;
    caps->epr_avs_pdo.is_epr = true;
    caps->epr_avs_pdo.pdo_select_code = HUSB_SEL_EPR_AVS;

    return true;
}

bool husb238a_request_fixed_pdo(uint8_t pdo_select_code)
{
    /* Set SRC_PDO[7:3] */
    uint8_t src_pdo_val = (pdo_select_code << 3);
    if (!husb_write_byte(HUSB_REG_SRC_PDO, src_pdo_val)) return false;

    /* Execute GO_COMMAND = SELECT_PDO (0x01) */
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_SELECT_PDO)) return false;

    /* Wait for negotiation to complete (AMS_PROCESS bit clears) */
    for (int i = 0; i < 40; i++) {
        HAL_Delay(50);
        uint8_t st = 0;
        if (husb_read_byte(HUSB_REG_STATUS, &st)) {
            if ((st & (1 << 7)) == 0) {  /* AMS_PROCESS == 0 */
                return true;
            }
        }
    }

    return false;
}

bool husb238a_request_pps(uint8_t pps_num, uint16_t target_mv, uint16_t target_ma)
{
    if (pps_num < 1 || pps_num > 3) return false;
    if (target_mv < 3000) target_mv = 3000;

    /* Voltage: 20 mV per LSB with 3.0V offset.
     * Total = (target_mv - 3000) / 20 (10-bit integer)
     * High 2 bits go to SRC_PDO[1:0], low 8 bits to SNK_PPS_VOLTAGE
     */
    uint16_t v_steps = (target_mv - 3000) / 20;
    if (v_steps > 0x3FF) v_steps = 0x3FF;

    uint8_t v_low = (uint8_t)(v_steps & 0xFF);
    uint8_t v_high = (uint8_t)((v_steps >> 8) & 0x03);

    /* Current: 50 mA per LSB */
    uint8_t i_steps = (uint8_t)(target_ma / 50);
    if (i_steps > 0x7F) i_steps = 0x7F;

    uint8_t pdo_code = HUSB_SEL_PPS1 + (pps_num - 1);
    uint8_t src_pdo_val = (pdo_code << 3) | v_high;

    if (!husb_write_byte(HUSB_REG_SNK_PPS_VOLTAGE, v_low)) return false;
    if (!husb_write_byte(HUSB_REG_SNK_PPS_CURRENT, i_steps)) return false;
    if (!husb_write_byte(HUSB_REG_SRC_PDO, src_pdo_val)) return false;

    /* Execute GO_COMMAND */
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_SELECT_PDO)) return false;

    for (int i = 0; i < 40; i++) {
        HAL_Delay(50);
        uint8_t st = 0;
        if (husb_read_byte(HUSB_REG_STATUS, &st)) {
            if ((st & (1 << 7)) == 0) return true;
        }
    }

    return false;
}

bool husb238a_enter_epr(void)
{
    /* 1. Send EPR_GET_SOURCE_CAP command */
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_EPR_GET_SRC_CAP)) return false;
    HAL_Delay(300);

    /* 2. Send EPR_MODE_ENTER command */
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_EPR_MODE_ENTER)) return false;

    /* Wait for EPR mode flag in STATUS register (bit 6) */
    for (int i = 0; i < 30; i++) {
        HAL_Delay(100);
        uint8_t st = 0;
        if (husb_read_byte(HUSB_REG_STATUS, &st)) {
            if (st & (1 << 6)) {  /* PD_EPR_SNK bit is set */
                return true;
            }
        }
    }

    return false;
}

bool husb238a_exit_epr(void)
{
    if (!husb_write_byte(HUSB_REG_GO_COMMAND, HUSB_GO_EPR_MODE_EXIT)) return false;
    HAL_Delay(200);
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

    info->attached = caps.attached;
    info->in_epr_mode = caps.in_epr_mode;
    info->epr_mode_capable = caps.epr_mode_capable;
    info->pd_active = (status1 & (1 << 4)) != 0;

    /* CC Line Orientation: TYPE (0x65) bit 7 (CC_RX_ACTIVE)
     * 0: CC1 active (Normal orientation)
     * 1: CC2 active (Flipped orientation)
     */
    info->cc_polarity = (type_reg & (1 << 7)) ? 2 : 1;

    /* CC Advertised Current from STATUS (0x63) bits [2:1] (BC_LVL) */
    uint8_t bc_lvl = (status >> 1) & 0x03;
    switch (bc_lvl) {
        case 1:  info->cc_advertised_ma = 1500; break;
        case 2:
        case 3:  info->cc_advertised_ma = 3000; break;
        default: info->cc_advertised_ma = 500;  break;
    }

    /* Source Capability Flags from SOURCECAP_INFO (0x69) */
    info->drd               = (src_cap_info & (1 << 1)) != 0;
    info->usb_comms         = (src_cap_info & (1 << 2)) != 0;
    info->drp               = (src_cap_info & (1 << 4)) != 0;
    info->unconstrained_pwr = (src_cap_info & (1 << 5)) != 0;
    info->vdm_supported     = (src_cap_info & (1 << 6)) != 0;

    /* Active Contract */
    info->contract_name       = caps.contract_name;
    info->contract_voltage_mv = caps.contract_voltage_mv;
    info->contract_current_ma = caps.contract_current_ma;
    info->contract_power_mw   = ((uint32_t)caps.contract_voltage_mv * caps.contract_current_ma) / 1000UL;

    /* Counts */
    info->fixed_count       = caps.fixed_count;
    info->pps_count         = caps.pps_count;
    info->avs_detected      = caps.avs_pdo.detected;
    info->epr_avs_detected  = caps.epr_avs_pdo.detected;

    /* Find max power, voltage, current among all advertised PDOs */
    uint32_t max_p_w = 0;
    uint16_t max_v = 0;
    uint16_t max_c = 0;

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

    /* Cable Type Inference from source capabilities & detected limits */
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

    /* Read Manufacturer Info (VID / PID) from 0x8C..0x8F if available */
    uint8_t mnf0 = 0, mnf1 = 0, mnf2 = 0, mnf3 = 0;
    husb_read_byte(HUSB_REG_MNF_OFST0, &mnf0);
    husb_read_byte(HUSB_REG_MNF_OFST1, &mnf1);
    husb_read_byte(HUSB_REG_MNF_OFST2, &mnf2);
    husb_read_byte(HUSB_REG_MNF_OFST3, &mnf3);

    info->vid = ((uint16_t)mnf1 << 8) | mnf0;
    info->pid = ((uint16_t)mnf3 << 8) | mnf2;

    return true;
}
