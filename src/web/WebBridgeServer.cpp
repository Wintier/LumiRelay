#include "WebBridgeServer.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QUrl>
#include <QUrlQuery>
#include <memory>

static void initLumixWebResources() {
    Q_INIT_RESOURCE(resources);
}

namespace lumix {

namespace {

QByteArray statusText(int code) {
    switch (code) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 415: return "Unsupported Media Type";
    case 500: return "Internal Server Error";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    default: return "OK";
    }
}

bool parseJsonBody(const QByteArray &body, QJsonObject &out) {
    out = {};
    if (body.trimmed().isEmpty()) {
        return true;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    out = doc.object();
    return true;
}

QByteArray sanitizeMediaMime(const QString &mime) {
    const QString m = mime.section(QLatin1Char(';'), 0, 0).trimmed().toLower();
    if (m == QLatin1String("image/jpeg") || m == QLatin1String("image/png") ||
        m == QLatin1String("video/mp4") || m == QLatin1String("video/quicktime") ||
        m == QLatin1String("video/mp2t") || m == QLatin1String("video/vnd.dlna.mpeg-tts")) {
        return m.toLatin1();
    }
    return "application/octet-stream";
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
    for (auto &sock : m_pendingMediaRequests) {
        if (sock) {
            sendJson(sock, 503, {{QStringLiteral("error"), QStringLiteral("Server stopped")}});
        }
    }
    m_pendingMediaRequests.clear();
    for (auto &waiter : m_pendingMediaPageRequests) {
        if (waiter.socket) {
            sendJson(waiter.socket, 503, {{QStringLiteral("error"), QStringLiteral("Server stopped")}});
        }
    }
    m_pendingMediaPageRequests.clear();
    for (auto it = m_readBuffers.begin(); it != m_readBuffers.end(); ++it) {
        if (it.key()) {
            it.key()->disconnectFromHost();
        }
    }
    m_readBuffers.clear();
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
    for (int i = m_pendingMediaPageRequests.size() - 1; i >= 0; --i) {
        if (m_pendingMediaPageRequests[i].socket.isNull() || m_pendingMediaPageRequests[i].socket == sock) {
            m_pendingMediaPageRequests.removeAt(i);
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
    QMap<QByteArray, QByteArray> headers;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        const int colon = line.indexOf(':');
        if (colon > 0) {
            const QByteArray key = line.left(colon).trimmed().toLower();
            const QByteArray val = line.mid(colon + 1).trimmed();
            headers.insert(key, val);
            if (key == "content-length") {
                bool okLen = false;
                contentLength = val.toInt(&okLen);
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
    req.headers = std::move(headers);
    req.body = buf.mid(headerEnd + 4, contentLength);
    m_readBuffers.remove(sock);

    handleHttpRequest(sock, req);
}

void WebBridgeServer::handleHttpRequest(QTcpSocket *socket, const HttpRequest &req) {
    if (!m_client) {
        sendJson(socket, 500, {{QStringLiteral("error"), QStringLiteral("No camera client")}});
        return;
    }

    // CSRF protection on all mutating POST requests without breaking plain bookmarks:
    // 1) Reject cross-origin browser requests when Origin header doesn't match Host.
    // 2) Require Content-Type: application/json when a body is sent (blocks simple-form/text-plain CSRF).
    QJsonObject jsonBody;
    if (req.method == QLatin1String("POST")) {
        const QByteArray origin = req.headers.value("origin");
        const QByteArray host = req.headers.value("host");
        if (!origin.isEmpty() && !host.isEmpty()) {
            const QUrl originUrl(QString::fromUtf8(origin));
            const QString originHostPort = originUrl.port() > 0
                                               ? QStringLiteral("%1:%2").arg(originUrl.host()).arg(originUrl.port())
                                               : originUrl.host();
            if (originHostPort.compare(QString::fromUtf8(host), Qt::CaseInsensitive) != 0) {
                sendJson(socket, 403, {{QStringLiteral("error"), QStringLiteral("Cross-origin POST rejected")}});
                return;
            }
        }
        const QByteArray ct = req.headers.value("content-type").toLower();
        if (!req.body.trimmed().isEmpty() && !ct.contains("application/json")) {
            sendJson(socket, 415, {{QStringLiteral("error"), QStringLiteral("Content-Type must be application/json")}});
            return;
        }
        if (!parseJsonBody(req.body, jsonBody)) {
            sendJson(socket, 400, {{QStringLiteral("error"), QStringLiteral("Malformed JSON body")}});
            return;
        }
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
        // Reconnect using the desktop-configured camera IP only (prevent SSRF IP retargeting via web API)
        m_client->connectToCamera();
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/mode")) {
        m_client->setMode(jsonBody.value(QStringLiteral("mode")).toString(QStringLiteral("rec")));
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/liveview/start")) {
        m_client->startLiveView(jsonBody.value(QStringLiteral("quality")).toString());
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
        m_client->setVideoRecording(jsonBody.value(QStringLiteral("start")).toBool());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/touchaf")) {
        if (!m_client->state().isTouchAfAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Touch AF is disabled in Manual Focus mode")}});
            return;
        }
        m_client->touchAf(jsonBody.value(QStringLiteral("x")).toDouble(0.5),
                          jsonBody.value(QStringLiteral("y")).toDouble(0.5));
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/focus")) {
        if (!m_client->state().isManualFocusAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Manual focus is only available in MF mode")}});
            return;
        }
        m_client->stepFocus(jsonBody.value(QStringLiteral("direction")).toString());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/focus/position")) {
        if (!m_client->state().isManualFocusAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Manual focus is only available in MF mode")}});
            return;
        }
        m_client->setFocusPosition(jsonBody.value(QStringLiteral("position")).toInt());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/zoom")) {
        if (!m_client->state().isPowerZoomAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Power zoom is not supported in the current state")}});
            return;
        }
        m_client->stepZoom(jsonBody.value(QStringLiteral("direction")).toString());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/zoom/position")) {
        if (!m_client->state().isPowerZoomAllowed()) {
            sendJson(socket, 409, {{QStringLiteral("error"), QStringLiteral("Power zoom is not supported in the current state")}});
            return;
        }
        m_client->setZoomNormalized(jsonBody.value(QStringLiteral("norm")).toDouble());
        sendJson(socket, 200, {{QStringLiteral("ok"), true}});
        return;
    }

    if (req.method == QLatin1String("POST") && req.path == QLatin1String("/api/setting")) {
        const QString type = jsonBody.value(QStringLiteral("type")).toString();
        const QString value = jsonBody.value(QStringLiteral("value")).toString();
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
        m_pendingMediaPageRequests.append({socket, page, pageSize});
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
        // Stream large real-camera media (RAW / MP4 / full JPG) directly without buffering the whole file in RAM
        if (!isThumb && !m_client->isMockMode()) {
            QString streamErr;
            QNetworkReply *reply = m_client->openMediaStream(targetUrl, &streamErr);
            if (!reply) {
                sendJson(socket, 403, {{QStringLiteral("error"), streamErr}});
                return;
            }
            const bool isRw2 = targetUrl.toUpper().endsWith(QLatin1String(".RW2")) ||
                               filename.toUpper().endsWith(QLatin1String(".RW2"));
            QPointer<QTcpSocket> sockPtr(socket);
            auto headersSent = std::make_shared<bool>(false);
            auto abortedBadRw2 = std::make_shared<bool>(false);

            connect(socket, &QTcpSocket::disconnected, reply, [reply]() {
                if (reply->isRunning()) {
                    reply->abort();
                }
            });

            auto sendStreamHeaders = [this, sockPtr, reply, headersSent, isRw2, forceDownload, filename]() {
                if (*headersSent || !sockPtr || sockPtr->state() != QAbstractSocket::ConnectedState) {
                    return;
                }
                *headersSent = true;
                const QByteArray mime = isRw2
                                            ? QByteArray("application/octet-stream")
                                            : sanitizeMediaMime(reply->header(QNetworkRequest::ContentTypeHeader).toString());
                qint64 totalLen = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
                if (totalLen <= 0) {
                    totalLen = reply->rawHeader("X-FILE_SIZE").trimmed().toLongLong();
                }
                QByteArray hdr = "HTTP/1.1 200 OK\r\nContent-Type: " + mime +
                                 "\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n";
                if (totalLen > 0) {
                    hdr += "Content-Length: " + QByteArray::number(totalLen) + "\r\n";
                }
                if (forceDownload && !filename.isEmpty()) {
                    const QString safeName = QString(filename).remove(QLatin1Char('"')).remove(QLatin1Char('\r')).remove(QLatin1Char('\n'));
                    hdr += "Content-Disposition: attachment; filename=\"" + safeName.toUtf8() + "\"\r\n";
                }
                hdr += "\r\n";
                sockPtr->write(hdr);
            };

            connect(reply, &QNetworkReply::readyRead, this,
                    [this, reply, sockPtr, headersSent, abortedBadRw2, isRw2, sendStreamHeaders]() {
                        if (!sockPtr || sockPtr->state() != QAbstractSocket::ConnectedState) {
                            reply->abort();
                            return;
                        }
                        const QByteArray chunk = reply->readAll();
                        if (chunk.isEmpty()) return;
                        if (!*headersSent) {
                            if (isRw2 && chunk.startsWith(QByteArray("\xff\xd8", 2))) {
                                *abortedBadRw2 = true;
                                reply->abort();
                                sendJson(sockPtr, 404, {{QStringLiteral("error"), QStringLiteral("No RW2 RAW file available for this image")}});
                                return;
                            }
                            sendStreamHeaders();
                        }
                        sockPtr->write(chunk);
                    });

            connect(reply, &QNetworkReply::finished, this,
                    [this, reply, sockPtr, headersSent, abortedBadRw2, sendStreamHeaders]() {
                        const auto err = reply->error();
                        const QString errStr = reply->errorString();
                        const QByteArray tail = reply->readAll();
                        reply->deleteLater();
                        if (*abortedBadRw2 || !sockPtr || sockPtr->state() != QAbstractSocket::ConnectedState) {
                            return;
                        }
                        if (err != QNetworkReply::NoError && !*headersSent) {
                            sendJson(sockPtr, 404, {{QStringLiteral("error"), errStr}});
                            return;
                        }
                        if (!*headersSent) {
                            sendStreamHeaders();
                        }
                        if (!tail.isEmpty()) {
                            sockPtr->write(tail);
                        }
                        sockPtr->flush();
                        sockPtr->disconnectFromHost();
                    });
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
                QByteArray effectiveMime = sanitizeMediaMime(mime);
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
    QVector<PendingPageWaiter> remaining;
    for (const auto &waiter : m_pendingMediaPageRequests) {
        if (!waiter.socket || waiter.socket->state() != QAbstractSocket::ConnectedState) {
            continue;
        }
        if (waiter.page == pageIndex && waiter.pageSize == pageSize) {
            sendJson(waiter.socket, 200, payload);
        } else {
            remaining.append(waiter);
        }
    }
    m_pendingMediaPageRequests = remaining;
    if (!m_pendingMediaPageRequests.isEmpty() && m_client) {
        const auto &next = m_pendingMediaPageRequests.first();
        m_client->listMediaPage(next.page, next.pageSize);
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
    resp.append("\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n");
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
