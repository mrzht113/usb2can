#include "seriallogwidget.h"

#include <QCheckBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QVBoxLayout>

#include <utility>

SerialLogWidget::SerialLogWidget(bool showChannel, QWidget *parent)
    : QWidget(parent)
    , m_showChannel(showChannel)
{
    m_text = new QPlainTextEdit;
    m_text->setReadOnly(true);
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_text->setMaximumBlockCount(20000);
    m_text->setUndoRedoEnabled(false);
    QFont mono(QStringLiteral("Consolas"), 10);
    mono.setStyleHint(QFont::Monospace);
    m_text->setFont(mono);
    m_text->setObjectName(QStringLiteral("serialLog"));

    m_pause = new QCheckBox(QStringLiteral("暂停"));
    m_hex = new QCheckBox(QStringLiteral("HEX显示"));
    m_scroll = new QCheckBox(QStringLiteral("自动滚动"));
    m_scroll->setChecked(true);
    m_showTx = new QCheckBox(QStringLiteral("发送"));
    m_showTx->setChecked(true);
    m_showRx = new QCheckBox(QStringLiteral("接收"));
    m_showRx->setChecked(true);

    auto *clearBtn = new QPushButton(QStringLiteral("清空"));
    auto *saveBtn = new QPushButton(QStringLiteral("保存"));
    m_counters = new QLabel;
    m_counters->setObjectName(QStringLiteral("hintLabel"));

    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(6, 4, 6, 4);
    bar->addWidget(new QLabel(QStringLiteral("显示:")));
    bar->addWidget(m_showTx);
    bar->addWidget(m_showRx);
    bar->addSpacing(12);
    bar->addWidget(m_hex);
    bar->addWidget(m_scroll);
    bar->addWidget(m_pause);
    bar->addSpacing(12);
    bar->addWidget(clearBtn);
    bar->addWidget(saveBtn);
    bar->addStretch();
    bar->addWidget(m_counters);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(m_text, 1);

    connect(clearBtn, &QPushButton::clicked, this, &SerialLogWidget::clear);
    connect(saveBtn, &QPushButton::clicked, this, &SerialLogWidget::save);

    updateCounters();
}

void SerialLogWidget::appendFrom(int channel, bool tx, const QByteArray &data)
{
    if (tx) {
        m_txBytes += data.size();
        ++m_txLines;
    } else {
        m_rxBytes += data.size();
        ++m_rxLines;
    }

    if (m_pause->isChecked())
        return;
    if ((tx && !m_showTx->isChecked()) || (!tx && !m_showRx->isChecked()))
        return;
    m_pending.append({QDateTime::currentDateTime(), channel, tx, data});
}

QString SerialLogWidget::format(const QByteArray &data) const
{
    // 二进制协议（如 U2C）的报文自动按 HEX 显示
    bool binary = false;
    for (char c : data) {
        const uchar u = uchar(c);
        if ((u < 0x20 && c != '\r' && c != '\n' && c != '\a') || u >= 0x7F) {
            binary = true;
            break;
        }
    }
    if (m_hex->isChecked() || binary)
        return QString::fromLatin1(data.toHex(' ').toUpper());

    // ASCII：控制字符转义显示，SLCAN 的行尾 \r 和错误 \a 也能看出来
    QString out;
    out.reserve(data.size() + 4);
    for (char c : data) {
        switch (c) {
        case '\r': out += QLatin1String("\\r"); break;
        case '\n': out += QLatin1String("\\n"); break;
        case '\a': out += QLatin1String("\\a"); break;
        default:
            if (uchar(c) < 0x20 || uchar(c) >= 0x7F)
                out += QStringLiteral("\\x%1").arg(uchar(c), 2, 16, QLatin1Char('0'));
            else
                out += QLatin1Char(c);
        }
    }
    return out;
}

void SerialLogWidget::flush()
{
    updateCounters();
    if (m_pending.isEmpty())
        return;

    QScrollBar *vbar = m_text->verticalScrollBar();
    const bool follow = m_scroll->isChecked();

    QTextCharFormat txFmt;
    txFmt.setForeground(QColor(0x1E, 0x6F, 0xD9));
    QTextCharFormat rxFmt;
    rxFmt.setForeground(QColor(0x1E, 0x8A, 0x3E));
    QTextCharFormat errFmt;
    errFmt.setForeground(QColor(0xD0, 0x30, 0x30));
    QTextCharFormat timeFmt;
    timeFmt.setForeground(QColor(0x88, 0x88, 0x88));

    QTextCursor cursor(m_text->document());
    cursor.movePosition(QTextCursor::End);
    cursor.beginEditBlock();
    for (const Entry &e : std::as_const(m_pending)) {
        if (!m_text->document()->isEmpty())
            cursor.insertBlock();
        cursor.insertText(e.time.toString(QStringLiteral("hh:mm:ss.zzz  ")), timeFmt);
        if (m_showChannel && e.channel >= 0)
            cursor.insertText(QStringLiteral("[通道 %1] ").arg(e.channel), timeFmt);
        const bool error = !e.tx && e.data.endsWith('\a');
        const QTextCharFormat &fmt = error ? errFmt : (e.tx ? txFmt : rxFmt);
        cursor.insertText(e.tx ? QStringLiteral("发送 → ") : QStringLiteral("接收 ← "), fmt);
        cursor.insertText(format(e.data), fmt);
    }
    cursor.endEditBlock();
    m_pending.clear();

    if (follow)
        vbar->setValue(vbar->maximum());
}

void SerialLogWidget::clear()
{
    m_pending.clear();
    m_text->clear();
    m_txBytes = m_rxBytes = m_txLines = m_rxLines = 0;
    updateCounters();
}

void SerialLogWidget::updateCounters()
{
    m_counters->setText(QStringLiteral("发送 %1 行 / %2 字节    接收 %3 行 / %4 字节")
                            .arg(m_txLines).arg(m_txBytes).arg(m_rxLines).arg(m_rxBytes));
}

void SerialLogWidget::save()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存驱动报文"),
        QStringLiteral("raw_%1.txt").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss"))),
        QStringLiteral("文本文件 (*.txt)"));
    if (path.isEmpty())
        return;

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("保存驱动报文"), QStringLiteral("无法写入文件：%1").arg(file.errorString()));
        return;
    }
    file.write(m_text->toPlainText().toUtf8());
}
