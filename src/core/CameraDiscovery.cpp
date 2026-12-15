#include "CameraDiscovery.h"
#include "LumixProtocol.h"

#include <QHostAddress>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTcpSocket>
#include <QUrl>
#include <QXmlStreamReader>

namespace lumix {

CameraDiscovery::CameraDiscovery(QObject *parent)
    : QObject(parent) {
    m_phase1Timer.setSingleShot(true);
    connect(&m_phase1Timer, &QTimer::timeout, this, [this]() {
        if (!m_running) return;
        m_phase1Done = true;
        if (m_foundByIp.isEmpty() && !m_subnetScanStarted) {
            maybeStartRoutedSubnetScan();
        } else {
            maybeFinish();
        }
    });
    m_deadlineTimer.setSingleShot(true);
    connect(&m_deadlineTimer, &QTimer::timeout, this, [this]() {
        if (m_running) {
            finishNow();
        }
    });
}

CameraDiscovery::~CameraDiscovery() {
    cancel();
}

bool CameraDiscovery::isCameraApSubnetIp(const QString &ip) {
    return ip.trimmed().startsWith(QLatin1String("192.168.54."));
}

QStringList CameraDiscovery::updateRecentIpsList(const QStringList &existing, const QString &ip, int maxCount) {
    const QString cleaned = ip.trimmed();
    QStringList out;
    if (!cleaned.isEmpty()) {
        out.append(cleaned);
    }
    for (const QString &item : existing) {
        const QString t = item.trimmed();
        if (!t.isEmpty() && !out.contains(t)) {
            out.append(t);
        }
        if (out.size() >= maxCount) {
            break;
        }
    }
    while (out.size() > maxCount) {
        out.removeLast();
    }
    return out;
}

QString CameraDiscovery::extractSsdpLocation(const QByteArray &datagram) {
    const QList<QByteArray> lines = datagram.split('\n');
    for (const QByteArray &raw : lines) {
        const QString line = QString::fromLatin1(raw).trimmed();
        if (line.startsWith(QLatin1String("LOCATION:"), Qt::CaseInsensitive)) {
            return line.mid(9).trimmed();
        }
    }
    return {};
}

bool CameraDiscovery::parseUpnpDddForLumix(const QString &xml, QString &friendlyNameOut) {
    QXmlStreamReader reader(xml.trimmed());
    QString manufacturer;
    QString modelName;
    QString friendlyName;
    bool inDevice = false;

    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            const QString tag = reader.name().toString();
            if (tag == QLatin1String("device")) {
                inDevice = true;
            } else if (inDevice) {
                if (tag == QLatin1String("manufacturer") && manufacturer.isEmpty()) {
                    manufacturer = reader.readElementText().trimmed();
                } else if (tag == QLatin1String("modelName") && modelName.isEmpty()) {
                    modelName = reader.readElementText().trimmed();
                } else if (tag == QLatin1String("friendlyName") && friendlyName.isEmpty()) {
                    friendlyName = reader.readElementText().trimmed();
                }
            }
        }
    }

    const QString combined = (manufacturer + QLatin1Char(' ') + modelName + QLatin1Char(' ') + friendlyName).toUpper();
    const bool isLumix = combined.contains(QLatin1String("PANASONIC")) ||
                         combined.contains(QLatin1String("LUMIX")) ||
                         modelName.toUpper().startsWith(QLatin1String("DMC-")) ||
                         modelName.toUpper().startsWith(QLatin1String("DC-"));
    if (!isLumix) {
        return false;
    }
    friendlyNameOut = !friendlyName.isEmpty() ? friendlyName
                      : (!modelName.isEmpty() ? modelName : QStringLiteral("Lumix Camera"));
    return true;
}

void CameraDiscovery::cancel() {
    ++m_generation;
    m_phase1Timer.stop();
    m_deadlineTimer.stop();
    m_running = false;
    m_phase1Done = false;
    m_subnetScanStarted = false;
    m_scanQueue.clear();
    m_scanInFlight = 0;
    m_httpProbesInFlight = 0;
    for (const auto &reply : m_activeReplies) {
        if (reply && reply->isRunning()) {
            reply->abort();
        }
    }
    m_activeReplies.clear();
    for (QUdpSocket *sock : m_ssdpSockets) {
        sock->close();
        sock->deleteLater();
    }
    m_ssdpSockets.clear();
}

void CameraDiscovery::startDiscovery(const QStringList &recentIps) {
    cancel();
    m_running = true;
    m_phase1Done = false;
    m_subnetScanStarted = false;
    m_recentIps = recentIps;
    m_probedIps.clear();
    m_probedLocations.clear();
    m_foundByIp.clear();

    emit statusChanged(tr("Searching for Lumix cameras (Wi-Fi AP, UPnP SSDP, recent IPs)..."));

    // 1. Check if any active interface is on Panasonic's direct Wi-Fi AP subnet (192.168.54.x)
    bool onCameraAp = false;
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            !(iface.flags() & QNetworkInterface::IsRunning) ||
            (iface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol &&
                isCameraApSubnetIp(entry.ip().toString())) {
                onCameraAp = true;
            }
        }
    }
    if (onCameraAp) {
        probeCandidateIp(QStringLiteral("192.168.54.1"), tr("Camera Wi-Fi AP"));
    }

    // 2. Send UPnP SSDP M-SEARCH across all active IPv4 interfaces
    sendSsdpSearches();

    // 3. Probe recent / saved IPs (handles static-DHCP cameras on routed subnets like IoT VLANs)
    for (const QString &ip : m_recentIps) {
        const QString trimmed = ip.trimmed();
        if (!trimmed.isEmpty()) {
            probeCandidateIp(trimmed, isCameraApSubnetIp(trimmed) ? tr("Camera Wi-Fi AP") : tr("Recent IP"));
        }
    }

    // Wait ~1.8s for AP + SSDP + recent-IP responses; if nothing found, sweep routed /24 if applicable
    m_phase1Timer.start(1800);
    // Hard overall deadline so Discover can never hang indefinitely
    m_deadlineTimer.start(7500);
}

void CameraDiscovery::sendSsdpSearches() {
    static const QList<QByteArray> kTargets = {
        QByteArray("urn:schemas-upnp-org:device:MediaServer:1"),
        QByteArray("upnp:rootdevice"),
    };
    const QHostAddress ssdpGroup(QStringLiteral("239.255.255.250"));

    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            !(iface.flags() & QNetworkInterface::IsRunning) ||
            (iface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol) {
                continue;
            }
            auto *sock = new QUdpSocket(this);
            if (!sock->bind(entry.ip(), 0, QUdpSocket::ShareAddress)) {
                sock->deleteLater();
                continue;
            }
            sock->setSocketOption(QAbstractSocket::MulticastTtlOption, 2);
            connect(sock, &QUdpSocket::readyRead, this, [this, sock]() {
                if (!m_running) return;
                while (sock->hasPendingDatagrams()) {
                    QByteArray buf;
                    buf.resize(static_cast<int>(sock->pendingDatagramSize()));
                    QHostAddress sender;
                    sock->readDatagram(buf.data(), buf.size(), &sender);
                    const QString loc = extractSsdpLocation(buf);
                    if (!loc.isEmpty()) {
                        const QString ip = QUrl(loc).host().isEmpty() ? sender.toString() : QUrl(loc).host();
                        if (!ip.isEmpty() && !m_foundByIp.contains(ip)) {
                            probeLocationUrl(loc, ip, tr("UPnP SSDP"));
                        }
                    }
                }
            });
            for (const QByteArray &st : kTargets) {
                const QByteArray pkt =
                    "M-SEARCH * HTTP/1.1\r\n"
                    "HOST: 239.255.255.250:1900\r\n"
                    "MAN: \"ssdp:discover\"\r\n"
                    "MX: 1\r\n"
                    "ST: " + st + "\r\n\r\n";
                sock->writeDatagram(pkt, ssdpGroup, 1900);
            }
            m_ssdpSockets.append(sock);
        }
    }
}

void CameraDiscovery::probeCandidateIp(const QString &ip, const QString &source) {
    if (!m_running || ip.isEmpty() || m_probedIps.contains(ip)) {
        return;
    }
    m_probedIps.insert(ip);
    probeLocationUrl(QStringLiteral("http://%1:60606/Server0/ddd").arg(ip), ip, source);
}

void CameraDiscovery::probeLocationUrl(const QString &url, const QString &fallbackIp, const QString &source) {
    if (!m_running || url.isEmpty() || m_probedLocations.contains(url)) {
        return;
    }
    const QUrl parsed(url);
    if (!parsed.isValid() || parsed.scheme().compare(QLatin1String("http"), Qt::CaseInsensitive) != 0) {
        return;
    }
    m_probedLocations.insert(url);
    const quint64 gen = m_generation;
    QNetworkRequest req{parsed};
    req.setRawHeader("Connection", "close");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    req.setTransferTimeout(1400);
    ++m_httpProbesInFlight;
    QNetworkReply *reply = m_nam.get(req);
    m_activeReplies.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, fallbackIp, source, gen]() {
        const bool ok = (reply->error() == QNetworkReply::NoError);
        const QString body = QString::fromUtf8(reply->readAll());
        const QString host = reply->url().host().isEmpty() ? fallbackIp : reply->url().host();
        reply->deleteLater();
        if (gen != m_generation || !m_running) {
            return;
        }
        m_httpProbesInFlight = qMax(0, m_httpProbesInFlight - 1);

        QString friendlyName;
        if (ok && parseUpnpDddForLumix(body, friendlyName)) {
            recordCamera(host, friendlyName, source);
        } else if (!host.isEmpty() && !m_foundByIp.contains(host) &&
                   (source == tr("Camera Wi-Fi AP") || source == tr("Recent IP"))) {
            // Fallback: verify cam.cgi?mode=getstate directly in case UPnP DDD is on a different path
            QNetworkRequest cgiReq(QUrl(QStringLiteral("http://%1/cam.cgi?mode=getstate").arg(host)));
            cgiReq.setRawHeader("Connection", "close");
            cgiReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
            cgiReq.setTransferTimeout(1200);
            ++m_httpProbesInFlight;
            QNetworkReply *cgiReply = m_nam.get(cgiReq);
            m_activeReplies.append(cgiReply);
            connect(cgiReply, &QNetworkReply::finished, this, [this, cgiReply, host, source, gen]() {
                const bool cgiOk = (cgiReply->error() == QNetworkReply::NoError);
                const QString cgiBody = QString::fromUtf8(cgiReply->readAll());
                cgiReply->deleteLater();
                if (gen != m_generation || !m_running) return;
                m_httpProbesInFlight = qMax(0, m_httpProbesInFlight - 1);
                if (cgiOk && LumixProtocol::parseCamCgiResult(cgiBody) == QLatin1String("ok")) {
                    recordCamera(host, QStringLiteral("Lumix Camera"), source);
                }
                maybeFinish();
            });
            return;
        }

        maybeFinish();
    });
}

void CameraDiscovery::recordCamera(const QString &ip, const QString &name, const QString &source) {
    if (ip.isEmpty()) return;
    if (m_foundByIp.contains(ip)) {
        // Prefer richer model name if previously generic
        if (m_foundByIp[ip].name == QLatin1String("Lumix Camera") && name != QLatin1String("Lumix Camera")) {
            m_foundByIp[ip].name = name;
        }
        return;
    }
    DiscoveredCamera cam{ip, name, source};
    m_foundByIp.insert(ip, cam);
    emit cameraFound(cam);
}

void CameraDiscovery::maybeStartRoutedSubnetScan() {
    m_subnetScanStarted = true;
    // Collect local /24 prefixes so we only sweep routed subnets that SSDP cannot reach
    QSet<QString> localPrefixes;
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            !(iface.flags() & QNetworkInterface::IsRunning) ||
            (iface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                const QStringList octets = entry.ip().toString().split(QLatin1Char('.'));
                if (octets.size() == 4) {
                    localPrefixes.insert(octets.mid(0, 3).join(QLatin1Char('.')));
                }
            }
        }
    }

    QString targetPrefix;
    for (const QString &ip : m_recentIps) {
        const QStringList octets = ip.trimmed().split(QLatin1Char('.'));
        if (octets.size() == 4 && !isCameraApSubnetIp(ip)) {
            const QString prefix = octets.mid(0, 3).join(QLatin1Char('.'));
            if (!localPrefixes.contains(prefix)) {
                targetPrefix = prefix;
                break;
            }
        }
    }

    if (targetPrefix.isEmpty()) {
        if (m_httpProbesInFlight <= 0) {
            finishNow();
        }
        return;
    }

    emit statusChanged(tr("Scanning routed subnet %1.0/24 for Lumix cameras...").arg(targetPrefix));
    for (int host = 1; host <= 254; ++host) {
        const QString cand = QStringLiteral("%1.%2").arg(targetPrefix).arg(host);
        if (!m_probedIps.contains(cand)) {
            m_scanQueue.append(cand);
        }
    }
    pumpSubnetScan();
}

void CameraDiscovery::pumpSubnetScan() {
    constexpr int kMaxConcurrent = 32;
    while (m_running && m_scanInFlight < kMaxConcurrent && !m_scanQueue.isEmpty()) {
        const QString ip = m_scanQueue.takeFirst();
        ++m_scanInFlight;
        auto *sock = new QTcpSocket(this);
        auto *timer = new QTimer(sock);
        timer->setSingleShot(true);

        auto doneOne = [this, sock, timer](bool open, const QString &hostIp) {
            if (!sock->property("done").toBool()) {
                sock->setProperty("done", true);
                timer->stop();
                sock->abort();
                sock->deleteLater();
                m_scanInFlight = qMax(0, m_scanInFlight - 1);
                if (m_running && open) {
                    probeCandidateIp(hostIp, tr("Subnet Scan"));
                }
                if (m_running) {
                    if (!m_scanQueue.isEmpty()) {
                        pumpSubnetScan();
                    } else {
                        maybeFinish();
                    }
                }
            }
        };

        connect(sock, &QTcpSocket::connected, this, [doneOne, ip]() { doneOne(true, ip); });
        connect(sock, QOverload<QAbstractSocket::SocketError>::of(&QAbstractSocket::errorOccurred),
                this, [doneOne, ip](QAbstractSocket::SocketError) { doneOne(false, ip); });
        connect(timer, &QTimer::timeout, this, [doneOne, ip]() { doneOne(false, ip); });

        timer->start(300);
        sock->connectToHost(ip, 60606);
    }
    maybeFinish();
}

void CameraDiscovery::maybeFinish() {
    if (!m_running) return;
    if (m_phase1Done && m_scanQueue.isEmpty() && m_scanInFlight <= 0 && m_httpProbesInFlight <= 0) {
        finishNow();
    }
}

void CameraDiscovery::finishNow() {
    if (!m_running) return;
    QVector<DiscoveredCamera> results;
    for (auto it = m_foundByIp.cbegin(); it != m_foundByIp.cend(); ++it) {
        results.append(it.value());
    }
    cancel();
    emit finished(results);
}

} // namespace lumix
