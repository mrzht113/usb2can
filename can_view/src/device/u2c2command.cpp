#include "u2c2command.h"

#include "u2c2_proto.h"
#include "winusblink.h"

#include <QElapsedTimer>
#include <QThread>

#include <cstring>

QString u2c2StatusText(int st)
{
    switch (st) {
    case U2C_ST_OK: return QStringLiteral("成功");
    case U2C_ST_UNSUPPORTED: return QStringLiteral("设备不支持该命令");
    case U2C_ST_INVALID_PARAM: return QStringLiteral("参数无效");
    case U2C_ST_BAD_STATE: return QStringLiteral("当前状态不允许");
    case U2C_ST_BAD_CHANNEL: return QStringLiteral("通道号无效");
    case U2C_ST_HW_ERROR: return QStringLiteral("硬件错误");
    case U2C_ST_BAD_LENGTH: return QStringLiteral("数据长度错误");
    default: return QStringLiteral("未知错误 %1").arg(st);
    }
}

static bool readResult(WinUsbLink &link, u2c2_result_t *res, QString *error)
{
    QByteArray r;
    if (!link.controlIn(U2C2_REQ_GET_RESULT, 0, &r, int(sizeof(u2c2_result_t)), error))
        return false;
    std::memset(res, 0, sizeof(*res));
    std::memcpy(res, r.constData(), size_t(qMin(int(r.size()), int(sizeof(*res)))));
    return true;
}

bool u2c2Command(WinUsbLink &link, quint8 request, const QByteArray &payload, QString *error, int timeoutMs)
{
    u2c2_result_t res;
    if (!readResult(link, &res, error))
        return false;
    const quint8 expected = quint8(res.sequence + 1);

    if (!link.controlOut(request, 0, payload, error)) {
        *error = QStringLiteral("命令被设备拒绝：%1").arg(*error);
        return false;
    }

    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (!readResult(link, &res, error))
            return false;
        if (res.sequence == expected && !res.busy) {
            if (res.status != U2C_ST_OK) {
                *error = u2c2StatusText(res.status);
                return false;
            }
            return true;
        }
        QThread::usleep(200);
    }
    *error = QStringLiteral("设备执行命令超时");
    return false;
}
