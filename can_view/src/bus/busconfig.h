#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

// RS485 / EtherCAT 总线配置（目前只在上位机编辑和保存；下发命令已在 U2C v2 协议中预留）

struct ModbusPoll
{
    bool enabled = true;
    QString name;
    int slave = 1;          // 1..247
    int function = 3;       // 01 02 03 04 05 06 15 16
    int address = 0;        // 0..65535
    int count = 1;          // 线圈 1..2000，寄存器 1..125
    QString type = QStringLiteral("UINT16");  // UINT16 INT16 UINT32 INT32 FLOAT32 BOOL
    QString order = QStringLiteral("ABCD");   // 32 位字节序 ABCD CDAB BADC DCBA
    int periodMs = 1000;
};

struct Rs485Config
{
    // 物理层
    int channel = 0;
    int baud = 9600;
    int dataBits = 8;
    QString parity = QStringLiteral("N");     // N O E
    int stopBits = 1;
    bool termination = false;                 // 120Ω 终端电阻
    int deLeadUs = 0;                         // 发送前 DE 提前使能
    int deLagUs = 0;                          // 发送后 DE 延迟释放

    QString mode = QStringLiteral("raw");     // raw modbus custom

    // 原始收发 / 监视
    QString display = QStringLiteral("hex");  // hex ascii
    QString split = QStringLiteral("timeout");// timeout length delimiter
    int splitTimeoutMs = 20;
    int splitLength = 8;
    QString delimiter = QStringLiteral("0D 0A");

    // Modbus RTU
    QString modbusRole = QStringLiteral("master"); // master slave
    int localAddress = 1;
    int responseTimeoutMs = 200;
    int retries = 2;
    int frameGapMs = 10;
    QVector<ModbusPoll> polls;

    // 私有协议：帧头 | [长度] | 数据 | [校验] | 帧尾
    QString header = QStringLiteral("AA 55");
    QString trailer;
    bool hasLength = true;
    int lengthSize = 1;                       // 1 或 2 字节
    bool lengthBigEndian = true;
    QString lengthCovers = QStringLiteral("data"); // data=仅数据 all=整帧
    int lengthAdjust = 0;
    QString checksum = QStringLiteral("crc16modbus"); // none sum8 xor8 crc16modbus crc16ccitt crc32
    QString checkRange = QStringLiteral("afterHeader"); // all afterHeader
    bool checkBigEndian = false;
    int maxFrame = 256;
};

struct EcSlave
{
    int position = 0;
    QString name;
    quint32 vendorId = 0;
    quint32 productCode = 0;
    int alias = 0;
    QString state = QStringLiteral("OP");     // INIT PREOP SAFEOP OP
};

struct EcPdoEntry
{
    bool output = true;                       // true: RxPDO（主站 -> 从站）
    quint16 index = 0x7000;
    quint8 subIndex = 1;
    int bits = 16;
    QString name;
};

struct EtherCatConfig
{
    // 主站
    QString adapter;
    int cycleUs = 1000;
    bool dcEnabled = true;
    int dcShiftUs = 0;
    QString targetState = QStringLiteral("OP");
    int stateTimeoutMs = 2000;
    int watchdogMs = 100;
    QVector<EcSlave> slaves;

    // 从站
    int stationAlias = 0;
    quint32 vendorId = 0;
    quint32 productCode = 0;
    quint32 revision = 1;
    quint32 serial = 0;
    QString deviceName = QStringLiteral("USB2CAN EtherCAT Slave");
    QString syncMode = QStringLiteral("FreeRun"); // FreeRun SM DC
    int sync0CycleUs = 1000;
    int mbxOutStart = 0x1000;
    int mbxOutSize = 128;
    int mbxInStart = 0x1080;
    int mbxInSize = 128;
    int outputsStart = 0x1100;
    int inputsStart = 0x1400;
    QVector<EcPdoEntry> pdo;

    int outputBytes() const;
    int inputBytes() const;
};

struct BusConfig
{
    Rs485Config rs485;
    EtherCatConfig ethercat;

    QJsonObject toJson() const;
    static BusConfig fromJson(const QJsonObject &o);
    static BusConfig defaults();

    void load();
    void save() const;
};

namespace BusUtil {

// "AA 55" / "aa55" -> 字节；格式错误返回 false
bool parseHex(const QString &text, QByteArray *out);
QString toHex(const QByteArray &data);

quint16 crc16Modbus(const QByteArray &data);
quint16 crc16Ccitt(const QByteArray &data);
quint32 crc32(const QByteArray &data);
int checksumSize(const QString &kind);
QByteArray checksum(const QString &kind, const QByteArray &data, bool bigEndian);

// Modbus RTU 请求帧（含 CRC）
QByteArray modbusRequest(const ModbusPoll &p);
QString modbusFunctionName(int fc);

// 私有协议：按配置组帧 / 解析
bool buildCustomFrame(const Rs485Config &c, const QByteArray &payload, QByteArray *frame, QString *error);
QString parseCustomFrame(const Rs485Config &c, const QByteArray &bytes);

QStringList validate(const Rs485Config &c);
QStringList validate(const EtherCatConfig &c);

} // namespace BusUtil
