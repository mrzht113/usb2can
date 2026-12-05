#pragma once

#include "canframe.h"
#include "channelselector.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

// 定时发送：一张帧列表，每一行有自己的通道和周期，“开始”后按各自周期循环发送，直到“停止”。
// 列表内容自动保存，下次打开沿用。
class PeriodicSendWidget : public QWidget
{
    Q_OBJECT
public:
    explicit PeriodicSendWidget(QWidget *parent = nullptr);
    ~PeriodicSendWidget() override;

    void setTargets(const QVector<SendTarget> &targets);

signals:
    void frameReady(const CanFrame &frame, bool *accepted);
    void message(const QString &text);

public slots:
    void start();
    void stop();

private:
    struct Row
    {
        QCheckBox *enable;
        QComboBox *channel;
        QLineEdit *id;
        QCheckBox *ext;
        QComboBox *type;   // CAN / CANFD / CANFD加速
        QLineEdit *data;
        QSpinBox *period;
        CanFrame frame;    // 按当前输入解析好的帧
        bool valid = false;
        qint64 next = 0;   // 下次发送时刻（ms，相对 m_clock）
        quint64 sent = 0;
        quint64 failed = 0;
    };

    void addRow(bool enabled, int channel, const QString &id, bool ext, int type, const QString &data, int periodMs);
    void removeSelected();
    void duplicateSelected();
    void parseRow(Row &r);
    void fillChannels(QComboBox *combo, int keep);
    void onTick();
    void updateCounters();
    void updateUi();
    void save() const;
    void load();

    QTableWidget *m_table;
    QPushButton *m_addBtn;
    QPushButton *m_dupBtn;
    QPushButton *m_delBtn;
    QPushButton *m_startBtn;
    QPushButton *m_stopBtn;
    QLabel *m_status;

    QVector<Row *> m_rows;
    QVector<SendTarget> m_targets;
    QTimer m_timer;
    QElapsedTimer m_clock;
    bool m_loading = false;
};
