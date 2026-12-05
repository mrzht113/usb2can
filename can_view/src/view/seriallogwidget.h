#pragma once

#include <QDateTime>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QLabel;
class QPlainTextEdit;

// 驱动报文视图：显示与设备之间收发的原始数据（SLCAN 的 ASCII 命令行、U2C 的二进制包、U2C v2 的 USB 批量传输）
// showChannel 为真时每行前标出通道号（汇总所有通道的页面）
class SerialLogWidget : public QWidget
{
    Q_OBJECT
public:
    explicit SerialLogWidget(bool showChannel = false, QWidget *parent = nullptr);

public slots:
    void append(bool tx, const QByteArray &data) { appendFrom(-1, tx, data); }
    void appendFrom(int channel, bool tx, const QByteArray &data);
    void flush(); // 由主窗口的刷新定时器调用，批量写入界面
    void clear();

private:
    struct Entry
    {
        QDateTime time;
        int channel;
        bool tx;
        QByteArray data;
    };

    bool m_showChannel;

    QString format(const QByteArray &data) const;
    void save();
    void updateCounters();

    QPlainTextEdit *m_text;
    QCheckBox *m_pause;
    QCheckBox *m_hex;
    QCheckBox *m_scroll;
    QCheckBox *m_showTx;
    QCheckBox *m_showRx;
    QLabel *m_counters;

    QVector<Entry> m_pending;
    quint64 m_txBytes = 0;
    quint64 m_rxBytes = 0;
    quint64 m_txLines = 0;
    quint64 m_rxLines = 0;
};
