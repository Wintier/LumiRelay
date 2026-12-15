#pragma once

#include "CameraTypes.h"
#include "LumixProtocol.h"
#include "MockCameraEngine.h"

#include <QByteArray>
#include <QImage>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QTimer>
#include <QUdpSocket>
#include <functional>

namespace lumix {

class LumixClient : public QObject {
    Q_OBJECT
public:
    explicit LumixClient(QObject *parent = nullptr);
    ~LumixClient() override;

    void setMockMode(bool enabled);
    bool isMockMode() const { return m_state.mockMode; }

    void setCameraIp(const QString &ip);
    QString cameraIp() const { return m_state.cameraIp; }

    void setUdpPort(quint16 port) { m_udpPort = port; }
    quint16 udpPort() const { return m_udpPort; }

    const CameraState &state() const { return m_state; }
    QByteArray latestJpeg() const { return m_latestJpeg; }
    QByteArray latestUdpHeader() const { return m_latestUdpHeader; }
    QImage latestImage() const { return m_latestImage; }

    // Session & mode control
    void connectToCamera(const QString &cameraIp = QString());
    void disconnectFromCamera(bool waitForStopStream = false);
    void setMode(const QString &mode); // "rec" | "play"
    void refreshState();
    void refreshMenu();

    // Live view
    void startLiveView(const QString &quality = QString());
    void stopLiveView();

    // Shooting & lens controls
    void capturePhoto();
    void halfPressAf();
    void cancelCapture();
    void setVideoRecording(bool start);
    void touchAf(double xNorm, double yNorm);
    void stepFocus(const QString &direction);
    void setFocusPosition(int targetPos);
    void stepZoom(const QString &direction);
    void setZoomNormalized(double normPos);
    void setSetting(const QString &type, const QString &value);

    // Raw cam.cgi diagnostics
    void sendRawCommand(const QMap<QString, QString> &params);

    // UPnP / DLNA gallery & download
    void listMedia(int start = 0, int maxItems = 1000);
    void listMediaPage(int pageIndex, int pageSize = 18);
    void fetchMedia(
        const QString &url,
        std::function<void(bool ok, const QByteArray &data, const QString &mimeType, const QString &error)> callback,
        std::function<void(qint64 bytesReceived, qint64 bytesTotal)> progressCallback = nullptr);
    QNetworkReply *openMediaStream(const QString &url, QString *errorOut = nullptr);
    bool isAllowedMediaUrl(const QUrl &parsed) const;
    void fetchMediaHead(
        const QString &url,
        std::function<void(bool ok, qint64 contentLength, const QString &recDateTime, bool notFound)> callback,
        int retriesLeft = 1);

signals:
    void stateChanged(const lumix::CameraState &state);
    void frameReady(const QByteArray &jpeg, const QImage &image);
    void mediaListReady(const QVector<lumix::MediaItem> &items);
    void mediaPageReady(const QVector<lumix::MediaItem> &items, int pageIndex, int pageSize, int totalItems);
    void mediaListProgress(int loaded, int total);
    void rawResponseReady(const QString &requestUrl, const QString &responseBody);
    void statusMessage(const QString &message);
    void errorOccurred(const QString &error);

private slots:
    void onKeepAliveTick();
    void onUdpReadyRead();
    void onMockFrame(const QByteArray &jpeg, const QImage &image);

private:
    struct PendingCgi {
        QMap<QString, QString> params;
        std::function<void(bool ok, const QString &body, const QString &error)> callback;
        quint64 sessionGen = 0;
    };

    void camCgiGet(
        const QMap<QString, QString> &params,
        std::function<void(bool ok, const QString &body, const QString &error)> callback = nullptr,
        bool highPriority = false);
    void dispatchNextCgi();
    bool hasQueuedCgi() const { return !m_cgiHighQueue.isEmpty() || !m_cgiNormalQueue.isEmpty(); }
    void resetSessionState();
    bool ensureUdpBound();
    void closeUdp();
    void startUpnpBrowseAll(int maxItems);
    void startUpnpBrowseNewestPage(int pageIndex, int pageSize);
    void sendUpnpBrowseRange(
        const QString &controlUrl,
        const QString &serviceType,
        int startIndex,
        int endExclusive,
        bool isPaged,
        int pageIndex,
        int pageSize,
        int knownTotal,
        bool allowServiceFallback,
        int retriesLeft);
    void querySingleSetting(const QString &type);
    void queryLensInfo();
    void queryCurMenu();
    void pollLiveTelemetry();
    void updateModeDisabledSettings();
    void startStreamNow();
    void continueFocusSeek();
    void emitState();

    QNetworkAccessManager m_nam;
    QUdpSocket *m_udpSocket = nullptr;
    QByteArray m_udpReassembly;
    QTimer m_keepAliveTimer;

    CameraState m_state;
    MenuSchema m_menuSchema;
    QMap<QString, QString> m_wireCmdTypes;
    quint16 m_udpPort = 49152;
    QString m_clientName = QStringLiteral("LumiRelay");
    QString m_upnpControlUrl;
    QString m_upnpServiceType = QStringLiteral("urn:schemas-upnp-org:service:ContentDirectory:1");
    QVector<MediaItem> m_browseAccumulated;
    int m_browseGeneration = 0;

    QByteArray m_latestJpeg;
    QByteArray m_latestUdpHeader;
    QImage m_latestImage;
    QQueue<PendingCgi> m_cgiHighQueue;
    QQueue<PendingCgi> m_cgiNormalQueue;
    QPointer<QNetworkReply> m_activeCgiReply;
    bool m_cgiInFlight = false;
    bool m_destroying = false;
    quint64 m_sessionGen = 0;
    QTimer m_cgiPaceTimer;
    int m_consecutiveCgiErrors = 0;
    int m_lastMinApertureApex = -1;
    int m_lastMaxApertureApex = -1;
    int m_lastMinShutterApex = 0;
    int m_lastMaxShutterApex = 0;

    bool m_focusSeekActive = false;
    bool m_focusSeekFineOnly = false;
    int m_focusSeekTarget = 0;
    int m_focusSeekStepsLeft = 0;
    int m_focusSeekLastPos = -1;
    int m_focusFastStep = 220;
    quint64 m_focusSeekGen = 0;
    QTimer m_focusSeekTimer;
    int m_keepAliveCount = 0;
    QTimer m_zoomSeekStopTimer;

    MockCameraEngine m_mock;
};

} // namespace lumix
