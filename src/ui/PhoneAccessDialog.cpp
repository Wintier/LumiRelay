#include "PhoneAccessDialog.h"
#include "../core/QrGenerator.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QPixmap>
#include <QVBoxLayout>

namespace lumix {

PhoneAccessDialog::PhoneAccessDialog(WebBridgeServer *server, QWidget *parent)
    : QDialog(parent), m_server(server) {
    setWindowTitle(tr("Phone Web Server & QR Access"));
    setMinimumWidth(380);

    auto *root = new QVBoxLayout(this);

    auto *desc = new QLabel(
        tr("Host a lightweight local web interface from this computer so your phone can view the live feed, "
           "control the camera, and download photos over your local network.\n\n"
           "Note: The camera's direct Wi-Fi hotspot only allows one device at a time. Connect your phone and "
           "this computer to the same LAN (for example, Ethernet/home Wi-Fi on this PC while connected to the "
           "camera, or connect the camera to your router using its \"Via Network\" Wi-Fi mode)."),
        this);
    desc->setWordWrap(true);
    root->addWidget(desc);

    auto *ctrlRow = new QHBoxLayout();
    ctrlRow->addWidget(new QLabel(tr("Port:"), this));
    m_portSpin = new QSpinBox(this);
    m_portSpin->setRange(1024, 65535);
    m_portSpin->setValue(m_server && m_server->isRunning() ? m_server->port() : 8080);

    m_toggleBtn = new QPushButton(this);
    m_copyBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-copy")), tr("Copy URL"), this);

    ctrlRow->addWidget(m_portSpin);
    ctrlRow->addWidget(m_toggleBtn, 1);
    ctrlRow->addWidget(m_copyBtn);
    root->addLayout(ctrlRow);

    m_statusLabel = new QLabel(this);
    m_urlsLabel = new QLabel(this);
    m_urlsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_urlsLabel->setWordWrap(true);

    m_qrLabel = new QLabel(this);
    m_qrLabel->setAlignment(Qt::AlignCenter);
    m_qrLabel->setMinimumSize(220, 220);

    root->addWidget(m_statusLabel);
    root->addWidget(m_urlsLabel);
    root->addWidget(m_qrLabel, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_toggleBtn, &QPushButton::clicked, this, &PhoneAccessDialog::toggleServer);
    connect(m_copyBtn, &QPushButton::clicked, this, &PhoneAccessDialog::copyPrimaryUrl);
    if (m_server) {
        connect(m_server, &WebBridgeServer::runningChanged, this, &PhoneAccessDialog::refreshUi);
    }

    refreshUi();
}

void PhoneAccessDialog::toggleServer() {
    if (!m_server) {
        return;
    }
    if (m_server->isRunning()) {
        m_server->stop();
    } else {
        m_server->start(static_cast<quint16>(m_portSpin->value()));
    }
    refreshUi();
}

void PhoneAccessDialog::copyPrimaryUrl() {
    if (!m_server || !m_server->isRunning()) {
        return;
    }
    const QStringList urls = m_server->localUrls();
    if (!urls.isEmpty()) {
        QApplication::clipboard()->setText(urls.first());
        m_statusLabel->setText(tr("Copied %1 to clipboard.").arg(urls.first()));
    }
}

void PhoneAccessDialog::refreshUi() {
    const bool running = m_server && m_server->isRunning();
    m_portSpin->setEnabled(!running);
    m_copyBtn->setEnabled(running);
    m_toggleBtn->setText(running ? tr("Stop Web Server") : tr("Start Web Server"));
    m_toggleBtn->setIcon(QIcon::fromTheme(running ? QStringLiteral("media-playback-stop")
                                                  : QStringLiteral("media-playback-start")));

    if (!running) {
        m_statusLabel->setText(tr("<b>Status:</b> Stopped"));
        m_urlsLabel->setText(tr("Start the server to generate a phone URL and QR code."));
        m_qrLabel->setPixmap(QPixmap());
        m_qrLabel->setText(tr("Server stopped"));
        return;
    }

    const QStringList urls = m_server->localUrls();
    m_statusLabel->setText(tr("<b>Status:</b> Running on port %1").arg(m_server->port()));
    m_urlsLabel->setText(tr("<b>Open on your phone:</b><br>%1").arg(urls.join(QStringLiteral("<br>"))));

    const QImage qr = QrGenerator::encodeToImage(urls.first(), 6, 4);
    if (!qr.isNull()) {
        m_qrLabel->setPixmap(QPixmap::fromImage(qr));
    }
}

} // namespace lumix
