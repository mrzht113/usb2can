/*
 * GD32C113 CANopen 主站对象字典（CANopenNode v4，NMT Master + SDO Client + SDO Server + SYNC Producer + OTA）
 */
#ifndef OD_H
#define OD_H

#define OD_CNT_NMT      1
#define OD_CNT_EM       1
#define OD_CNT_EM_PROD  1
#define OD_CNT_HB_PROD  1
#define OD_CNT_SYNC     1
#define OD_CNT_SDO_SRV  1
#define OD_CNT_SDO_CLI  1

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
} OD_PERSIST_COMM_t;

typedef struct {
    uint8_t x1001_errorRegister;
    struct {
        uint8_t  highestSub_indexSupported;
        uint32_t COB_IDClientToServerRx;
        uint32_t COB_IDServerToClientTx;
    } x1200_SDOServerParameter;
    struct {
        uint8_t  highestSub_indexSupported;
        uint32_t COB_IDClientToServerTx;
        uint32_t COB_IDServerToClientRx;
        uint8_t  nodeIDOfTheSDOServer;
    } x1280_SDOClientParameter;

    /* CiA 302-3 自身 OTA 对象 */
    uint8_t  x1F50_programData_sub0;
    uint8_t  x1F51_programControl_sub0;
    uint8_t  x1F51_programControl[1];
    uint8_t  x1F56_programSoftwareId_sub0;
    uint32_t x1F56_programSoftwareId[1];
    uint8_t  x1F57_flashStatusId_sub0;
    uint32_t x1F57_flashStatusId[1];

    /* 主站状态对象 */
    uint32_t x2000_bootCount;
    struct {
        uint8_t  highestSub_indexSupported;
        uint8_t  flags;        /* APP_F_* */
        uint8_t  busAlive;     /* bit0=CAN0, bit1=CAN1 */
        uint32_t appSize;
        uint8_t  fwMode;       /* 0=Debug Master, 1=Release Master */
        uint8_t  onlineSlaves; /* 在线从站数 */
    } x2001_masterStatus;

    /* 上位机/维护工具远程接管：0=正常运行，1=让出总线（停 demo RPDO / SYNC / SDO 轮询）。
       NMT/心跳/SDO 服务器保持可用，写回 0 即恢复。 */
    uint8_t  x2002_masterControl;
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

/* 必须与 OD.c 中 ODList 顺序严格一致 */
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
#define OD_ENTRY_H1280 &OD->list[11]
#define OD_ENTRY_H1F50 &OD->list[12]
#define OD_ENTRY_H1F51 &OD->list[13]
#define OD_ENTRY_H1F56 &OD->list[14]
#define OD_ENTRY_H1F57 &OD->list[15]
#define OD_ENTRY_H2000 &OD->list[16]
#define OD_ENTRY_H2001 &OD->list[17]
#define OD_ENTRY_H2002 &OD->list[18]

#endif /* OD_H */
