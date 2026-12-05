#include "winusblink.h"

#include <QUuid>
#include <QVector>

#include <cstring>

#include <windows.h>
#include <setupapi.h>
#include <winusb.h>

static QString lastErrorText()
{
    const DWORD err = GetLastError();
    wchar_t *msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, err, 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    QString text = msg ? QString::fromWCharArray(msg).trimmed() : QString();
    if (msg)
        LocalFree(msg);
    return QStringLiteral("%1 (错误码 %2)").arg(text).arg(err);
}

QList<WinUsbLink::DeviceEntry> WinUsbLink::enumerate(const QString &interfaceGuid)
{
    QList<DeviceEntry> list;
    const GUID guid = QUuid(interfaceGuid);
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE)
        return list;

    SP_DEVICE_INTERFACE_DATA ifData;
    ifData.cbSize = sizeof(ifData);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &ifData); ++i) {
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifData, nullptr, 0, &size, nullptr);
        if (size == 0)
            continue;
        QByteArray buf(int(size), '\0');
        auto *detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifData, detail, size, nullptr, nullptr))
            continue;

        DeviceEntry e;
        e.path = QString::fromWCharArray(detail->DevicePath);
        // 路径形如 \\?\usb#vid_1209&pid_0001#3973347d31355119#{guid}
        const QStringList parts = e.path.split(QLatin1Char('#'));
        if (parts.size() >= 3)
            e.serial = parts[2].toUpper();
        list.append(e);
    }
    SetupDiDestroyDeviceInfoList(set);
    return list;
}

WinUsbLink::WinUsbLink(QObject *parent)
    : QObject(parent)
{
}

WinUsbLink::~WinUsbLink()
{
    close();
}

bool WinUsbLink::open(const QString &path, quint8 epIn, quint8 epOut, QString *error)
{
    close();
    HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        *error = QStringLiteral("无法打开设备: %1").arg(lastErrorText());
        return false;
    }
    WINUSB_INTERFACE_HANDLE usb = nullptr;
    if (!WinUsb_Initialize(file, &usb)) {
        *error = QStringLiteral("WinUSB 初始化失败: %1").arg(lastErrorText());
        CloseHandle(file);
        return false;
    }
    m_file = file;
    m_winusb = usb;
    m_epIn = epIn;
    m_epOut = epOut;

    // IN：RAW_IO 允许多个请求直接排队到主机控制器，吞吐最高
    UCHAR on = TRUE;
    WinUsb_SetPipePolicy(usb, epIn, RAW_IO, sizeof(on), &on);
    // OUT：长度正好是包长整数倍时补 ZLP，设备据此判断一次传输结束
    WinUsb_SetPipePolicy(usb, epOut, SHORT_PACKET_TERMINATE, sizeof(on), &on);
    ULONG timeout = 1000;
    WinUsb_SetPipePolicy(usb, epOut, PIPE_TRANSFER_TIMEOUT, sizeof(timeout), &timeout);
    WinUsb_FlushPipe(usb, epIn);
    return true;
}

void WinUsbLink::close()
{
    stopReading();
    if (m_winusb) {
        WinUsb_Free(static_cast<WINUSB_INTERFACE_HANDLE>(m_winusb));
        m_winusb = nullptr;
    }
    if (m_file) {
        CloseHandle(static_cast<HANDLE>(m_file));
        m_file = nullptr;
    }
}

bool WinUsbLink::controlIn(quint8 request, quint16 value, QByteArray *data, int maxLen, QString *error)
{
    if (!m_winusb)
        return false;
    WINUSB_SETUP_PACKET setup;
    setup.RequestType = 0xC1;
    setup.Request = request;
    setup.Value = value;
    setup.Index = 0;
    setup.Length = USHORT(maxLen);
    data->resize(maxLen);
    ULONG got = 0;
    if (!WinUsb_ControlTransfer(static_cast<WINUSB_INTERFACE_HANDLE>(m_winusb), setup,
                                reinterpret_cast<PUCHAR>(data->data()), ULONG(maxLen), &got, nullptr)) {
        if (error)
            *error = lastErrorText();
        return false;
    }
    data->resize(int(got));
    return true;
}

bool WinUsbLink::controlOut(quint8 request, quint16 value, const QByteArray &data, QString *error)
{
    if (!m_winusb)
        return false;
    WINUSB_SETUP_PACKET setup;
    setup.RequestType = 0x41;
    setup.Request = request;
    setup.Value = value;
    setup.Index = 0;
    setup.Length = USHORT(data.size());
    ULONG sent = 0;
    QByteArray copy = data;
    if (!WinUsb_ControlTransfer(static_cast<WINUSB_INTERFACE_HANDLE>(m_winusb), setup,
                                reinterpret_cast<PUCHAR>(copy.data()), ULONG(copy.size()), &sent, nullptr)) {
        if (error)
            *error = lastErrorText();
        return false;
    }
    return true;
}

bool WinUsbLink::writeBulk(const QByteArray &data, QString *error)
{
    if (!m_winusb)
        return false;
    ULONG sent = 0;
    QByteArray copy = data;
    if (!WinUsb_WritePipe(static_cast<WINUSB_INTERFACE_HANDLE>(m_winusb), m_epOut,
                          reinterpret_cast<PUCHAR>(copy.data()), ULONG(copy.size()), &sent, nullptr)
        || int(sent) != data.size()) {
        if (error)
            *error = lastErrorText();
        return false;
    }
    return true;
}

void WinUsbLink::startReading(int transferSize, int outstanding)
{
    stopReading();
    m_stop = false;
    m_reader = QThread::create([this, transferSize, outstanding] { readLoop(transferSize, outstanding); });
    m_reader->start(QThread::TimeCriticalPriority);
}

void WinUsbLink::stopReading()
{
    if (!m_reader)
        return;
    m_stop = true;
    if (m_winusb)
        WinUsb_AbortPipe(static_cast<WINUSB_INTERFACE_HANDLE>(m_winusb), m_epIn);
    m_reader->wait();
    delete m_reader;
    m_reader = nullptr;
}

void WinUsbLink::readLoop(int transferSize, int outstanding)
{
    auto *usb = static_cast<WINUSB_INTERFACE_HANDLE>(m_winusb);
    struct Slot
    {
        OVERLAPPED ov;
        QByteArray buf;
    };
    QVector<Slot> pending(outstanding);
    QVector<HANDLE> events;

    auto submit = [&](Slot &s) {
        ResetEvent(s.ov.hEvent);
        if (!WinUsb_ReadPipe(usb, m_epIn, reinterpret_cast<PUCHAR>(s.buf.data()), ULONG(s.buf.size()), nullptr, &s.ov)
            && GetLastError() != ERROR_IO_PENDING)
            return false;
        return true;
    };

    for (Slot &s : pending) {
        std::memset(&s.ov, 0, sizeof(s.ov));
        s.ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        s.buf.resize(transferSize);
        events.append(s.ov.hEvent);
        if (!submit(s)) {
            emit readError(QStringLiteral("批量读请求失败: %1").arg(lastErrorText()));
            m_stop = true;
        }
    }

    // 请求按提交顺序完成，按顺序取结果就能保持数据顺序
    int next = 0;
    while (!m_stop) {
        Slot &s = pending[next];
        const DWORD w = WaitForSingleObject(s.ov.hEvent, 200);
        if (w == WAIT_TIMEOUT)
            continue;
        ULONG got = 0;
        if (!WinUsb_GetOverlappedResult(usb, &s.ov, &got, FALSE)) {
            if (!m_stop)
                emit readError(QStringLiteral("批量读失败: %1").arg(lastErrorText()));
            break;
        }
        if (got > 0)
            emit transferReceived(QByteArray(s.buf.constData(), int(got)));
        if (!submit(s)) {
            if (!m_stop)
                emit readError(QStringLiteral("批量读请求失败: %1").arg(lastErrorText()));
            break;
        }
        next = (next + 1) % outstanding;
    }

    WinUsb_AbortPipe(usb, m_epIn);
    for (Slot &s : pending) {
        ULONG got = 0;
        WinUsb_GetOverlappedResult(usb, &s.ov, &got, TRUE);
        CloseHandle(s.ov.hEvent);
    }
}
