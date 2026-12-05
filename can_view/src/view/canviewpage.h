#pragma once

#include "canframe.h"
#include "framefilterproxy.h"
#include "protocolconfig.h"

#include <QVector>
#include <QWidget>

class FrameTableModel;
class QTableView;

// 一页 CAN 视图：自己的数据模型、过滤和表格。channel = -1 显示全部通道，否则只显示该通道的帧
class CanViewPage : public QWidget
{
    Q_OBJECT
public:
    explicit CanViewPage(int channel, QWidget *parent = nullptr);

    int channel() const { return m_channel; }

    // 追加帧（不属于本页通道的自动忽略）；follow 为真时滚到最后
    void appendFrames(const QVector<CanFrame> &frames, bool follow);
    void clear();
    void setMergeMode(bool merge);
    void setProtocolConfig(const ProtocolConfig &cfg);
    bool setIdFilter(const QString &text);
    void setDirection(FrameFilterProxy::Direction dir);

    // 状态栏：“显示: 行数”或“显示: 过滤后 / 总数”
    QString rowsText() const;
    // 导出当前显示的内容为 CSV（带 BOM），返回行数，失败返回 -1
    int saveCsv(const QString &path, QString *error) const;

    FrameTableModel *model() const { return m_model; }

private:
    void applyColumnWidths();

    int m_channel;
    FrameTableModel *m_model;
    FrameFilterProxy *m_proxy;
    QTableView *m_view;
};
