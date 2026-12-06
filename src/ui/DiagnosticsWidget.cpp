#include "DiagnosticsWidget.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace lumix {

DiagnosticsWidget::DiagnosticsWidget(LumixClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    auto *root = new QVBoxLayout(this);

    auto *quickRow = new QHBoxLayout();
    auto addQuick = [&](const QString &label, const QMap<QString, QString> &params) {
        auto *b = new QPushButton(label, this);
        connect(b, &QPushButton::clicked, this, [this, params]() {
            if (m_client) m_client->sendRawCommand(params);
        });
        quickRow->addWidget(b);
    };
    addQuick(QStringLiteral("getstate"), {{QStringLiteral("mode"), QStringLiteral("getstate")}});
    addQuick(QStringLiteral("curmenu"), {{QStringLiteral("mode"), QStringLiteral("getinfo")}, {QStringLiteral("type"), QStringLiteral("curmenu")}});
    addQuick(QStringLiteral("allmenu"), {{QStringLiteral("mode"), QStringLiteral("getinfo")}, {QStringLiteral("type"), QStringLiteral("allmenu")}});
    addQuick(QStringLiteral("capability"), {{QStringLiteral("mode"), QStringLiteral("getinfo")}, {QStringLiteral("type"), QStringLiteral("capability")}});
    auto *udpBtn = new QPushButton(tr("Dump UDP Header"), this);
    connect(udpBtn, &QPushButton::clicked, this, [this]() {
        if (!m_client) return;
        const QByteArray hdr = m_client->latestUdpHeader();
        appendResponse(QStringLiteral("UDP LiveView Header (%1 bytes)").arg(hdr.size()),
                       QString::fromLatin1(hdr.toHex(' ')));
    });
    quickRow->addWidget(udpBtn);
    root->addLayout(quickRow);

    auto *customRow = new QHBoxLayout();
    m_modeEdit = new QLineEdit(QStringLiteral("getstate"), this);
    m_modeEdit->setPlaceholderText(QStringLiteral("mode"));
    m_typeEdit = new QLineEdit(this);
    m_typeEdit->setPlaceholderText(QStringLiteral("type (optional)"));
    m_valEdit = new QLineEdit(this);
    m_valEdit->setPlaceholderText(QStringLiteral("value (optional)"));
    auto *sendBtn = new QPushButton(tr("Send cam.cgi"), this);
    auto *clearBtn = new QPushButton(tr("Clear"), this);

    customRow->addWidget(new QLabel(QStringLiteral("mode:"), this));
    customRow->addWidget(m_modeEdit);
    customRow->addWidget(new QLabel(QStringLiteral("type:"), this));
    customRow->addWidget(m_typeEdit);
    customRow->addWidget(new QLabel(QStringLiteral("value:"), this));
    customRow->addWidget(m_valEdit);
    customRow->addWidget(sendBtn);
    customRow->addWidget(clearBtn);
    root->addLayout(customRow);

    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(400);
    root->addWidget(m_log, 1);

    connect(sendBtn, &QPushButton::clicked, this, &DiagnosticsWidget::sendCustom);
    connect(clearBtn, &QPushButton::clicked, m_log, &QPlainTextEdit::clear);
    if (m_client) {
        connect(m_client, &LumixClient::rawResponseReady, this, &DiagnosticsWidget::appendResponse);
    }
}

void DiagnosticsWidget::sendCustom() {
    if (!m_client || m_modeEdit->text().trimmed().isEmpty()) {
        return;
    }
    QMap<QString, QString> params;
    params.insert(QStringLiteral("mode"), m_modeEdit->text().trimmed());
    if (!m_typeEdit->text().trimmed().isEmpty()) {
        params.insert(QStringLiteral("type"), m_typeEdit->text().trimmed());
    }
    if (!m_valEdit->text().trimmed().isEmpty()) {
        params.insert(QStringLiteral("value"), m_valEdit->text().trimmed());
    }
    m_client->sendRawCommand(params);
}

void DiagnosticsWidget::appendResponse(const QString &url, const QString &body) {
    m_log->appendPlainText(QStringLiteral(">>> %1\n%2\n").arg(url, body.left(2000).trimmed()));
}

} // namespace lumix
