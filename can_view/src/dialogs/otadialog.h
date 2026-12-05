#pragma once

#include "otaclient.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

// 固件升级（U2C v2 OTA）
class OtaDialog : public QDialog
{
    Q_OBJECT
public:
    explicit OtaDialog(QWidget *parent = nullptr);

private:
    void refreshDevice();
    void browse();
    void loadImage(const QString &path);
    void startUpdate();
    void confirmRunning();
    void log(const QString &text);
    void setBusy(bool busy);

    QLabel *m_device;
    QLineEdit *m_file;
    QLabel *m_image;
    QProgressBar *m_progress;
    QPlainTextEdit *m_log;
    QPushButton *m_refreshBtn;
    QPushButton *m_browseBtn;
    QPushButton *m_startBtn;
    QPushButton *m_confirmBtn;
    QPushButton *m_closeBtn;

    OtaClient::Image m_img;
    bool m_imageOk = false;
    bool m_deviceOk = false;
    bool m_busy = false;
};
