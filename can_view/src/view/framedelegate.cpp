#include "framedelegate.h"

#include "frametablemodel.h"

#include <QApplication>
#include <QPainter>
#include <QSortFilterProxyModel>

FrameDelegate::FrameDelegate(FrameTableModel *model, QSortFilterProxyModel *proxy, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_model(model)
    , m_proxy(proxy)
{
}

static QColor tint(const QColor &c, int alpha)
{
    QColor t = c;
    t.setAlpha(alpha);
    return t;
}

void FrameDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const int col = index.column();
    if (!m_model->hasDecoder() || (col != FrameTableModel::ColId && col != FrameTableModel::ColData)) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    const int row = m_proxy->mapToSource(index).row();
    const DecodeResult r = m_model->decodeAt(row);
    if (!r.valid || (col == FrameTableModel::ColData && m_model->frameAt(row).remote)) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    // 先画背景（选中、规则底色），文字自己画
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    const QString text = opt.text;
    opt.text.clear();
    QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

    painter->save();
    painter->setClipRect(opt.rect);
    painter->setFont(opt.font);
    const QFontMetrics fm(opt.font);
    const QRect rect = opt.rect.adjusted(4, 0, -4, 0);
    const QColor textColor = opt.palette.color(QPalette::Text);
    const QVariant fg = index.data(Qt::ForegroundRole);
    const QColor baseColor = fg.canConvert<QBrush>() ? fg.value<QBrush>().color() : textColor;

    if (col == FrameTableModel::ColId) {
        int x = rect.left();
        painter->setPen(baseColor);
        painter->drawText(QRect(x, rect.top(), rect.width(), rect.height()), Qt::AlignVCenter | Qt::AlignLeft, text);
        x += fm.horizontalAdvance(text) + 6;

        QFont chipFont = QApplication::font();
        chipFont.setPointSizeF(chipFont.pointSizeF() * 0.9);
        painter->setFont(chipFont);
        const QFontMetrics cfm(chipFont);
        const int h = cfm.height() + 2;
        const int y = rect.top() + (rect.height() - h) / 2;
        painter->setRenderHint(QPainter::Antialiasing);
        for (const IdChip &chip : r.idChips) {
            const int w = cfm.horizontalAdvance(chip.text) + 10;
            if (x >= rect.right())
                break;
            const QRectF box(x, y, w, h);
            painter->setPen(QPen(tint(chip.color, 150), 1));
            painter->setBrush(tint(chip.color, 30));
            painter->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            painter->setPen(chip.color.darker(115));
            painter->drawText(box, Qt::AlignCenter, chip.text);
            x += w + 4;
        }
    } else {
        // 数据：每字节 2 个十六进制字符 + 空格，与模型文字列宽一致
        const QByteArray data = m_model->frameAt(row).data;
        const int byteW = fm.horizontalAdvance(QStringLiteral("00"));
        const int gapW = fm.horizontalAdvance(QLatin1Char(' '));
        const int h = fm.height();
        const int y = rect.top() + (rect.height() - h) / 2;
        int x = rect.left();
        for (int i = 0; i < data.size() && x < rect.right(); ++i) {
            const ByteSpan *span = r.spanAt(i);
            const bool spanContinues = span && i + 1 < span->start + span->len;
            if (span) {
                // 同一段内相邻字节的底色连起来
                painter->fillRect(QRect(x - 1, y, byteW + 2 + (spanContinues ? gapW : 0), h), tint(span->color, 40));
                painter->setPen(span->color.darker(125));
            } else {
                painter->setPen(baseColor);
            }
            const QString b = QString::number(quint8(data[i]), 16).rightJustified(2, QLatin1Char('0')).toUpper();
            painter->drawText(QRect(x, y, byteW, h), Qt::AlignCenter, b);
            x += byteW + gapW;
        }
    }
    painter->restore();
}
