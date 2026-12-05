/*
 * GD32C113 CANopen Bootloader 精简对象字典实现
 */
#define OD_DEFINITION
#include "301/CO_ODinterface.h"
#include "OD.h"
#include "boot_shared.h"

static const char s_bl_name[]   = "GD32C113_CANOPEN_MBL";
static const char s_bl_hw_ver[] = "1.0";
static const char s_bl_sw_ver[] = "0.0";

OD_ATTR_PERSIST_COMM OD_PERSIST_COMM_t OD_PERSIST_COMM = {
    .x1000_deviceType = 0x000F0191U,
    .x1017_producerHeartbeatTime = 1000U,
    .x1018_identity = {
        .highestSub_indexSupported = 0x04U,
        .vendor_ID = 0x00000000U,
        .productCode = 0x0000C113U,
        .revisionNumber = 0x00000000U,          /* Bootloader 修订号 0.0 */
        .serialNumber = 0x00000000U             /* 启动时填入芯片 UID CRC32 */
    }
};

OD_ATTR_RAM OD_RAM_t OD_RAM = {
    .x1001_errorRegister = 0x00U,
    .x1200_SDOServerParameter = {
        .highestSub_indexSupported = 0x02U,
        .COB_IDClientToServerRx = 0x00000600U,
        .COB_IDServerToClientTx = 0x00000580U
    },
    .x1F50_programData_sub0 = 1U,
    .x1F51_programControl_sub0 = 1U,
    .x1F51_programControl = {0U},
    .x1F56_programSoftwareId_sub0 = 1U,
    .x1F56_programSoftwareId = {0U},
    .x1F57_flashStatusId_sub0 = 1U,
    .x1F57_flashStatusId = {CO_OTA_ST_OK},
    .x2001_boardStatus = {
        .highestSub_indexSupported = 0x04U,
        .flags = 0U,
        .busAlive = 0U,
        .appSize = 0U,
        .fwMode = 2U                            /* 2 = Bootloader */
    }
};

typedef struct {
    OD_obj_var_t    o_1000_deviceType;
    OD_obj_var_t    o_1001_errorRegister;
    OD_obj_var_t    o_1008_deviceName;
    OD_obj_var_t    o_1009_hardwareVersion;
    OD_obj_var_t    o_100A_softwareVersion;
    OD_obj_var_t    o_1017_producerHeartbeatTime;
    OD_obj_record_t o_1018_identity[5];
    OD_obj_record_t o_1200_SDOServerParameter[3];
    OD_obj_array_t  o_1F50_programData;
    OD_obj_array_t  o_1F51_programControl;
    OD_obj_array_t  o_1F56_programSoftwareId;
    OD_obj_array_t  o_1F57_flashStatusId;
    OD_obj_record_t o_2001_boardStatus[5];
} ODObjs_t;

static CO_PROGMEM ODObjs_t ODObjs = {
    .o_1000_deviceType = {
        .dataOrig = &OD_PERSIST_COMM.x1000_deviceType,
        .attribute = ODA_SDO_R | ODA_MB,
        .dataLength = 4
    },
    .o_1001_errorRegister = {
        .dataOrig = &OD_RAM.x1001_errorRegister,
        .attribute = ODA_SDO_R,
        .dataLength = 1
    },
    .o_1008_deviceName = {
        .dataOrig = (void *)s_bl_name,
        .attribute = ODA_SDO_R | ODA_STR,
        .dataLength = sizeof(s_bl_name) - 1U
    },
    .o_1009_hardwareVersion = {
        .dataOrig = (void *)s_bl_hw_ver,
        .attribute = ODA_SDO_R | ODA_STR,
        .dataLength = sizeof(s_bl_hw_ver) - 1U
    },
    .o_100A_softwareVersion = {
        .dataOrig = (void *)s_bl_sw_ver,
        .attribute = ODA_SDO_R | ODA_STR,
        .dataLength = sizeof(s_bl_sw_ver) - 1U
    },
    .o_1017_producerHeartbeatTime = {
        .dataOrig = &OD_PERSIST_COMM.x1017_producerHeartbeatTime,
        .attribute = ODA_SDO_RW | ODA_MB,
        .dataLength = 2
    },
    .o_1018_identity = {
        {.dataOrig = &OD_PERSIST_COMM.x1018_identity.highestSub_indexSupported, .subIndex = 0,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_PERSIST_COMM.x1018_identity.vendor_ID, .subIndex = 1,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_PERSIST_COMM.x1018_identity.productCode, .subIndex = 2,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_PERSIST_COMM.x1018_identity.revisionNumber, .subIndex = 3,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_PERSIST_COMM.x1018_identity.serialNumber, .subIndex = 4,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4}
    },
    .o_1200_SDOServerParameter = {
        {.dataOrig = &OD_RAM.x1200_SDOServerParameter.highestSub_indexSupported, .subIndex = 0,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x1200_SDOServerParameter.COB_IDClientToServerRx, .subIndex = 1,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_RAM.x1200_SDOServerParameter.COB_IDServerToClientTx, .subIndex = 2,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4}
    },
    .o_1F50_programData = {
        .dataOrig0 = &OD_RAM.x1F50_programData_sub0,
        .dataOrig = NULL,
        .attribute0 = ODA_SDO_R,
        .attribute = ODA_SDO_W,
        .dataElementLength = 0,
        .dataElementSizeof = 0
    },
    .o_1F51_programControl = {
        .dataOrig0 = &OD_RAM.x1F51_programControl_sub0,
        .dataOrig = &OD_RAM.x1F51_programControl[0],
        .attribute0 = ODA_SDO_R,
        .attribute = ODA_SDO_RW,
        .dataElementLength = 1,
        .dataElementSizeof = sizeof(uint8_t)
    },
    .o_1F56_programSoftwareId = {
        .dataOrig0 = &OD_RAM.x1F56_programSoftwareId_sub0,
        .dataOrig = &OD_RAM.x1F56_programSoftwareId[0],
        .attribute0 = ODA_SDO_R,
        .attribute = ODA_SDO_R | ODA_MB,
        .dataElementLength = 4,
        .dataElementSizeof = sizeof(uint32_t)
    },
    .o_1F57_flashStatusId = {
        .dataOrig0 = &OD_RAM.x1F57_flashStatusId_sub0,
        .dataOrig = &OD_RAM.x1F57_flashStatusId[0],
        .attribute0 = ODA_SDO_R,
        .attribute = ODA_SDO_R | ODA_MB,
        .dataElementLength = 4,
        .dataElementSizeof = sizeof(uint32_t)
    },
    .o_2001_boardStatus = {
        {.dataOrig = &OD_RAM.x2001_boardStatus.highestSub_indexSupported, .subIndex = 0,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_boardStatus.flags, .subIndex = 1,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_boardStatus.busAlive, .subIndex = 2,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_boardStatus.appSize, .subIndex = 3,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_RAM.x2001_boardStatus.fwMode, .subIndex = 4,
         .attribute = ODA_SDO_R, .dataLength = 1}
    }
};

static OD_ATTR_OD OD_entry_t ODList[] = {
    {0x1000, 0x01, ODT_VAR, &ODObjs.o_1000_deviceType, NULL},
    {0x1001, 0x01, ODT_VAR, &ODObjs.o_1001_errorRegister, NULL},
    {0x1008, 0x01, ODT_VAR, &ODObjs.o_1008_deviceName, NULL},
    {0x1009, 0x01, ODT_VAR, &ODObjs.o_1009_hardwareVersion, NULL},
    {0x100A, 0x01, ODT_VAR, &ODObjs.o_100A_softwareVersion, NULL},
    {0x1017, 0x01, ODT_VAR, &ODObjs.o_1017_producerHeartbeatTime, NULL},
    {0x1018, 0x05, ODT_REC, &ODObjs.o_1018_identity, NULL},
    {0x1200, 0x03, ODT_REC, &ODObjs.o_1200_SDOServerParameter, NULL},
    {0x1F50, 0x02, ODT_ARR, &ODObjs.o_1F50_programData, NULL},
    {0x1F51, 0x02, ODT_ARR, &ODObjs.o_1F51_programControl, NULL},
    {0x1F56, 0x02, ODT_ARR, &ODObjs.o_1F56_programSoftwareId, NULL},
    {0x1F57, 0x02, ODT_ARR, &ODObjs.o_1F57_flashStatusId, NULL},
    {0x2001, 0x05, ODT_REC, &ODObjs.o_2001_boardStatus, NULL},
    {0x0000, 0x00, 0, NULL, NULL}
};

static OD_t _OD = {
    (sizeof(ODList) / sizeof(ODList[0])) - 1U,
    &ODList[0]
};

OD_t *OD = &_OD;
