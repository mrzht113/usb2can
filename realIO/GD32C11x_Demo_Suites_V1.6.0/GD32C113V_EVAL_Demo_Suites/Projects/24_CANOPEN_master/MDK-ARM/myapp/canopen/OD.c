/*
 * GD32C113 CANopen 主站对象字典实现（CANopenNode v4 格式）
 */
#define OD_DEFINITION
#include "301/CO_ODinterface.h"
#include "OD.h"
#include "app.h"
#include "boot_shared.h"

#if CO_VERSION_MAJOR < 4
#error This Object dictionary is compatible with CANopenNode V4.0 and above!
#endif

static const char s_dev_name[] = APP_DEVICE_NAME;
static const char s_hw_ver[]   = APP_HW_VER_STR;
static const char s_sw_ver[]   = APP_SW_VER_STR;

OD_ATTR_PERSIST_COMM OD_PERSIST_COMM_t OD_PERSIST_COMM = {
    .x1000_deviceType = 0x0000012EU,            /* CiA 302 NMT Master / Manager */
    .x1005_COB_ID_SYNCMessage = 0x40000080U,    /* bit30=1: SYNC Producer (0x80) */
    .x1006_communicationCyclePeriod = 0U,       /* 默认 0（按需/串口 sync 命令开启周期 SYNC） */
    .x1014_COB_ID_EMCY = 0x00000080U,
    .x1017_producerHeartbeatTime = 1000U,       /* 主站 1 s 心跳 (0x701) */
    .x1018_identity = {
        .highestSub_indexSupported = 0x04U,
        .vendor_ID = 0x00000000U,
        .productCode = 0x0001C113U,             /* GD32C113 Master */
        .revisionNumber = APP_SW_VERSION,
        .serialNumber = 0x00000000U
    }
};

OD_ATTR_RAM OD_RAM_t OD_RAM = {
    .x1001_errorRegister = 0x00U,
    .x1200_SDOServerParameter = {
        .highestSub_indexSupported = 0x02U,
        .COB_IDClientToServerRx = 0x00000600U,
        .COB_IDServerToClientTx = 0x00000580U
    },
    .x1280_SDOClientParameter = {
        .highestSub_indexSupported = 0x03U,
        .COB_IDClientToServerTx = 0x80000000U,  /* 初始禁用，通信前由 CO_SDOclient_setup 动态指向目标从站 */
        .COB_IDServerToClientRx = 0x80000000U,
        .nodeIDOfTheSDOServer = 0x00U
    },
    .x1F50_programData_sub0 = 1U,
    .x1F51_programControl_sub0 = 1U,
    .x1F51_programControl = {0U},
    .x1F56_programSoftwareId_sub0 = 1U,
    .x1F56_programSoftwareId = {0U},
    .x1F57_flashStatusId_sub0 = 1U,
    .x1F57_flashStatusId = {FW_RELEASE ? CO_OTA_ST_OK : CO_OTA_ST_UNSUPPORTED},
    .x2000_bootCount = 0U,
    .x2001_masterStatus = {
        .highestSub_indexSupported = 0x05U,
        .flags = 0U,
        .busAlive = 0U,
        .appSize = 0U,
        .fwMode = FW_RELEASE ? 1U : 0U,
        .onlineSlaves = 0U
    },
    .x2002_masterControl = 0U
};

typedef struct {
    OD_obj_var_t    o_1000_deviceType;
    OD_obj_var_t    o_1001_errorRegister;
    OD_obj_var_t    o_1005_COB_ID_SYNCMessage;
    OD_obj_var_t    o_1006_communicationCyclePeriod;
    OD_obj_var_t    o_1008_deviceName;
    OD_obj_var_t    o_1009_hardwareVersion;
    OD_obj_var_t    o_100A_softwareVersion;
    OD_obj_var_t    o_1014_COB_ID_EMCY;
    OD_obj_var_t    o_1017_producerHeartbeatTime;
    OD_obj_record_t o_1018_identity[5];
    OD_obj_record_t o_1200_SDOServerParameter[3];
    OD_obj_record_t o_1280_SDOClientParameter[4];
    OD_obj_array_t  o_1F50_programData;
    OD_obj_array_t  o_1F51_programControl;
    OD_obj_array_t  o_1F56_programSoftwareId;
    OD_obj_array_t  o_1F57_flashStatusId;
    OD_obj_var_t    o_2000_bootCount;
    OD_obj_record_t o_2001_masterStatus[6];
    OD_obj_var_t    o_2002_masterControl;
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
    .o_1005_COB_ID_SYNCMessage = {
        .dataOrig = &OD_PERSIST_COMM.x1005_COB_ID_SYNCMessage,
        .attribute = ODA_SDO_RW | ODA_MB,
        .dataLength = 4
    },
    .o_1006_communicationCyclePeriod = {
        .dataOrig = &OD_PERSIST_COMM.x1006_communicationCyclePeriod,
        .attribute = ODA_SDO_RW | ODA_MB,
        .dataLength = 4
    },
    .o_1008_deviceName = {
        .dataOrig = (void *)s_dev_name,
        .attribute = ODA_SDO_R | ODA_STR,
        .dataLength = sizeof(s_dev_name) - 1U
    },
    .o_1009_hardwareVersion = {
        .dataOrig = (void *)s_hw_ver,
        .attribute = ODA_SDO_R | ODA_STR,
        .dataLength = sizeof(s_hw_ver) - 1U
    },
    .o_100A_softwareVersion = {
        .dataOrig = (void *)s_sw_ver,
        .attribute = ODA_SDO_R | ODA_STR,
        .dataLength = sizeof(s_sw_ver) - 1U
    },
    .o_1014_COB_ID_EMCY = {
        .dataOrig = &OD_PERSIST_COMM.x1014_COB_ID_EMCY,
        .attribute = ODA_SDO_RW | ODA_MB,
        .dataLength = 4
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
    .o_1280_SDOClientParameter = {
        {.dataOrig = &OD_RAM.x1280_SDOClientParameter.highestSub_indexSupported, .subIndex = 0,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x1280_SDOClientParameter.COB_IDClientToServerTx, .subIndex = 1,
         .attribute = ODA_SDO_RW | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_RAM.x1280_SDOClientParameter.COB_IDServerToClientRx, .subIndex = 2,
         .attribute = ODA_SDO_RW | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_RAM.x1280_SDOClientParameter.nodeIDOfTheSDOServer, .subIndex = 3,
         .attribute = ODA_SDO_RW, .dataLength = 1}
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
    .o_2000_bootCount = {
        .dataOrig = &OD_RAM.x2000_bootCount,
        .attribute = ODA_SDO_R | ODA_MB,
        .dataLength = 4
    },
    .o_2001_masterStatus = {
        {.dataOrig = &OD_RAM.x2001_masterStatus.highestSub_indexSupported, .subIndex = 0,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_masterStatus.flags, .subIndex = 1,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_masterStatus.busAlive, .subIndex = 2,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_masterStatus.appSize, .subIndex = 3,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_RAM.x2001_masterStatus.fwMode, .subIndex = 4,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_masterStatus.onlineSlaves, .subIndex = 5,
         .attribute = ODA_SDO_R, .dataLength = 1}
    },
    .o_2002_masterControl = {
        .dataOrig = &OD_RAM.x2002_masterControl,
        .attribute = ODA_SDO_RW,
        .dataLength = 1
    }
};

static OD_ATTR_OD OD_entry_t ODList[] = {
    {0x1000, 0x01, ODT_VAR, &ODObjs.o_1000_deviceType, NULL},
    {0x1001, 0x01, ODT_VAR, &ODObjs.o_1001_errorRegister, NULL},
    {0x1005, 0x01, ODT_VAR, &ODObjs.o_1005_COB_ID_SYNCMessage, NULL},
    {0x1006, 0x01, ODT_VAR, &ODObjs.o_1006_communicationCyclePeriod, NULL},
    {0x1008, 0x01, ODT_VAR, &ODObjs.o_1008_deviceName, NULL},
    {0x1009, 0x01, ODT_VAR, &ODObjs.o_1009_hardwareVersion, NULL},
    {0x100A, 0x01, ODT_VAR, &ODObjs.o_100A_softwareVersion, NULL},
    {0x1014, 0x01, ODT_VAR, &ODObjs.o_1014_COB_ID_EMCY, NULL},
    {0x1017, 0x01, ODT_VAR, &ODObjs.o_1017_producerHeartbeatTime, NULL},
    {0x1018, 0x05, ODT_REC, &ODObjs.o_1018_identity, NULL},
    {0x1200, 0x03, ODT_REC, &ODObjs.o_1200_SDOServerParameter, NULL},
    {0x1280, 0x04, ODT_REC, &ODObjs.o_1280_SDOClientParameter, NULL},
    {0x1F50, 0x02, ODT_ARR, &ODObjs.o_1F50_programData, NULL},
    {0x1F51, 0x02, ODT_ARR, &ODObjs.o_1F51_programControl, NULL},
    {0x1F56, 0x02, ODT_ARR, &ODObjs.o_1F56_programSoftwareId, NULL},
    {0x1F57, 0x02, ODT_ARR, &ODObjs.o_1F57_flashStatusId, NULL},
    {0x2000, 0x01, ODT_VAR, &ODObjs.o_2000_bootCount, NULL},
    {0x2001, 0x06, ODT_REC, &ODObjs.o_2001_masterStatus, NULL},
    {0x2002, 0x01, ODT_VAR, &ODObjs.o_2002_masterControl, NULL},
    {0x0000, 0x00, 0, NULL, NULL}
};

static OD_t _OD = {
    (sizeof(ODList) / sizeof(ODList[0])) - 1U,
    &ODList[0]
};

OD_t *OD = &_OD;
