#include "framefilterproxy.h"

#include "frametablemodel.h"

#include <QRegularExpression>
#include <QStringList>

#include <utility>

FrameFilterProxy::FrameFilterProxy(QObject *parent)
    : QSortFilterProxyModel(parent)
{
}

static bool parseHexId(QString s, quint32 &out)
{
    s = s.trimmed();
    if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        s = s.mid(2);
    bool ok = false;
    out = s.toUInt(&ok, 16);
    return ok && out <= 0x1FFFFFFF;
}

bool FrameFilterProxy::setIdFilter(const QString &text)
{
    QVector<Range> ranges;
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const int dash = part.indexOf(QLatin1Char('-'));
        Range r;
        if (dash >= 0) {
            if (!parseHexId(part.left(dash), r.lo) || !parseHexId(part.mid(dash + 1), r.hi))
                return false;
            if (r.lo > r.hi)
                std::swap(r.lo, r.hi);
        } else {
            if (!parseHexId(part, r.lo))
                return false;
            r.hi = r.lo;
        }
        ranges.append(r);
    }

    m_ranges = ranges;
    invalidateFilter();
    return true;
}

void FrameFilterProxy::setDirection(Direction dir)
{
    m_dir = dir;
    invalidateFilter();
}

bool FrameFilterProxy::filterAcceptsRow(int sourceRow, const QModelIndex &) const
{
    if (!isActive())
        return true;

    const auto *model = static_cast<const FrameTableModel *>(sourceModel());
    const CanFrame &f = model->frameAt(sourceRow);

    if (m_dir == RxOnly && f.tx)
        return false;
    if (m_dir == TxOnly && !f.tx)
        return false;

    if (m_ranges.isEmpty() || f.busError)   // 错误帧没有 ID，不受 ID 过滤影响
        return true;
    for (const Range &r : m_ranges)
        if (f.id >= r.lo && f.id <= r.hi)
            return true;
    return false;
}
