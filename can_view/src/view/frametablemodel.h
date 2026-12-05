#pragma once

#include "canframe.h"
#include "canplugin.h"
#include "protocolconfig.h"

#include <QAbstractTableModel>
#include <QHash>
#include <QVector>

class FrameTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column {
        ColIndex,
        ColSysTime,
        ColTimestamp,
        ColChannel,
        ColDir,
        ColId,
        ColType,
        ColFormat,
        ColCanType,
        ColLen,
        ColData,
        ColDecode,  // 协议解析
        ColCount,   // 仅合并模式
        ColPeriod,  // 仅合并模式
        ColumnCount
    };

    explicit FrameTableModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    void appendFrames(const QVector<CanFrame> &frames);
    void clear();

    bool mergeMode() const { return m_merge; }
    void setMergeMode(bool merge);

    int maxRows() const { return m_maxRows; }
    void setMaxRows(int rows) { m_maxRows = qMax(1000, rows); }

    const CanFrame &frameAt(int row) const { return m_rows.at(row).frame; }

    void setProtocolConfig(const ProtocolConfig &cfg);
    const ProtocolConfig &protocolConfig() const { return m_protocol; }
    bool hasDecoder() const { return m_decoder != nullptr; }
    // 当前协议插件的显示名；没选协议时为空
    QString protocolName() const { return m_protocolName; }
    // “帧ID”列的建议宽度，由协议插件决定；没选协议时 100
    int idColumnWidth() const { return m_idColumnWidth; }
    DecodeResult decodeAt(int row) const;

private:
    struct Row
    {
        quint64 seq = 0;
        CanFrame frame;
        quint64 count = 1;
        double periodMs = 0;
    };

    static quint64 mergeKey(const CanFrame &f);
    QString text(const Row &row, int column) const;
    void appendRealtime(const QVector<CanFrame> &frames);
    void appendMerged(const QVector<CanFrame> &frames);

    QVector<Row> m_rows;
    QHash<quint64, int> m_mergeIndex;
    quint64 m_seq = 0;
    int m_maxRows = 200000;
    bool m_merge = false;

    ProtocolConfig m_protocol;
    QString m_protocolName;
    int m_idColumnWidth = 100;
    std::unique_ptr<ProtocolDecoder> m_decoder;
};
