#pragma once

#include <QMap>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUdpSocket>
#include <QVector>

namespace lumix {

struct DiscoveredCamera {
    QString ip;
    QString name;   // e.g. "DMC-GH4"
    QString source; // "Camera Wi-Fi AP" | "UPnP SSDP" | "Saved IP" | "Subnet Scan"
};

class CameraDiscovery : public QObject {
    Q_OBJECT
public:
    explicit CameraDiscovery(QObject *parent = nullptr);
    ~CameraDiscovery() override;

    bool isRunning() const { return m_running; }

    // Starts discovery across:
    //  1) Direct camera Wi-Fi AP (192.168.54.x interface -> 192.168.54.1)
    //  2) UPnP SSDP M-SEARCH on all active non-loopback IPv4 interfaces
    //  3) Saved / recent camera IPs (handles routed IoT subnets)
    //  4) Optional fast TCP:60606 sweep of the routed /24 subnet if nothing found in steps 1-3
    void startDiscovery(const QStringList &recentIps = {});
    void cancel();

    // Pure helpers (unit-testable)
    static QString extractSsdpLocation(const QByteArray &datagram);
    static bool parseUpnpDddForLumix(const QString &xml, QString &friendlyNameOut);
    static bool isCameraApSubnetIp(const QString &ip);
    static QStringList updateRecentIpsList(const QStringList &existing, const QString &ip, int maxCount = 5);

signals:
    void cameraFound(const lumix::DiscoveredCamera &camera);
    void statusChanged(const QString &message);
    void finished(const QVector<lumix::DiscoveredCamera> &cameras);

private:
    void sendSsdpSearches();
    void probeCandidateIp(const QString &ip, const QString &source);
    void probeLocationUrl(const QString &url, const QString &fallbackIp, const QString &source);
    void recordCamera(const QString &ip, const QString &name, const QString &source);
    void maybeStartRoutedSubnetScan();
    void pumpSubnetScan();
    void maybeFinish();
    void finishNow();

    QNetworkAccessManager m_nam;
    QVector<QUdpSocket *> m_ssdpSockets;
    QVector<QPointer<QNetworkReply>> m_activeReplies;
    QTimer m_phase1Timer;
    QTimer m_deadlineTimer;
    quint64 m_generation = 0;
    bool m_running = false;
    bool m_phase1Done = false;
    bool m_subnetScanStarted = false;

    QStringList m_recentIps;
    QSet<QString> m_probedIps;
    QSet<QString> m_probedLocations;
    QMap<QString, DiscoveredCamera> m_foundByIp;

    // Bounded TCP:60606 routed subnet sweep
    QStringList m_scanQueue;
    int m_scanInFlight = 0;
    int m_httpProbesInFlight = 0;
};

} // namespace lumix
