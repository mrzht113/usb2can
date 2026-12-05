#pragma once

#include <QByteArray>
#include <QString>

class WinUsbLink;

// U2C v2 命令：OUT 请求被设备接受后在设备任务中执行，轮询 GET_RESULT 直到完成
bool u2c2Command(WinUsbLink &link, quint8 request, const QByteArray &payload, QString *error, int timeoutMs = 1000);

QString u2c2StatusText(int status);
