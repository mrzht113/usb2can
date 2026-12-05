#include "frametablemodel.h"

#include "pluginmanager.h"

#include <QBrush>
#include <QColor>
#include <QFont>

#include <climits>

FrameTableModel::FrameTableModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int FrameTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int FrameTableModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    return m_merge ? ColumnCount : ColDecode + 1;
}

QVariant FrameTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QVariant();

    switch (section) {
    case ColIndex: return QStringLiteral("序号");
    case ColSysTime: return QStringLiteral("系统时间");
    case ColTimestamp: return QStringLiteral("时间标识");
    case ColChannel: return QStringLiteral("源通道");
    case ColDir: return QStringLiteral("方向");
    case ColId: return QStringLiteral("帧ID");
    case ColType: return QStringLiteral("帧类型");
    case ColFormat: return QStringLiteral("帧格式");
    case ColCanType: return QStringLiteral("CAN类型");
    case ColLen: return QStringLiteral("长度");
    case ColData: return QStringLiteral("数据");
    case ColDecode: return QStringLiteral("协议解析");
    case ColCount: return QStringLiteral("次数");
    case ColPeriod: return QStringLiteral("周期(ms)");
    default: return QVariant();
    }
}

QString FrameTableModel::text(const Row &row, int column) const
{
    const CanFrame &f = row.frame;
    if (f.busError) {
        switch (column) {
        case ColId: case ColType: case ColCanType: case ColLen: case ColDecode:
            return QString();
        case ColFormat: return QStringLiteral("错误帧");
        case ColData: return CanUtil::busErrorText(f);
        case ColCount: return QString::number(row.count);
        case ColPeriod: return QString();
        default: break;   // 序号、时间、通道、方向照常
        }
    }
    switch (column) {
    case ColIndex: return QString::number(row.seq);
    case ColSysTime: return f.sysTime.toString(QStringLiteral("hh:mm:ss.zzz"));
    case ColTimestamp: return QString::number(f.timestampUs / 1e6, 'f', 6);
    case ColChannel: return QString::number(f.channel);
    case ColDir: return f.tx ? QStringLiteral("发送") : QStringLiteral("接收");
    case ColId: return CanUtil::idToHex(f.id, f.extended);
    case ColType: return f.extended ? QStringLiteral("扩展帧") : QStringLiteral("标准帧");
    case ColFormat:
        if (f.error)
            return f.tx ? QStringLiteral("发送失败") : QStringLiteral("错误帧");
        return f.remote ? QStringLiteral("远程帧") : QStringLiteral("数据帧");
    case ColCanType:
        if (!f.fd)
            return QStringLiteral("CAN");
        return f.brs ? QStringLiteral("CANFD加速") : QStringLiteral("CANFD");
    case ColLen: return QString::number(f.data.size());
    case ColData: return f.remote ? QString() : CanUtil::dataToHex(f.data);
    case ColDecode: {
        QString text;
        if (const HighlightRule *rule = m_protocol.match(f))
            if (!rule->name.isEmpty())
                text = QStringLiteral("[%1] ").arg(rule->name);
        if (m_decoder) {
            const DecodeResult r = m_decoder->decode(f);
            text += r.valid ? r.summary : QStringLiteral("—");
        }
        return text;
    }
    case ColCount: return QString::number(row.count);
    case ColPeriod: return row.count > 1 ? QString::number(row.periodMs, 'f', 1) : QString();
    default: return QString();
    }
}

QVariant FrameTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return QVariant();

    const Row &row = m_rows.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
        return text(row, index.column());
    case Qt::TextAlignmentRole:
        if (index.column() == ColData || index.column() == ColDecode || (index.column() == ColId && m_decoder))
            return int(Qt::AlignLeft | Qt::AlignVCenter);
        return int(Qt::AlignCenter);
    case Qt::ForegroundRole:
        if (row.frame.error)
            return QBrush(QColor(0xD0, 0x30, 0x30));
        if (row.frame.tx)
            return QBrush(QColor(0x1E, 0x6F, 0xD9));
        return QVariant();
    case Qt::BackgroundRole:
        if (row.frame.busError)
            return QBrush(QColor(0xFD, 0xEC, 0xEC));
        if (const HighlightRule *rule = m_protocol.match(row.frame))
            return QBrush(rule->color);
        return QVariant();
    case Qt::ToolTipRole: {
        if (row.frame.busError)
            return QVariant();
        if (!m_decoder || (index.column() != ColId && index.column() != ColData && index.column() != ColDecode))
            return QVariant();
        const DecodeResult r = m_decoder->decode(row.frame);
        if (!r.valid)
            return QStringLiteral("不符合 %1 格式").arg(m_protocolName.isEmpty()
                                                             ? QStringLiteral("所选协议")
                                                             : m_protocolName);
        return (QStringList() << r.summary << QString() << r.details).join(QLatin1Char('\n'));
    }
    case Qt::FontRole:
        if (index.column() == ColData || index.column() == ColId) {
            static const QFont mono = [] {
                QFont font(QStringLiteral("Consolas"));
                font.setStyleHint(QFont::Monospace);
                return font;
            }();
            return mono;
        }
        return QVariant();
    default:
        return QVariant();
    }
}

quint64 FrameTableModel::mergeKey(const CanFrame &f)
{
    if (f.busError)   // 错误帧按通道和错误类型合并，不和 ID 为 0 的帧混在一起
        return (quint64(1) << 42) | (quint64(f.errorCode) << 34) | quint64(f.channel & 0xFF);
    return quint64(f.id)
         | (quint64(f.extended) << 32)
         | (quint64(f.tx) << 33)
         | (quint64(f.channel & 0xFF) << 34);
}

void FrameTableModel::appendFrames(const QVector<CanFrame> &frames)
{
    if (frames.isEmpty())
        return;
    if (m_merge)
        appendMerged(frames);
    else
        appendRealtime(frames);
}

void FrameTableModel::appendRealtime(const QVector<CanFrame> &frames)
{
    const int first = m_rows.size();
    beginInsertRows(QModelIndex(), first, first + frames.size() - 1);
    m_rows.reserve(first + frames.size());
    for (const CanFrame &f : frames) {
        Row row;
        row.seq = m_seq++;
        row.frame = f;
        m_rows.append(row);
    }
    endInsertRows();

    // 超出上限时一次删掉 10%，避免每批都搬移整个数组
    if (m_rows.size() > m_maxRows) {
        const int remove = qMin(m_rows.size(), m_rows.size() - m_maxRows + m_maxRows / 10);
        beginRemoveRows(QModelIndex(), 0, remove - 1);
        m_rows.remove(0, remove);
        endRemoveRows();
    }
}

void FrameTableModel::appendMerged(const QVector<CanFrame> &frames)
{
    int minChanged = INT_MAX;
    int maxChanged = -1;

    for (const CanFrame &f : frames) {
        const quint64 key = mergeKey(f);
        auto it = m_mergeIndex.constFind(key);
        if (it != m_mergeIndex.constEnd()) {
            const int r = it.value();
            Row &row = m_rows[r];
            row.periodMs = (qint64(f.timestampUs) - qint64(row.frame.timestampUs)) / 1000.0;
            row.frame = f;
            row.count += f.busError ? qMax<quint32>(f.errorCount, 1) : 1;
            minChanged = qMin(minChanged, r);
            maxChanged = qMax(maxChanged, r);
        } else {
            const int r = m_rows.size();
            beginInsertRows(QModelIndex(), r, r);
            Row row;
            row.seq = m_seq++;
            row.frame = f;
            if (f.busError)
                row.count = qMax<quint32>(f.errorCount, 1);
            m_rows.append(row);
            m_mergeIndex.insert(key, r);
            endInsertRows();
        }
    }

    if (maxChanged >= 0)
        emit dataChanged(index(minChanged, 0), index(maxChanged, columnCount() - 1));
}

void FrameTableModel::setProtocolConfig(const ProtocolConfig &cfg)
{
    m_protocol = cfg;
    // 协议解析全部来自插件：没装插件时这里得到空名字和空解析器，界面只显示原始报文
    const PluginManager &plugins = PluginManager::instance();
    const PluginManager::Entry *plugin = plugins.find(cfg.protocol);
    m_protocolName = plugin ? plugin->name : QString();
    m_idColumnWidth = plugin ? plugin->idColumnWidth : 100;
    m_decoder = plugins.createDecoder(cfg.protocol);
    if (!m_rows.isEmpty())
        emit dataChanged(index(0, 0), index(m_rows.size() - 1, columnCount() - 1));
}

DecodeResult FrameTableModel::decodeAt(int row) const
{
    if (!m_decoder || row < 0 || row >= m_rows.size() || m_rows.at(row).frame.busError)
        return DecodeResult();
    return m_decoder->decode(m_rows.at(row).frame);
}

void FrameTableModel::clear()
{
    beginResetModel();
    m_rows.clear();
    m_rows.squeeze();
    m_mergeIndex.clear();
    m_seq = 0;
    endResetModel();
}

void FrameTableModel::setMergeMode(bool merge)
{
    if (merge == m_merge)
        return;
    beginResetModel();
    m_merge = merge;
    m_rows.clear();
    m_mergeIndex.clear();
    m_seq = 0;
    endResetModel();
}
