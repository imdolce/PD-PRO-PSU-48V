/* husb238a_drv.h — HUSB238A USB PD 3.1 & EPR Sink driver */
#ifndef HUSB238A_DRV_H
#define HUSB238A_DRV_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

/* Register addresses from HUSB238A_register.md */
#define HUSB_REG_PORTROLE           0x00
#define HUSB_REG_CONTROL            0x01
#define HUSB_REG_CONTROL1           0x02
#define HUSB_REG_MANUAL             0x03
#define HUSB_REG_RESET              0x04
#define HUSB_REG_MASK               0x05
#define HUSB_REG_MASK1              0x06
#define HUSB_REG_MASK2              0x07
#define HUSB_REG_INTERRUPT          0x09
#define HUSB_REG_INTERRUPT1         0x0A
#define HUSB_REG_INTERRUPT2         0x0B
#define HUSB_REG_USER_CFG0          0x0C
#define HUSB_REG_USER_CFG1          0x0D
#define HUSB_REG_USER_CFG2          0x0E
#define HUSB_REG_USER_CFG3          0x0F
#define HUSB_REG_GO_COMMAND         0x18
#define HUSB_REG_SRC_PDO            0x19
#define HUSB_REG_SNK_PPS_VOLTAGE    0x1A
#define HUSB_REG_SNK_PPS_CURRENT    0x1B
#define HUSB_REG_SNK_AVS_VOLTAGE    0x1C
#define HUSB_REG_SNK_AVS_CURRENT    0x1D
#define HUSB_REG_EPR_AVS_VOLTAGE    0x1E
#define HUSB_REG_EPR_AVS_CURRENT    0x20
#define HUSB_REG_SNK_PDP            0x21
#define HUSB_REG_EPR_PDP            0x22
#define HUSB_REG_STATUS             0x63
#define HUSB_REG_STATUS1            0x64
#define HUSB_REG_TYPE               0x65
#define HUSB_REG_DPDM_STATUS        0x66
#define HUSB_REG_CONTRACT_STATUS0   0x67
#define HUSB_REG_CONTRACT_STATUS1   0x68
#define HUSB_REG_SOURCECAP_INFO     0x69
#define HUSB_REG_SRC_PDO_5V         0x6A
#define HUSB_REG_SRC_PDO_9V         0x6B
#define HUSB_REG_SRC_PDO_12V        0x6C
#define HUSB_REG_SRC_PDO_15V        0x6D
#define HUSB_REG_SRC_PDO_20V        0x6E
#define HUSB_REG_SRC_PDO_28V        0x6F
#define HUSB_REG_SRC_PDO_36V        0x70
#define HUSB_REG_SRC_PDO_48V        0x71
#define HUSB_REG_SRC_PDO_PPS1       0x72
#define HUSB_REG_SRC_PDO_PPS2       0x73
#define HUSB_REG_SRC_PDO_PPS3       0x74
#define HUSB_REG_SRC_PPS_VOLTAGE    0x75
#define HUSB_REG_SRC_PDO_AVS        0x76
#define HUSB_REG_SRC_AVS_PDP        0x77
#define HUSB_REG_EPR_AVS_PDP        0x78
#define HUSB_REG_SRC_EPR_AVS        0x79
#define HUSB_REG_VBUS_MEASUREMENT   0x87
#define HUSB_REG_SRC_ALERT          0x88
#define HUSB_REG_MNF_OFST0          0x8C
#define HUSB_REG_MNF_OFST1          0x8D
#define HUSB_REG_MNF_OFST2          0x8E
#define HUSB_REG_MNF_OFST3          0x8F

/* Fixed PDO indices */
typedef enum {
    HUSB_FIXED_5V  = 0,
    HUSB_FIXED_9V  = 1,
    HUSB_FIXED_12V = 2,
    HUSB_FIXED_15V = 3,
    HUSB_FIXED_20V = 4,
    HUSB_FIXED_28V = 5,
    HUSB_FIXED_36V = 6,
    HUSB_FIXED_48V = 7,
    HUSB_FIXED_COUNT = 8
} husb_fixed_pdo_idx_t;

/* PDO select codes for register 0x19 (SRC_PDO[7:3]) */
#define HUSB_SEL_NONE        0x00
#define HUSB_SEL_5V          0x01
#define HUSB_SEL_9V          0x02
#define HUSB_SEL_12V         0x03
#define HUSB_SEL_15V         0x04
#define HUSB_SEL_20V         0x05
#define HUSB_SEL_PPS1        0x06
#define HUSB_SEL_PPS2        0x07
#define HUSB_SEL_PPS3        0x08
#define HUSB_SEL_AVS         0x09
#define HUSB_SEL_28V         0x18
#define HUSB_SEL_36V         0x1A
#define HUSB_SEL_48V         0x1C
#define HUSB_SEL_EPR_AVS     0x1E

/* GO_COMMAND codes (register 0x18) */
#define HUSB_GO_SELECT_PDO           0x01
#define HUSB_GO_GET_SRC_CAP          0x04
#define HUSB_GO_GET_MANUFACTURER_INFO 0x08
#define HUSB_GO_DISCOVER_IDENTITY    0x09
#define HUSB_GO_EPR_GET_SRC_CAP      0x18
#define HUSB_GO_EPR_MODE_ENTER       0x19
#define HUSB_GO_EPR_MODE_EXIT        0x1A
#define HUSB_GO_SOFT_RESET           0x1D
#define HUSB_GO_HARD_RESET           0x1E

/* Fixed PDO description */
typedef struct {
    uint16_t voltage_mv;
    uint16_t current_ma;
    bool     detected;
    bool     is_epr;
    uint8_t  pdo_select_code;
} husb_fixed_pdo_info_t;

/* PPS PDO description */
typedef struct {
    uint16_t min_mv;
    uint16_t max_mv;
    uint16_t max_current_ma;
    bool     detected;
    uint8_t  pdo_select_code;
} husb_pps_pdo_info_t;

/* AVS PDO description */
typedef struct {
    uint16_t min_mv;
    uint16_t max_mv;
    uint16_t max_pdp_w;
    bool     detected;
    bool     is_epr;
    uint8_t  pdo_select_code;
} husb_avs_pdo_info_t;

/* HUSB238A hardware fault & source alert status */
typedef struct {
    bool attached;
    bool tsd;              /* HUSB238A internal thermal shutdown */
    bool chip_fault;       /* STATUS1.FAULT */
    bool vbus_ov;          /* INTERRUPT1.I_VBUS_OV */
    bool vbus_uv;          /* INTERRUPT2.I_VBUS_UV */
    bool detach_event;     /* INTERRUPT1.I_DETACH */
    bool exit_epr_event;   /* INTERRUPT.I_Exit_EPR */
    bool src_alert_ovp;    /* SRC_ALERT.OVP_EVENT */
    bool src_alert_otp;    /* SRC_ALERT.OTP_EVENT */
    bool src_alert_ocp;    /* SRC_ALERT.OCP_EVENT */
} husb238a_faults_t;

/* Full capabilities snapshot */
typedef struct {
    bool     attached;
    bool     in_epr_mode;
    bool     epr_mode_capable;
    bool     epr_caps_cached;
    bool     ams_busy;

    /* Active contract */
    uint8_t     contract_code;         /* from 0x67 [7:4] */
    const char *contract_name;
    uint16_t    contract_voltage_mv;
    uint16_t    contract_current_ma;

    /* Available PDOs */
    husb_fixed_pdo_info_t fixed_pdos[HUSB_FIXED_COUNT];
    husb_pps_pdo_info_t   pps_pdos[3];
    husb_avs_pdo_info_t   avs_pdo;
    husb_avs_pdo_info_t   epr_avs_pdo;

    uint8_t  fixed_count;
    uint8_t  pps_count;
    uint32_t caps_signature;           /* Changes whenever PDO availability/ratings change */
} husb238a_caps_t;

/* Comprehensive Adapter & Cable Diagnostics */
typedef struct {
    bool     attached;
    bool     pd_active;
    bool     in_epr_mode;
    bool     epr_mode_capable;

    bool     cc_pd_busy;             /* TYPE[7] CC_RX_ACTIVE (true = PD traffic active) */
    uint16_t cc_advertised_ma;       /* 500, 1500, or 3000 mA from STATUS.BC_LVL */
    uint16_t cable_max_current_ma;
    uint16_t cable_max_voltage_v;
    const char *cable_type_str;

    bool     drp;
    bool     drd;
    bool     usb_comms;
    bool     unconstrained_pwr;
    bool     vdm_supported;

    uint16_t vid;
    uint16_t pid;

    uint8_t  fixed_count;
    uint8_t  pps_count;
    bool     avs_detected;
    bool     epr_avs_detected;
    uint32_t max_source_power_w;
    uint16_t max_voltage_mv;
    uint16_t max_current_ma;

    const char *contract_name;
    uint16_t contract_voltage_mv;
    uint16_t contract_current_ma;
    uint32_t contract_power_mw;
} husb238a_adapter_info_t;

/* Pure register decode helpers (exposed for unit testing) */
uint16_t husb238a_decode_contract_current_ma(uint8_t contract_code, uint8_t contract1_reg, uint8_t bc_lvl);
uint16_t husb238a_decode_pps_min_mv(uint8_t pps_v_reg);
uint16_t husb238a_decode_avs_min_mv(uint8_t avs_reg);
uint16_t husb238a_decode_bc_lvl_ma(uint8_t bc_lvl);

/* Driver API */
bool     husb238a_init(void);
uint8_t  husb238a_get_i2c_addr(void);
bool     husb238a_is_present(void);
bool     husb238a_refresh_source_caps(void);
bool     husb238a_discover_epr_caps(void);
void     husb238a_invalidate_epr_cache(void);
bool     husb238a_read_caps(husb238a_caps_t *caps);
bool     husb238a_read_faults(husb238a_faults_t *faults);
bool     husb238a_read_adapter_info(husb238a_adapter_info_t *info);

bool     husb238a_request_fixed_pdo(uint8_t pdo_select_code);
bool     husb238a_request_pps(uint8_t pps_num, uint16_t target_mv, uint16_t target_ma);
bool     husb238a_request_epr_avs(uint16_t target_mv, uint16_t target_ma);
bool     husb238a_enter_epr(void);
bool     husb238a_exit_epr(void);

#ifdef __cplusplus
}
#endif

#endif /* HUSB238A_DRV_H */
