#pragma once

#include "protocolconfig.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

class ProtocolConfigDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ProtocolConfigDialog(const ProtocolConfig &cfg, QWidget *parent = nullptr);

    ProtocolConfig config() const;

private:
    enum RuleColumn { RcEnabled, RcName, RcId, RcMask, RcType, RcData, RcColor, RcCount };

    void addRuleRow(const HighlightRule &rule);
    void updateProtocolHint();
    void updatePluginButton();
    void openPluginConfig();
    bool validate();
    void accept() override;

    QComboBox *m_protocol;
    QLabel *m_protocolHint;
    QPushButton *m_pluginButton;
    QTableWidget *m_rules;
};
