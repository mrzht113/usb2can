#include "protocolconfig.h"

#include <QSettings>

static int nibble(QChar c, bool *wild)
{
    *wild = false;
    if (c == QLatin1Char('?') || c == QLatin1Char('x') || c == QLatin1Char('X')) {
        *wild = true;
        return 0;
    }
    bool ok = false;
    const int v = QString(c).toInt(&ok, 16);
    return ok ? v : -1;
}

bool HighlightRule::compile()
{
    m_value.clear();
    m_mask.clear();

    QString s = dataPattern;
    s.remove(QLatin1Char(' '));
    if (s.size() % 2 != 0)
        return false;

    for (int i = 0; i < s.size(); i += 2) {
        bool wh = false;
        bool wl = false;
        const int hi = nibble(s[i], &wh);
        const int lo = nibble(s[i + 1], &wl);
        if (hi < 0 || lo < 0) {
            m_value.clear();
            m_mask.clear();
            return false;
        }
        m_value.append(char((hi << 4) | lo));
        m_mask.append(char((wh ? 0x00 : 0xF0) | (wl ? 0x00 : 0x0F)));
    }
    return true;
}

bool HighlightRule::matches(const CanFrame &f) const
{
    if (!enabled)
        return false;
    if ((frameType == 1 && f.extended) || (frameType == 2 && !f.extended))
        return false;
    if ((f.id ^ id) & mask)
        return false;

    for (int i = 0; i < m_value.size(); ++i) {
        const quint8 m = quint8(m_mask[i]);
        if (m == 0)
            continue;
        if (i >= f.data.size())
            return false;
        if ((quint8(f.data[i]) ^ quint8(m_value[i])) & m)
            return false;
    }
    return true;
}

const HighlightRule *ProtocolConfig::match(const CanFrame &f) const
{
    for (const HighlightRule &r : rules)
        if (r.matches(f))
            return &r;
    return nullptr;
}

void ProtocolConfig::load()
{
    QSettings s;
    protocol = s.value(QStringLiteral("protocol/id")).toString();
    if (protocol.isEmpty()) {
        // 旧版本存的是数字（0 无 / 1 CANopen / 2 Cyphal / 3 DroneCAN / 4 J1939），迁移一次
        switch (s.value(QStringLiteral("protocol/type"), 0).toInt()) {
        case 1: protocol = QStringLiteral("canopen"); break;
        case 2: protocol = QStringLiteral("cyphal"); break;
        case 3: protocol = QStringLiteral("dronecan"); break;
        case 4: protocol = QStringLiteral("j1939"); break;
        default: break;
        }
    }
    rules.clear();
    const int n = s.beginReadArray(QStringLiteral("protocol/rules"));
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        HighlightRule r;
        r.enabled = s.value(QStringLiteral("enabled"), true).toBool();
        r.name = s.value(QStringLiteral("name")).toString();
        r.id = s.value(QStringLiteral("id")).toUInt();
        r.mask = s.value(QStringLiteral("mask"), 0x1FFFFFFFu).toUInt();
        r.frameType = s.value(QStringLiteral("frameType")).toInt();
        r.dataPattern = s.value(QStringLiteral("data")).toString();
        r.color = QColor(s.value(QStringLiteral("color"), QStringLiteral("#fff1b0")).toString());
        r.compile();
        rules.append(r);
    }
    s.endArray();
}

void ProtocolConfig::save() const
{
    QSettings s;
    s.setValue(QStringLiteral("protocol/id"), protocol);
    s.remove(QStringLiteral("protocol/type"));   // 旧版本的键，迁移后不再使用
    s.remove(QStringLiteral("protocol/rules"));
    s.beginWriteArray(QStringLiteral("protocol/rules"), rules.size());
    for (int i = 0; i < rules.size(); ++i) {
        const HighlightRule &r = rules[i];
        s.setArrayIndex(i);
        s.setValue(QStringLiteral("enabled"), r.enabled);
        s.setValue(QStringLiteral("name"), r.name);
        s.setValue(QStringLiteral("id"), r.id);
        s.setValue(QStringLiteral("mask"), r.mask);
        s.setValue(QStringLiteral("frameType"), r.frameType);
        s.setValue(QStringLiteral("data"), r.dataPattern);
        s.setValue(QStringLiteral("color"), r.color.name());
    }
    s.endArray();
}
