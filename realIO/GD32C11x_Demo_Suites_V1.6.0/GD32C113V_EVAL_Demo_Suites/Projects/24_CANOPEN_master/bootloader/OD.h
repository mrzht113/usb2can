/*
 * GD32C113 CANopen Bootloader 精简对象字典（仅 NMT/心跳 + SDO + CiA 302-3 OTA）
 */
#ifndef OD_H
#define OD_H

#define OD_CNT_NMT      1
#define OD_CNT_EM       1
#define OD_CNT_HB_PROD  1
#define OD_CNT_SDO_SRV  1

typedef struct {
    uint32_t x1000_deviceType;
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

    /* CiA 302-3 OTA 对象 */
    uint8_t  x1F50_programData_sub0;
    uint8_t  x1F51_programControl_sub0;
    uint8_t  x1F51_programControl[1];
    uint8_t  x1F56_programSoftwareId_sub0;
    uint32_t x1F56_programSoftwareId[1];
    uint8_t  x1F57_flashStatusId_sub0;
    uint32_t x1F57_flashStatusId[1];

    struct {
        uint8_t  highestSub_indexSupported;
        uint8_t  flags;
        uint8_t  busAlive;
        uint32_t appSize;
        uint8_t  fwMode;       /* 2 = Bootloader */
    } x2001_boardStatus;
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

/* 与 OD.c 中 ODList 顺序严格一致 */
#define OD_ENTRY_H1000 &OD->list[0]
#define OD_ENTRY_H1001 &OD->list[1]
#define OD_ENTRY_H1008 &OD->list[2]
#define OD_ENTRY_H1009 &OD->list[3]
#define OD_ENTRY_H100A &OD->list[4]
#define OD_ENTRY_H1017 &OD->list[5]
#define OD_ENTRY_H1018 &OD->list[6]
#define OD_ENTRY_H1200 &OD->list[7]
#define OD_ENTRY_H1F50 &OD->list[8]
#define OD_ENTRY_H1F51 &OD->list[9]
#define OD_ENTRY_H1F56 &OD->list[10]
#define OD_ENTRY_H1F57 &OD->list[11]
#define OD_ENTRY_H2001 &OD->list[12]

#endif /* OD_H */
