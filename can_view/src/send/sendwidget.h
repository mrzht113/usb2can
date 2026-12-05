#pragma once

#include "canframe.h"
#include "channelselector.h"

#include <QTimer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

// 普通发送面板（对应 ZCANPRO 底部的“普通发送”）
class SendWidget : public QWidget
{
    Q_OBJECT
public:
    explicit SendWidget(QWidget *parent = nullptr);

    // 可选的发送通道及其状态；所选通道停止时自动停止连续发送
    void setTargets(const QVector<SendTarget> &targets);
    bool isSending() const { return m_timer.isActive(); }

signals:
    // frame.channel 为所选通道。返回值通过 accepted 回传：发送失败时停止连续发送
    void frameReady(const CanFrame &frame, bool *accepted);
    void message(const QString &text);

public slots:
    void startSending();
    void stopSending();

private:
    bool buildFrame(CanFrame &frame, QString *error) const;
    void onTick();
    void updateUi();
    void updateLengthLabel();
    void onTargetChanged();
    static void incrementData(QByteArray &data);

    ChannelSelector *m_channel;
    QComboBox *m_frameType;
    QComboBox *m_frameFormat;
    QComboBox *m_canType;
    QLineEdit *m_id;
    QLineEdit *m_data;
    QLabel *m_lenLabel;
    QSpinBox *m_count;
    QSpinBox *m_interval;
    QCheckBox *m_idInc;
    QCheckBox *m_dataInc;
    QPushButton *m_sendBtn;
    QPushButton *m_stopBtn;
    QLabel *m_progress;

    QTimer m_timer;
    CanFrame m_current;
    int m_remaining = 0;
    int m_total = 0;
    bool m_ready = false;
    bool m_fdEnabled = false;
};
