#pragma once

#include "../core/LumixClient.h"

#include <QLineEdit>
#include <QPlainTextEdit>
#include <QWidget>

namespace lumix {

class DiagnosticsWidget : public QWidget {
    Q_OBJECT
public:
    explicit DiagnosticsWidget(LumixClient *client, QWidget *parent = nullptr);

public slots:
    void appendResponse(const QString &url, const QString &body);

private slots:
    void sendCustom();

private:
    LumixClient *m_client = nullptr;
    QLineEdit *m_modeEdit = nullptr;
    QLineEdit *m_typeEdit = nullptr;
    QLineEdit *m_valEdit = nullptr;
    QPlainTextEdit *m_log = nullptr;
};

} // namespace lumix
