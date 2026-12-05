/*
 * GD32C113 IO 板 CANopen 对象字典定义（CANopenNode v4 格式）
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

/*******************************************************************************
    OD data
*******************************************************************************/
OD_ATTR_PERSIST_COMM OD_PERSIST_COMM_t OD_PERSIST_COMM = {
    .x1000_deviceType = 0x000F0191U,            /* CiA 401: DI + DO + AI + AO */
    .x1005_COB_ID_SYNCMessage = 0x00000080U,
    .x1006_communicationCyclePeriod = 0U,
    .x1014_COB_ID_EMCY = 0x00000080U,           /* + node-ID */
    .x1017_producerHeartbeatTime = 1000U,       /* ms */
    .x1018_identity = {
        .highestSub_indexSupported = 0x04U,
        .vendor_ID = 0x00000000U,
        .productCode = 0x0000C113U,             /* GD32C113 */
        .revisionNumber = APP_SW_VERSION,
        .serialNumber = 0x00000000U             /* 启动时由芯片 UID 填入 */
    },
    .x1400_RPDOCommunicationParameter = {
        .highestSub_indexSupported = 0x05U,
        .COB_IDUsedByRPDO = 0x00000200U,        /* + node-ID, valid */
        .transmissionType = 0xFEU,              /* event driven */
        .eventTimer = 0x0000U
    },
    .x1600_RPDOMappingParameter = {
        .numberOfMappedApplicationObjectsInPDO = 0x03U,
        .applicationObject = {
            0x62000108U,                        /* 0x6200:01 DO 8-bit (LED1~8) */
            0x64110110U,                        /* 0x6411:01 AO 16-bit (DAC 0~4095) */
            0x20020008U                         /* 0x2002:00 LED mode (0=Manual, 1=Auto) */
        }
    },
    .x1800_TPDOCommunicationParameter = {
        .highestSub_indexSupported = 0x06U,
        .COB_IDUsedByTPDO = 0x40000180U,        /* + node-ID, valid, no RTR */
        .transmissionType = 0xFEU,              /* event timer */
        .inhibitTime = 0x0000U,
        .eventTimer = 100U,                     /* 100 ms */
        .SYNCStartValue = 0x00U
    },
    .x1A00_TPDOMappingParameter = {
        .numberOfMappedApplicationObjectsInPDO = 0x06U,
        .applicationObject = {
            0x60000108U,                        /* 0x6000:01 DI 8-bit (P1 跳线) */
            0x62000108U,                        /* 0x6200:01 DO 回读 8-bit */
            0x64010110U,                        /* 0x6401:01 AI ADC 16-bit */
            0x64110110U,                        /* 0x6411:01 AO DAC 回读 16-bit */
            0x20010108U,                        /* 0x2001:01 flags */
            0x20010208U                         /* 0x2001:02 CAN bus alive */
        }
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
    .x1F57_flashStatusId = {FW_RELEASE ? CO_OTA_ST_OK : CO_OTA_ST_UNSUPPORTED},
    .x2000_bootCount = 0U,
    .x2001_boardStatus = {
        .highestSub_indexSupported = 0x04U,
        .flags = 0U,
        .busAlive = 0U,
        .appSize = 0U,
        .fwMode = FW_RELEASE ? 1U : 0U
    },
    .x2002_ledMode = LED_MODE_AUTO,
    .x6000_readInput8Bit_sub0 = 1U,
    .x6000_readInput8Bit = {0U},
    .x6200_writeOutput8Bit_sub0 = 1U,
    .x6200_writeOutput8Bit = {0U},
    .x6401_readAnalogueInput16Bit_sub0 = 1U,
    .x6401_readAnalogueInput16Bit = {0},
    .x6411_writeAnalogueOutput16Bit_sub0 = 1U,
    .x6411_writeAnalogueOutput16Bit = {0}
};

/*******************************************************************************
    OD objects
*******************************************************************************/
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
    OD_obj_record_t o_1400_RPDOCommunicationParameter[4];
    OD_obj_record_t o_1600_RPDOMappingParameter[9];
    OD_obj_record_t o_1800_TPDOCommunicationParameter[6];
    OD_obj_record_t o_1A00_TPDOMappingParameter[9];
    OD_obj_array_t  o_1F50_programData;
    OD_obj_array_t  o_1F51_programControl;
    OD_obj_array_t  o_1F56_programSoftwareId;
    OD_obj_array_t  o_1F57_flashStatusId;
    OD_obj_var_t    o_2000_bootCount;
    OD_obj_record_t o_2001_boardStatus[5];
    OD_obj_var_t    o_2002_ledMode;
    OD_obj_array_t  o_6000_readInput8Bit;
    OD_obj_array_t  o_6200_writeOutput8Bit;
    OD_obj_array_t  o_6401_readAnalogueInput16Bit;
    OD_obj_array_t  o_6411_writeAnalogueOutput16Bit;
} ODObjs_t;

#define MAP_SUB(rec, n) {                                                   \
        .dataOrig = &OD_PERSIST_COMM.rec.applicationObject[(n) - 1],       \
        .subIndex = (n),                                                   \
        .attribute = ODA_SDO_RW | ODA_MB,                                  \
        .dataLength = 4                                                    \
    }

static CO_PROGMEM ODObjs_t ODObjs = {
    .o_1000_deviceType = {
        .dataOrig = &OD_PERSIST_COMM.x1000_deviceType,
        .attribute = ODA_SDO_R | ODA_MB,
        .dataLength = 4
    },
    .o_1001_errorRegister = {
        .dataOrig = &OD_RAM.x1001_errorRegister,
        .attribute = ODA_SDO_R | ODA_TPDO,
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
         .attribute = ODA_SDO_R | ODA_TPDO | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_RAM.x1200_SDOServerParameter.COB_IDServerToClientTx, .subIndex = 2,
         .attribute = ODA_SDO_R | ODA_TPDO | ODA_MB, .dataLength = 4}
    },
    .o_1400_RPDOCommunicationParameter = {
        {.dataOrig = &OD_PERSIST_COMM.x1400_RPDOCommunicationParameter.highestSub_indexSupported, .subIndex = 0,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_PERSIST_COMM.x1400_RPDOCommunicationParameter.COB_IDUsedByRPDO, .subIndex = 1,
         .attribute = ODA_SDO_RW | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_PERSIST_COMM.x1400_RPDOCommunicationParameter.transmissionType, .subIndex = 2,
         .attribute = ODA_SDO_RW, .dataLength = 1},
        {.dataOrig = &OD_PERSIST_COMM.x1400_RPDOCommunicationParameter.eventTimer, .subIndex = 5,
         .attribute = ODA_SDO_RW | ODA_MB, .dataLength = 2}
    },
    .o_1600_RPDOMappingParameter = {
        {.dataOrig = &OD_PERSIST_COMM.x1600_RPDOMappingParameter.numberOfMappedApplicationObjectsInPDO,
         .subIndex = 0, .attribute = ODA_SDO_RW, .dataLength = 1},
        MAP_SUB(x1600_RPDOMappingParameter, 1), MAP_SUB(x1600_RPDOMappingParameter, 2),
        MAP_SUB(x1600_RPDOMappingParameter, 3), MAP_SUB(x1600_RPDOMappingParameter, 4),
        MAP_SUB(x1600_RPDOMappingParameter, 5), MAP_SUB(x1600_RPDOMappingParameter, 6),
        MAP_SUB(x1600_RPDOMappingParameter, 7), MAP_SUB(x1600_RPDOMappingParameter, 8)
    },
    .o_1800_TPDOCommunicationParameter = {
        {.dataOrig = &OD_PERSIST_COMM.x1800_TPDOCommunicationParameter.highestSub_indexSupported, .subIndex = 0,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_PERSIST_COMM.x1800_TPDOCommunicationParameter.COB_IDUsedByTPDO, .subIndex = 1,
         .attribute = ODA_SDO_RW | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_PERSIST_COMM.x1800_TPDOCommunicationParameter.transmissionType, .subIndex = 2,
         .attribute = ODA_SDO_RW, .dataLength = 1},
        {.dataOrig = &OD_PERSIST_COMM.x1800_TPDOCommunicationParameter.inhibitTime, .subIndex = 3,
         .attribute = ODA_SDO_RW | ODA_MB, .dataLength = 2},
        {.dataOrig = &OD_PERSIST_COMM.x1800_TPDOCommunicationParameter.eventTimer, .subIndex = 5,
         .attribute = ODA_SDO_RW | ODA_MB, .dataLength = 2},
        {.dataOrig = &OD_PERSIST_COMM.x1800_TPDOCommunicationParameter.SYNCStartValue, .subIndex = 6,
         .attribute = ODA_SDO_RW, .dataLength = 1}
    },
    .o_1A00_TPDOMappingParameter = {
        {.dataOrig = &OD_PERSIST_COMM.x1A00_TPDOMappingParameter.numberOfMappedApplicationObjectsInPDO,
         .subIndex = 0, .attribute = ODA_SDO_RW, .dataLength = 1},
        MAP_SUB(x1A00_TPDOMappingParameter, 1), MAP_SUB(x1A00_TPDOMappingParameter, 2),
        MAP_SUB(x1A00_TPDOMappingParameter, 3), MAP_SUB(x1A00_TPDOMappingParameter, 4),
        MAP_SUB(x1A00_TPDOMappingParameter, 5), MAP_SUB(x1A00_TPDOMappingParameter, 6),
        MAP_SUB(x1A00_TPDOMappingParameter, 7), MAP_SUB(x1A00_TPDOMappingParameter, 8)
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
    .o_2001_boardStatus = {
        {.dataOrig = &OD_RAM.x2001_boardStatus.highestSub_indexSupported, .subIndex = 0,
         .attribute = ODA_SDO_R, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_boardStatus.flags, .subIndex = 1,
         .attribute = ODA_SDO_R | ODA_TPDO, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_boardStatus.busAlive, .subIndex = 2,
         .attribute = ODA_SDO_R | ODA_TPDO, .dataLength = 1},
        {.dataOrig = &OD_RAM.x2001_boardStatus.appSize, .subIndex = 3,
         .attribute = ODA_SDO_R | ODA_MB, .dataLength = 4},
        {.dataOrig = &OD_RAM.x2001_boardStatus.fwMode, .subIndex = 4,
         .attribute = ODA_SDO_R, .dataLength = 1}
    },
    .o_2002_ledMode = {
        .dataOrig = &OD_RAM.x2002_ledMode,
        .attribute = ODA_SDO_RW | ODA_RPDO | ODA_TPDO,
        .dataLength = 1
    },
    .o_6000_readInput8Bit = {
        .dataOrig0 = &OD_RAM.x6000_readInput8Bit_sub0,
        .dataOrig = &OD_RAM.x6000_readInput8Bit[0],
        .attribute0 = ODA_SDO_R,
        .attribute = ODA_SDO_R | ODA_TPDO,
        .dataElementLength = 1,
        .dataElementSizeof = sizeof(uint8_t)
    },
    .o_6200_writeOutput8Bit = {
        .dataOrig0 = &OD_RAM.x6200_writeOutput8Bit_sub0,
        .dataOrig = &OD_RAM.x6200_writeOutput8Bit[0],
        .attribute0 = ODA_SDO_R,
        .attribute = ODA_SDO_RW | ODA_RPDO | ODA_TPDO,
        .dataElementLength = 1,
        .dataElementSizeof = sizeof(uint8_t)
    },
    .o_6401_readAnalogueInput16Bit = {
        .dataOrig0 = &OD_RAM.x6401_readAnalogueInput16Bit_sub0,
        .dataOrig = &OD_RAM.x6401_readAnalogueInput16Bit[0],
        .attribute0 = ODA_SDO_R,
        .attribute = ODA_SDO_R | ODA_TPDO | ODA_MB,
        .dataElementLength = 2,
        .dataElementSizeof = sizeof(int16_t)
    },
    .o_6411_writeAnalogueOutput16Bit = {
        .dataOrig0 = &OD_RAM.x6411_writeAnalogueOutput16Bit_sub0,
        .dataOrig = &OD_RAM.x6411_writeAnalogueOutput16Bit[0],
        .attribute0 = ODA_SDO_R,
        .attribute = ODA_SDO_RW | ODA_RPDO | ODA_TPDO | ODA_MB,
        .dataElementLength = 2,
        .dataElementSizeof = sizeof(int16_t)
    }
};

/*******************************************************************************
    Object dictionary (strictly ascending index order)
*******************************************************************************/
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
    {0x1400, 0x04, ODT_REC, &ODObjs.o_1400_RPDOCommunicationParameter, NULL},
    {0x1600, 0x09, ODT_REC, &ODObjs.o_1600_RPDOMappingParameter, NULL},
    {0x1800, 0x06, ODT_REC, &ODObjs.o_1800_TPDOCommunicationParameter, NULL},
    {0x1A00, 0x09, ODT_REC, &ODObjs.o_1A00_TPDOMappingParameter, NULL},
    {0x1F50, 0x02, ODT_ARR, &ODObjs.o_1F50_programData, NULL},
    {0x1F51, 0x02, ODT_ARR, &ODObjs.o_1F51_programControl, NULL},
    {0x1F56, 0x02, ODT_ARR, &ODObjs.o_1F56_programSoftwareId, NULL},
    {0x1F57, 0x02, ODT_ARR, &ODObjs.o_1F57_flashStatusId, NULL},
    {0x2000, 0x01, ODT_VAR, &ODObjs.o_2000_bootCount, NULL},
    {0x2001, 0x05, ODT_REC, &ODObjs.o_2001_boardStatus, NULL},
    {0x2002, 0x01, ODT_VAR, &ODObjs.o_2002_ledMode, NULL},
    {0x6000, 0x02, ODT_ARR, &ODObjs.o_6000_readInput8Bit, NULL},
    {0x6200, 0x02, ODT_ARR, &ODObjs.o_6200_writeOutput8Bit, NULL},
    {0x6401, 0x02, ODT_ARR, &ODObjs.o_6401_readAnalogueInput16Bit, NULL},
    {0x6411, 0x02, ODT_ARR, &ODObjs.o_6411_writeAnalogueOutput16Bit, NULL},
    {0x0000, 0x00, 0, NULL, NULL}
};

static OD_t _OD = {
    (sizeof(ODList) / sizeof(ODList[0])) - 1U,
    &ODList[0]
};

OD_t *OD = &_OD;
