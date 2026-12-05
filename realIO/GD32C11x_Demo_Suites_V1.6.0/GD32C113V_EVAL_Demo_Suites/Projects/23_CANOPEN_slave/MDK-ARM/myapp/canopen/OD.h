/*
 * GD32C113 IO 板 CANopen 对象字典（CANopenNode v4，CiA 301 + CiA 401 + CiA 302-3）
 *
 *   0x1000 Device Type (CiA 401)   0x1001 Error Register       0x1005/0x1006 SYNC
 *   0x1008/0x1009/0x100A 名称/版本  0x1014 COB-ID EMCY          0x1017 Heartbeat (1000 ms)
 *   0x1018 Identity (0xC113/UID)   0x1200 SDO Server
 *   0x1400/0x1600 RPDO1 (0x200+ID): 0x6200:01 DO (u8), 0x6411:01 AO (i16), 0x2002 LED mode (u8)
 *   0x1800/0x1A00 TPDO1 (0x180+ID, 100 ms):
 *       0x6000:01 DI (u8), 0x6200:01 DO (u8), 0x6401:01 AI (i16), 0x6411:01 AO (i16),
 *       0x2001:01 flags (u8), 0x2001:02 bus_alive (u8)
 *   0x1F50/0x1F51/0x1F56/0x1F57 CiA 302-3 OTA（程序数据/控制/CRC32/状态）
 *   0x2000 boot_count              0x2001 board_status         0x2002 led_mode
 *   0x6000 DI (8-bit)              0x6200 DO (8-bit)           0x6401 AI (16-bit)    0x6411 AO (16-bit)
 */
#ifndef OD_H
#define OD_H

#define OD_CNT_NMT      1
#define OD_CNT_EM       1
#define OD_CNT_EM_PROD  1
#define OD_CNT_HB_PROD  1
#define OD_CNT_SYNC     1
#define OD_CNT_SDO_SRV  1
#define OD_CNT_RPDO     1
#define OD_CNT_TPDO     1

typedef struct {
    uint32_t x1000_deviceType;
    uint32_t x1005_COB_ID_SYNCMessage;
    uint32_t x1006_communicationCyclePeriod;
    uint32_t x1014_COB_ID_EMCY;
    uint16_t x1017_producerHeartbeatTime;
    struct {
        uint8_t  highestSub_indexSupported;
        uint32_t vendor_ID;
        uint32_t productCode;
        uint32_t revisionNumber;
        uint32_t serialNumber;
    } x1018_identity;
    struct {
        uint8_t  highestSub_indexSupported;
        uint32_t COB_IDUsedByRPDO;
        uint8_t  transmissionType;
        uint16_t eventTimer;
    } x1400_RPDOCommunicationParameter;
    struct {
        uint8_t  numberOfMappedApplicationObjectsInPDO;
        uint32_t applicationObject[8];
    } x1600_RPDOMappingParameter;
    struct {
        uint8_t  highestSub_indexSupported;
        uint32_t COB_IDUsedByTPDO;
        uint8_t  transmissionType;
        uint16_t inhibitTime;
        uint16_t eventTimer;
        uint8_t  SYNCStartValue;
    } x1800_TPDOCommunicationParameter;
    struct {
        uint8_t  numberOfMappedApplicationObjectsInPDO;
        uint32_t applicationObject[8];
    } x1A00_TPDOMappingParameter;
} OD_PERSIST_COMM_t;

typedef struct {
    uint8_t x1001_errorRegister;
    struct {
        uint8_t  highestSub_indexSupported;
        uint32_t COB_IDClientToServerRx;
        uint32_t COB_IDServerToClientTx;
    } x1200_SDOServerParameter;

    /* CiA 302-3 OTA 对象 */
    uint8_t  x1F50_programData_sub0;
    uint8_t  x1F51_programControl_sub0;
    uint8_t  x1F51_programControl[1];
    uint8_t  x1F56_programSoftwareId_sub0;
    uint32_t x1F56_programSoftwareId[1];
    uint8_t  x1F57_flashStatusId_sub0;
    uint32_t x1F57_flashStatusId[1];

    /* 厂商扩展对象 */
    uint32_t x2000_bootCount;
    struct {
        uint8_t  highestSub_indexSupported;
        uint8_t  flags;        /* APP_F_* */
        uint8_t  busAlive;     /* bit0=CAN0, bit1=CAN1 */
        uint32_t appSize;      /* 镜像长度（元数据） */
        uint8_t  fwMode;       /* 0=Debug App, 1=Release App, 2=Bootloader */
    } x2001_boardStatus;
    uint8_t  x2002_ledMode;    /* 0=手动/DO, 1=自动显示节点 ID */

    /* CiA 401 IO 对象 */
    uint8_t  x6000_readInput8Bit_sub0;
    uint8_t  x6000_readInput8Bit[1];
    uint8_t  x6200_writeOutput8Bit_sub0;
    uint8_t  x6200_writeOutput8Bit[1];
    uint8_t  x6401_readAnalogueInput16Bit_sub0;
    int16_t  x6401_readAnalogueInput16Bit[1];
    uint8_t  x6411_writeAnalogueOutput16Bit_sub0;
    int16_t  x6411_writeAnalogueOutput16Bit[1];
} OD_RAM_t;

#ifndef OD_ATTR_PERSIST_COMM
#define OD_ATTR_PERSIST_COMM
#endif
extern OD_ATTR_PERSIST_COMM OD_PERSIST_COMM_t OD_PERSIST_COMM;

#ifndef OD_ATTR_RAM
#define OD_ATTR_RAM
#endif
extern OD_ATTR_RAM OD_RAM_t OD_RAM;

#ifndef OD_ATTR_OD
#define OD_ATTR_OD
#endif
extern OD_ATTR_OD OD_t *OD;

/* 对象索引指针（必须与 OD.c 中 ODList 顺序严格一致） */
#define OD_ENTRY_H1000 &OD->list[0]
#define OD_ENTRY_H1001 &OD->list[1]
#define OD_ENTRY_H1005 &OD->list[2]
#define OD_ENTRY_H1006 &OD->list[3]
#define OD_ENTRY_H1008 &OD->list[4]
#define OD_ENTRY_H1009 &OD->list[5]
#define OD_ENTRY_H100A &OD->list[6]
#define OD_ENTRY_H1014 &OD->list[7]
#define OD_ENTRY_H1017 &OD->list[8]
#define OD_ENTRY_H1018 &OD->list[9]
#define OD_ENTRY_H1200 &OD->list[10]
#define OD_ENTRY_H1400 &OD->list[11]
#define OD_ENTRY_H1600 &OD->list[12]
#define OD_ENTRY_H1800 &OD->list[13]
#define OD_ENTRY_H1A00 &OD->list[14]
#define OD_ENTRY_H1F50 &OD->list[15]
#define OD_ENTRY_H1F51 &OD->list[16]
#define OD_ENTRY_H1F56 &OD->list[17]
#define OD_ENTRY_H1F57 &OD->list[18]
#define OD_ENTRY_H2000 &OD->list[19]
#define OD_ENTRY_H2001 &OD->list[20]
#define OD_ENTRY_H2002 &OD->list[21]
#define OD_ENTRY_H6000 &OD->list[22]
#define OD_ENTRY_H6200 &OD->list[23]
#define OD_ENTRY_H6401 &OD->list[24]
#define OD_ENTRY_H6411 &OD->list[25]

#endif /* OD_H */
