/*
 * Object dictionary of the usb2can CANopen node (CANopenNode V4 format).
 * Hand-written, derived from third_party/canopennode/example/OD.h (DS301 profile), reduced to what the node uses:
 *
 *   0x1000 device type            0x1001 error register        0x1014 COB-ID EMCY
 *   0x1017 producer heartbeat 1 s 0x1018 identity              0x1200 SDO server
 *   0x1400/0x1600 RPDO1: 0x200+ID -> 0x2002 LED (u8)
 *   0x1800/0x1A00 TPDO1: 0x180+ID every 100 ms <- 0x2000 counter (u32), 0x2001.1, 0x2001.2 analog (i16)
 *   0x2000 counter (u32, RO)   0x2001 analog values (4 x i16, RO)   0x2002 LED (u8, RW)
 */
#ifndef OD_H
#define OD_H

#define OD_CNT_NMT      1
#define OD_CNT_EM       1
#define OD_CNT_EM_PROD  1
#define OD_CNT_HB_PROD  1
#define OD_CNT_SDO_SRV  1
#define OD_CNT_RPDO     1
#define OD_CNT_TPDO     1

#define OD_CNT_ARR_2001 4

typedef struct {
    uint32_t x1000_deviceType;
    uint32_t x1014_COB_ID_EMCY;
    uint16_t x1017_producerHeartbeatTime;
    struct {
        uint8_t highestSub_indexSupported;
        uint32_t vendor_ID;
        uint32_t productCode;
        uint32_t revisionNumber;
        uint32_t serialNumber;
    } x1018_identity;
    struct {
        uint8_t highestSub_indexSupported;
        uint32_t COB_IDUsedByRPDO;
        uint8_t transmissionType;
        uint16_t eventTimer;
    } x1400_RPDOCommunicationParameter;
    struct {
        uint8_t numberOfMappedApplicationObjectsInPDO;
        uint32_t applicationObject[8];
    } x1600_RPDOMappingParameter;
    struct {
        uint8_t highestSub_indexSupported;
        uint32_t COB_IDUsedByTPDO;
        uint8_t transmissionType;
        uint16_t inhibitTime;
        uint16_t eventTimer;
        uint8_t SYNCStartValue;
    } x1800_TPDOCommunicationParameter;
    struct {
        uint8_t numberOfMappedApplicationObjectsInPDO;
        uint32_t applicationObject[8];
    } x1A00_TPDOMappingParameter;
} OD_PERSIST_COMM_t;

typedef struct {
    uint8_t x1001_errorRegister;
    struct {
        uint8_t highestSub_indexSupported;
        uint32_t COB_IDClientToServerRx;
        uint32_t COB_IDServerToClientTx;
    } x1200_SDOServerParameter;
    uint32_t x2000_counter;
    uint8_t x2001_analog_sub0;
    int16_t x2001_analog[OD_CNT_ARR_2001];
    uint8_t x2002_LED;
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

/* Object entries, in the order of ODList in OD.c */
#define OD_ENTRY_H1000 &OD->list[0]
#define OD_ENTRY_H1001 &OD->list[1]
#define OD_ENTRY_H1014 &OD->list[2]
#define OD_ENTRY_H1017 &OD->list[3]
#define OD_ENTRY_H1018 &OD->list[4]
#define OD_ENTRY_H1200 &OD->list[5]
#define OD_ENTRY_H1400 &OD->list[6]
#define OD_ENTRY_H1600 &OD->list[7]
#define OD_ENTRY_H1800 &OD->list[8]
#define OD_ENTRY_H1A00 &OD->list[9]
#define OD_ENTRY_H2000 &OD->list[10]
#define OD_ENTRY_H2001 &OD->list[11]
#define OD_ENTRY_H2002 &OD->list[12]

#endif /* OD_H */
