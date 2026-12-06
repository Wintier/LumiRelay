#include "WebBridgeServer.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QUrl>
#include <QUrlQuery>

static void initLumixWebResources() {
    Q_INIT_RESOURCE(resources);
}

namespace lumix {

namespace {

QByteArray statusText(int code) {
    switch (code) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 500: return "Internal Server Error";
    case 502: return "Bad Gateway";
    default: return "OK";
    }
}

QJsonObject parseJsonBody(const QByteArray &body) {
    if (body.trimmed().isEmpty()) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    return doc.isObject() ? doc.object() : QJsonObject{};
}

} // namespace

WebBridgeServer::WebBridgeServer(LumixClient *client, QObject *parent)
    : QObject(parent), m_client(client) {
    initLumixWebResources();
    QFile f(QStringLiteral(":/web/index.html"));
    if (f.open(QIODevice::ReadOnly)) {
        m_indexHtml = f.readAll();
    } else {
        m_indexHtml = "<html><body><h1>LumiRelay Web UI resource missing</h1></body></html>";
    }

    connect(&m_server, &QTcpServer::newConnection, this, &WebBridgeServer::onNewConnection);
    if (m_client) {
        m_lastMockMode = m_client->isMockMode();
        m_lastConnected = m_client->state().connected;
        connect(m_client, &LumixClient::frameReady, this, &WebBridgeServer::onFrameReady);
        connect(m_client, &LumixClient::mediaListReady, this, &WebBridgeServer::onMediaListReady);
        connect(m_client, &LumixClient::mediaPageReady, this, &WebBridgeServer::onMediaPageReady);
        connect(m_client, &LumixClient::stateChanged, this, [this](const CameraState &st) {
            if (st.mockMode != m_lastMockMode || (!st.connected && m_lastConnected)) {
                m_cachedMedia.clear();
                m_cachedPages.clear();
                m_cachedTotalMedia = 0;
                m_thumbCache.clear();
                m_rawSizeCache.clear();
            }
            m_lastMockMode = st.mockMode;
            m_lastConnected = st.connected;
        });
    }
}

WebBridgeServer::~WebBridgeServer() {
    stop();
}

bool WebBridgeServer::start(quint16 port, const QHostAddress &address) {
    if (m_server.isListening()) {
        stop();
    }
    const bool ok = m_server.listen(address, port);
    emit runningChanged(ok);
    return ok;
}

void WebBridgeServer::stop() {
    for (auto &sock : m_mjpegClients) {
        if (sock) {
            sock->disconnectFromHost();
            sock->deleteLater();
        }
    }
    m_mjpegClients.clear();
    m_readBuffers.clear();
    m_pendingMediaRequests.clear();
    if (m_server.isListening()) {
        m_server.close();
    }
    emit runningChanged(false);
    emit clientCountChanged(0);
}

bool WebBridgeServer::isRunning() const {
    return m_server.isListening();
}

quint16 WebBridgeServer::port() const {
    return m_server.serverPort();
}

QStringList WebBridgeServer::localUrls() const {
    QStringList lanUrls;
    QStringList cameraApUrls;
    const quint16 p = m_server.serverPort();
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            !(iface.flags() & QNetworkInterface::IsRunning) ||
            (iface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                const QString ip = entry.ip().toString();
                if (!ip.isEmpty()) {
                    const QString url = QStringLiteral("http://%1:%2").arg(ip).arg(p);
                    // Panasonic direct Wi-Fi AP (192.168.54.x) only allows a single client,
                    // so prefer other LAN interfaces first for phone QR access.
                    if (ip.startsWith(QLatin1String("192.168.54."))) {
                        cameraApUrls.append(url);
                    } else {
                        lanUrls.append(url);
                    }
                }
            }
        }
    }
    QStringList urls = lanUrls;
    urls.append(cameraApUrls);
    if (urls.isEmpty()) {
        urls.append(QStringLiteral("http://127.0.0.1:%1").arg(p));
    }
    return urls;
}

void WebBridgeServer::onNewConnection() {
    while (m_server.hasPendingConnections()) {
        QTcpSocket *sock = m_server.nextPendingConnection();
        connect(sock, &QTcpSocket::readyRead, this, &WebBridgeServer::onSocketReadyRead);
        connect(sock, &QTcpSocket::disconnected, this, &WebBridgeServer::onSocketDisconnected);
    }
}

void WebBridgeServer::onSocketDisconnected() {
    auto *sock = qobject_cast<QTcpSocket *>(sender());
    if (!sock) {
        return;
    }
    m_readBuffers.remove(sock);
    for (int i = m_pendingMediaRequests.size() - 1; i >= 0; --i) {
        if (m_pendingMediaRequests[i].isNull() || m_pendingMediaRequests[i] == sock) {
            m_pendingMediaRequests.removeAt(i);
        }
    }
    bool removedMjpeg = false;
    for (int i = m_mjpegClients.size() - 1; i >= 0; --i) {
        if (m_mjpegClients[i].isNull() || m_mjpegClients[i] == sock) {
            m_mjpegClients.removeAt(i);
            removedMjpeg = true;
        }
    }
    if (removedMjpeg) {
        emit clientCountChanged(m_mjpegClients.size());
    }
    sock->deleteLater();
}

void WebBridgeServer::onSocketReadyRead() {
    auto *sock = qobject_cast<QTcpSocket *>(sender());
    if (!sock) {
        return;
    }

    QByteArray &buf = m_readBuffers[sock];
    buf.append(sock->readAll());

    const int headerEnd = buf.indexOf("\r\n\r\n");
    if (headerEnd == -1) {
        if (buf.size() > 65536) {
            sock->disconnectFromHost();
        }
        return;
    }

    const QByteArray headerBlock = buf.left(headerEnd);
    const QList<QByteArray> lines = headerBlock.split('\n');
    if (lines.isEmpty()) {
        sock->disconnectFromHost();
        return;
    }

    int contentLength = 0;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        const int colon = line.indexOf(':');
        if (colon > 0) {
            const QByteArray key = line.left(colon).trimmed().toLower();
            if (key == "content-length") {
                bool okLen = false;
                contentLength = line.mid(colon + 1).trimmed().toInt(&okLen);
                if (!okLen || contentLength < 0 || contentLength > 10 * 1024 * 1024) {
                    sendJson(sock, 400, {{QStringLiteral("error"), QStringLiteral("Invalid Content-Length")}});
                    m_readBuffers.remove(sock);
                    return;
                }
            }
        }
    }

    const int totalNeeded = headerEnd + 4 + contentLength;
    if (buf.size() < totalNeeded) {
        return;
    }

    const QList<QByteArray> reqParts = lines[0].trimmed().split(' ');
    if (reqParts.size() < 2) {
        sock->disconnectFromHost();
        return;
    }

    HttpRequest req;
    req.method = QString::fromLatin1(reqParts[0]).toUpper();
    const QUrl parsedUrl(QString::fromUtf8(reqParts[1]));
    req.path = parsedUrl.path();
    const QUrlQuery uq(parsedUrl.query());
    for (const auto &pair : uq.queryItems(QUrl::FullyDecoded)) {
        req.query.insert(pair.first, pair.second);
    }
    req.body = buf.mid(headerEnd + 4, contentLength);
    m_readBuffers.remove(sock);

    handleHttpRequest(sock, req);
}

void WebBridgeServer::handleHttpRequest(QTcpSocket *socket, const HttpRequest &req) {
    if (!m_client) {
        sendJson(socket, 500, {{QStringLiteral("error"), QStringLiteral("No camera client")}});
        return;
    }

    if (req.method == QLatin1String("GET") && (req.path == QLatin1String("/") || req.path == QLatin1String("/index.html"))) {
        sendResponse(socket, 200, "text/html; charset=utf-8", m_indexHtml);
        return;
    }

    if (req.method == QLatin1String("GET") && req.path == QLatin1String("/api/state")) {
        sendJson(socket, 200, m_client->state().toJson());
        return;
    }

    if (req.method == QLatin1String("GET") && req.path == QLatin1String("/api/liveview/mjpeg")) {
        startMjpegClient(socket);
        return;
    }

    if (req.method == QLatin1String("GET") && req.path == QLatin1String("/api/liveview/frame.jpg")) {
        const QByteArray jpg = m_client->latestJpeg();
        if (jpg.isEmpty()) {
            sendResponse(socket, 404, "text/plain", "No live view frame yet");
        } else {
            sendResponse(socket, 200, "image/jpeg", jpg, {{"Cache-Control", "no-store"}});
        }
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/connect")) {
        const QJsonObject j = parseJsonBody(req.body);
        m_client->connectToCamera(j.value(QStringLiteral("camera_ip")).toString());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/mode")) {
        const QJsonObject j = parseJsonBody(req.body);
        m_client->setMode(j.value(QStringLiteral("mode")).toString(QStringLiteral("rec")));
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/liveview/start")) {
        const QJsonObject j = parseJsonBody(req.body);
        m_client->startLiveView(j.value(QStringLiteral("quality")).toString());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/liveview/stop")) {
        m_client->stopLiveView();
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/capture")) {
        m_cachedMedia.clear();
        m_cachedPages.clear();
        m_cachedTotalMedia = 0;
        m_client->capturePhoto();
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/af")) {
        m_client->halfPressAf();
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/video")) {
        const QJsonObject j = parseJsonBody(req.body);
        m_client->setVideoRecording(j.value(QStringLiteral("start")).toBool());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/touchaf")) {
        if (!m_client->state().isTouchAfAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Touch AF is disabled in Manual Focus mode")}});
            return;
        }
        const QJsonObject j = parseJsonBody(req.body);
        m_client->touchAf(j.value(QStringLiteral("x")).toDouble(0.5),
                          j.value(QStringLiteral("y")).toDouble(0.5));
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/focus")) {
        if (!m_client->state().isManualFocusAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Manual focus is only available in MF mode")}});
            return;
        }
        const QJsonObject j = parseJsonBody(req.body);
        m_client->stepFocus(j.value(QStringLiteral("direction")).toString());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/focus/position")) {
        if (!m_client->state().isManualFocusAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Manual focus is only available in MF mode")}});
            return;
        }
        const QJsonObject j = parseJsonBody(req.body);
        m_client->setFocusPosition(j.value(QStringLiteral("position")).toInt());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/zoom")) {
        if (!m_client->state().isPowerZoomAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Power zoom is not supported in the current state")}});
            return;
        }
        const QJsonObject j = parseJsonBody(req.body);
        m_client->stepZoom(j.value(QStringLiteral("direction")).toString());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/zoom/position")) {
        if (!m_client->state().isPowerZoomAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Power zoom is not supported in the current state")}});
            return;
        }
        const QJsonObject j = parseJsonBody(req.body);
        m_client->setZoomNormalized(j.value(QStringLiteral("norm")).toDouble());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/setting")) {
        const QJsonObject j = parseJsonBody(req.body);
        const QString type = j.value(QStringLiteral("type")).toString();
        const QString value = j.value(QStringLiteral("value")).toString();
        if (type.isEmpty()) {
            sendJson(socket, 400, {{QStringLiteral("error"), QStringLiteral("Missing setting type")}});
            return;
        }
        m_client->setSetting(type, value);
        sendJson(socket, 200, {{QStringLiteral("ok"), true}, {QStringLiteral("type"), type}, {QStringLiteral("value"), value}});
        return;
    }

    if (req.method == QLatin1String("GET") && req.path == QLatin1String("/api/media")) {
        const bool forceRefresh = req.query.value(QStringLiteral("refresh")) == QLatin1String("1");
        const bool wantAll = req.query.value(QStringLiteral("all")) == QLatin1String("1");
        if (forceRefresh) {
            m_cachedMedia.clear();
            m_cachedPages.clear();
            m_cachedTotalMedia = 0;
        }
        if (wantAll) {
            if (!m_cachedMedia.isEmpty()) {
                QJsonArray arr;
                for (const auto &item : m_cachedMedia) {
                    arr.append(item.toJson());
                }
                sendJson(socket, 200, {
                    {QStringLiteral("items"), arr},
                    {QStringLiteral("total"), m_cachedMedia.size()},
                    {QStringLiteral("all"), true},
                    {QStringLiteral("cached"), true},
                });
                return;
            }
            m_pendingMediaRequests.append(socket);
            if (m_pendingMediaRequests.size() == 1) {
                m_client->listMedia(0, 5000);
            }
            return;
        }

        const int page = qMax(0, req.query.value(QStringLiteral("page"), QStringLiteral("0")).toInt());
        const int pageSize = qBound(1, req.query.value(QStringLiteral("page_size"), QStringLiteral("18")).toInt(), 200);
        if (!m_cachedMedia.isEmpty()) {
            const int total = m_cachedMedia.size();
            const int startIdx = page * pageSize;
            const int endIdx = qMin(total, startIdx + pageSize);
            QJsonArray arr;
            for (int i = startIdx; i < endIdx; ++i) {
                arr.append(m_cachedMedia[i].toJson());
            }
            sendJson(socket, 200, {
                {QStringLiteral("items"), arr},
                {QStringLiteral("page"), page},
                {QStringLiteral("page_size"), pageSize},
                {QStringLiteral("total"), total},
                {QStringLiteral("all"), false},
                {QStringLiteral("cached"), true},
            });
            return;
        }
        if (m_cachedPageSize == pageSize && m_cachedPages.contains(page)) {
            const auto &items = m_cachedPages.value(page);
            QJsonArray arr;
            for (const auto &item : items) {
                arr.append(item.toJson());
            }
            sendJson(socket, 200, {
                {QStringLiteral("items"), arr},
                {QStringLiteral("page"), page},
                {QStringLiteral("page_size"), pageSize},
                {QStringLiteral("total"), m_cachedTotalMedia},
                {QStringLiteral("all"), false},
                {QStringLiteral("cached"), true},
            });
            return;
        }
        m_pendingMediaPageRequests.append(socket);
        if (m_pendingMediaPageRequests.size() == 1) {
            m_client->listMediaPage(page, pageSize);
        }
        return;
    }

    if (req.method == QLatin1String("GET") && req.path == QLatin1String("/api/media/check-raw")) {
        const QString targetUrl = req.query.value(QStringLiteral("url"));
        if (targetUrl.isEmpty()) {
            sendJson(socket, 400, {{QStringLiteral("error"), QStringLiteral("Missing url")}});
            return;
        }
        if (m_rawSizeCache.contains(targetUrl)) {
            const qint64 sz = m_rawSizeCache.value(targetUrl);
            sendJson(socket, 200, {{QStringLiteral("available"), sz > 0}, {QStringLiteral("size"), qMax<qint64>(0, sz)}});
            return;
        }
        QPointer<QTcpSocket> sockPtr(socket);
        m_client->fetchMediaHead(
            targetUrl,
            [this, sockPtr, targetUrl](bool ok, qint64 len, const QString &, bool notFound) {
                if (ok && len > 0) {
                    m_rawSizeCache.insert(targetUrl, len);
                } else if (notFound) {
                    m_rawSizeCache.insert(targetUrl, -1);
                }
                if (!sockPtr) {
                    return;
                }
                sendJson(sockPtr, 200, {{QStringLiteral("available"), ok && len > 0}, {QStringLiteral("size"), qMax<qint64>(0, len)}});
            });
        return;
    }

    if (req.method == QLatin1String("GET") && req.path == QLatin1String("/api/media/proxy")) {
        const QString targetUrl = req.query.value(QStringLiteral("url"));
        const QString filename = req.query.value(QStringLiteral("name"));
        const bool forceDownload = req.query.value(QStringLiteral("download")) == QLatin1String("1");
        if (targetUrl.isEmpty()) {
            sendJson(socket, 400, {{QStringLiteral("error"), QStringLiteral("Missing url query parameter")}});
            return;
        }
        const bool isThumb = !forceDownload &&
                             (targetUrl.contains(QLatin1String("/DT"), Qt::CaseInsensitive) ||
                              targetUrl.startsWith(QLatin1String("mock://thumb/")));
        if (isThumb && m_thumbCache.contains(targetUrl)) {
            sendResponse(socket, 200, "image/jpeg", m_thumbCache.value(targetUrl),
                         {{"Cache-Control", "public, max-age=3600"}});
            return;
        }
        QPointer<QTcpSocket> sockPtr(socket);
        m_client->fetchMedia(
            targetUrl,
            [this, sockPtr, targetUrl, filename, forceDownload, isThumb](bool ok, const QByteArray &data, const QString &mime, const QString &err) {
                if (!sockPtr) {
                    return;
                }
                if (!ok) {
                    sendJson(sockPtr, 404, {{QStringLiteral("error"), err}});
                    return;
                }
                if (isThumb && data.size() < 128 * 1024) {
                    if (m_thumbCache.size() > 600) {
                        m_thumbCache.clear();
                    }
                    m_thumbCache.insert(targetUrl, data);
                }
                QByteArray effectiveMime = mime.toUtf8();
                const bool isRw2 = targetUrl.toUpper().endsWith(QLatin1String(".RW2")) ||
                                   filename.toUpper().endsWith(QLatin1String(".RW2"));
                if (isRw2) {
                    // Reject if the camera returned a JPEG (0xFF 0xD8) instead of a real RW2 file
                    if (m_client && !m_client->isMockMode() && data.startsWith(QByteArray("\xff\xd8", 2))) {
                        sendJson(sockPtr, 404, {{QStringLiteral("error"), QStringLiteral("No RW2 RAW file available for this image")}});
                        return;
                    }
                    // GH4's port 50001 server erroneously reports Content-Type: image/jpeg for .RW2 RAW files,
                    // which causes phone browsers to save them as .jpg. Force octet-stream for .RW2!
                    effectiveMime = "application/octet-stream";
                }
                QMap<QByteArray, QByteArray> headers;
                if (isThumb) {
                    headers.insert("Cache-Control", "public, max-age=3600");
                }
                if (forceDownload && !filename.isEmpty()) {
                    const QString safeName = QString(filename).remove(QLatin1Char('"')).remove(QLatin1Char('\r')).remove(QLatin1Char('\n'));
                    headers.insert("Content-Disposition", QStringLiteral("attachment; filename=\"%1\"").arg(safeName).toUtf8());
                }
                sendResponse(sockPtr, 200, effectiveMime, data, headers);
            });
        return;
    }

    sendJson(socket, 404, {{QStringLiteral("error"), QStringLiteral("Not found")}});
}

void WebBridgeServer::startMjpegClient(QTcpSocket *socket) {
    const QByteArray hdr =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n"
        "Cache-Control: no-store, no-cache, must-revalidate\r\n"
        "Connection: close\r\n\r\n";
    socket->write(hdr);
    socket->flush();

    m_mjpegClients.append(socket);
    emit clientCountChanged(m_mjpegClients.size());

    if (m_client && !m_client->latestJpeg().isEmpty()) {
        const QByteArray jpg = m_client->latestJpeg();
        const QByteArray chunk =
            "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: " +
            QByteArray::number(jpg.size()) + "\r\n\r\n" + jpg + "\r\n";
        socket->write(chunk);
        socket->flush();
    }
}

void WebBridgeServer::onFrameReady(const QByteArray &jpeg, const QImage &) {
    if (m_mjpegClients.isEmpty() || jpeg.isEmpty()) {
        return;
    }
    const QByteArray chunk =
        "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: " +
        QByteArray::number(jpeg.size()) + "\r\n\r\n" + jpeg + "\r\n";

    for (int i = m_mjpegClients.size() - 1; i >= 0; --i) {
        QTcpSocket *sock = m_mjpegClients[i];
        if (!sock || sock->state() != QAbstractSocket::ConnectedState) {
            m_mjpegClients.removeAt(i);
            continue;
        }
        // Drop frame for slow mobile clients rather than growing memory
        if (sock->bytesToWrite() > 512 * 1024) {
            continue;
        }
        sock->write(chunk);
    }
}

void WebBridgeServer::onMediaListReady(const QVector<MediaItem> &items) {
    m_cachedMedia = items;
    m_cachedTotalMedia = items.size();
    if (m_pendingMediaRequests.isEmpty()) {
        return;
    }
    QJsonArray arr;
    for (const auto &item : items) {
        arr.append(item.toJson());
    }
    const QJsonObject payload{
        {QStringLiteral("items"), arr},
        {QStringLiteral("total"), items.size()},
        {QStringLiteral("all"), true},
    };
    const auto waiting = m_pendingMediaRequests;
    m_pendingMediaRequests.clear();
    for (const auto &sock : waiting) {
        if (sock && sock->state() == QAbstractSocket::ConnectedState) {
            sendJson(sock, 200, payload);
        }
    }
}

void WebBridgeServer::onMediaPageReady(const QVector<MediaItem> &items, int pageIndex, int pageSize, int totalItems) {
    if (m_cachedPageSize != pageSize) {
        m_cachedPages.clear();
        m_cachedPageSize = pageSize;
    }
    m_cachedTotalMedia = totalItems;
    m_cachedPages.insert(pageIndex, items);
    if (m_pendingMediaPageRequests.isEmpty()) {
        return;
    }
    QJsonArray arr;
    for (const auto &item : items) {
        arr.append(item.toJson());
    }
    const QJsonObject payload{
        {QStringLiteral("items"), arr},
        {QStringLiteral("page"), pageIndex},
        {QStringLiteral("page_size"), pageSize},
        {QStringLiteral("total"), totalItems},
        {QStringLiteral("all"), false},
    };
    const auto waiting = m_pendingMediaPageRequests;
    m_pendingMediaPageRequests.clear();
    for (const auto &sock : waiting) {
        if (sock && sock->state() == QAbstractSocket::ConnectedState) {
            sendJson(sock, 200, payload);
        }
    }
}

void WebBridgeServer::sendResponse(
    QTcpSocket *socket,
    int statusCode,
    const QByteArray &contentType,
    const QByteArray &body,
    const QMap<QByteArray, QByteArray> &extraHeaders) {
    QByteArray resp;
    resp.append("HTTP/1.1 ");
    resp.append(QByteArray::number(statusCode));
    resp.append(' ');
    resp.append(statusText(statusCode));
    resp.append("\r\nContent-Type: ");
    resp.append(contentType);
    resp.append("\r\nContent-Length: ");
    resp.append(QByteArray::number(body.size()));
    resp.append("\r\nConnection: close\r\n");
    for (auto it = extraHeaders.cbegin(); it != extraHeaders.cend(); ++it) {
        resp.append(it.key());
        resp.append(": ");
        resp.append(it.value());
        resp.append("\r\n");
    }
    resp.append("\r\n");
    resp.append(body);
    socket->write(resp);
    socket->flush();
    socket->disconnectFromHost();
}

void WebBridgeServer::sendJson(QTcpSocket *socket, int statusCode, const QJsonObject &obj) {
    sendResponse(
        socket,
        statusCode,
        "application/json; charset=utf-8",
        QJsonDocument(obj).toJson(QJsonDocument::Compact),
        {{"Cache-Control", "no-store"}});
}

} // namespace lumix
