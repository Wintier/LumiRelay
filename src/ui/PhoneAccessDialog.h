#pragma once

#include "../web/WebBridgeServer.h"

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>

namespace lumix {

class PhoneAccessDialog : public QDialog {
    Q_OBJECT
public:
    explicit PhoneAccessDialog(WebBridgeServer *server, QWidget *parent = nullptr);

private slots:
    void toggleServer();
    void copyPrimaryUrl();
    void refreshUi();

private:
    WebBridgeServer *m_server = nullptr;
    QSpinBox *m_portSpin = nullptr;
    QPushButton *m_toggleBtn = nullptr;
    QPushButton *m_copyBtn = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_urlsLabel = nullptr;
    QLabel *m_qrLabel = nullptr;
};

} // namespace lumix
