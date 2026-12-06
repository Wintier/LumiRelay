#pragma once

#include "../core/LumixClient.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QVector>

namespace lumix {

class WebBridgeServer : public QObject {
    Q_OBJECT
public:
    explicit WebBridgeServer(LumixClient *client, QObject *parent = nullptr);
    ~WebBridgeServer() override;

    bool start(quint16 port = 8080, const QHostAddress &address = QHostAddress::AnyIPv4);
    void stop();
    bool isRunning() const;
    quint16 port() const;
    QStringList localUrls() const;

signals:
    void runningChanged(bool running);
    void clientCountChanged(int count);

private slots:
    void onNewConnection();
    void onSocketReadyRead();
    void onSocketDisconnected();
    void onFrameReady(const QByteArray &jpeg, const QImage &image);
    void onMediaListReady(const QVector<lumix::MediaItem> &items);

private:
    struct HttpRequest {
        QString method;
        QString path;
        QMap<QString, QString> query;
        QByteArray body;
    };

    void handleHttpRequest(QTcpSocket *socket, const HttpRequest &req);
    void sendResponse(
        QTcpSocket *socket,
        int statusCode,
        const QByteArray &contentType,
        const QByteArray &body,
        const QMap<QByteArray, QByteArray> &extraHeaders = {});
    void sendJson(QTcpSocket *socket, int statusCode, const QJsonObject &obj);
    void startMjpegClient(QTcpSocket *socket);

    LumixClient *m_client = nullptr;
    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_readBuffers;
    QVector<QPointer<QTcpSocket>> m_mjpegClients;
    QVector<QPointer<QTcpSocket>> m_pendingMediaRequests;
    QVector<MediaItem> m_cachedMedia;
    QHash<QString, qint64> m_rawSizeCache;
    QHash<QString, QByteArray> m_thumbCache;
    QByteArray m_indexHtml;
    bool m_lastMockMode = false;
    bool m_lastConnected = false;
};

} // namespace lumix
