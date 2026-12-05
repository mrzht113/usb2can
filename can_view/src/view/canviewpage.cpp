#include "canviewpage.h"

#include "framedelegate.h"
#include "frametablemodel.h"

#include <QApplication>
#include <QFile>
#include <QHeaderView>
#include <QScrollBar>
#include <QTableView>
#include <QTextStream>
#include <QVBoxLayout>

CanViewPage::CanViewPage(int channel, QWidget *parent)
    : QWidget(parent)
    , m_channel(channel)
{
    m_model = new FrameTableModel(this);
    m_proxy = new FrameFilterProxy(this);
    m_proxy->setSourceModel(m_model);

    m_view = new QTableView;
    m_view->setModel(m_proxy);
    m_view->setAlternatingRowColors(true);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setWordWrap(false);
    m_view->setShowGrid(true);
    m_view->verticalHeader()->setVisible(false);
    m_view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_view->verticalHeader()->setDefaultSectionSize(22);
    m_view->horizontalHeader()->setHighlightSections(false);
    m_view->horizontalHeader()->setStretchLastSection(false);
    m_view->setItemDelegate(new FrameDelegate(m_model, m_proxy, this));
    connect(m_model, &QAbstractItemModel::modelReset, this, &CanViewPage::applyColumnWidths);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_view);
    applyColumnWidths();
}

void CanViewPage::appendFrames(const QVector<CanFrame> &frames, bool follow)
{
    if (m_channel < 0) {
        m_model->appendFrames(frames);
    } else {
        QVector<CanFrame> mine;
        for (const CanFrame &f : frames)
            if (f.channel == m_channel)
                mine.append(f);
        if (mine.isEmpty())
            return;
        m_model->appendFrames(mine);
    }
    if (follow && !m_model->mergeMode())
        m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->maximum());
}

void CanViewPage::clear()
{
    m_model->clear();
}

void CanViewPage::setMergeMode(bool merge)
{
    m_model->setMergeMode(merge);
}

void CanViewPage::setProtocolConfig(const ProtocolConfig &cfg)
{
    m_model->setProtocolConfig(cfg);
    applyColumnWidths();
    m_view->viewport()->update();
}

bool CanViewPage::setIdFilter(const QString &text)
{
    return m_proxy->setIdFilter(text);
}

void CanViewPage::setDirection(FrameFilterProxy::Direction dir)
{
    m_proxy->setDirection(dir);
}

QString CanViewPage::rowsText() const
{
    if (m_proxy->isActive())
        return QStringLiteral("显示: %1 / %2").arg(m_proxy->rowCount()).arg(m_model->rowCount());
    return QStringLiteral("显示: %1").arg(m_model->rowCount());
}

void CanViewPage::applyColumnWidths()
{
    // 选了协议时帧ID后面有标签，列宽由协议插件决定；没选协议只放 0x1FFFFFFF
    const int idWidth = m_model->idColumnWidth();
    const int widths[] = {80, 100, 110, 60, 60, idWidth, 60, 60, 80, 45, 400, 340, 70, 80};
    for (int c = 0; c < m_proxy->columnCount(); ++c)
        m_view->setColumnWidth(c, widths[c]);
}

int CanViewPage::saveCsv(const QString &path, QString *error) const
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = file.errorString();
        return -1;
    }
    file.write("\xEF\xBB\xBF"); // UTF-8 BOM，方便 Excel 打开
    QTextStream out(&file);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    out.setCodec("UTF-8");
#endif

    const int cols = m_proxy->columnCount();
    QStringList line;
    for (int c = 0; c < cols; ++c)
        line << m_proxy->headerData(c, Qt::Horizontal).toString();
    out << line.join(QLatin1Char(',')) << '\n';

    QApplication::setOverrideCursor(Qt::WaitCursor);
    const int rows = m_proxy->rowCount();
    for (int r = 0; r < rows; ++r) {
        line.clear();
        for (int c = 0; c < cols; ++c)
            line << m_proxy->index(r, c).data().toString();
        out << line.join(QLatin1Char(',')) << '\n';
    }
    QApplication::restoreOverrideCursor();
    return rows;
}
