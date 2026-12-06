#include "MockCameraEngine.h"
#include "LumixProtocol.h"

#include <QBuffer>
#include <QDateTime>
#include <QFont>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

namespace lumix {

MockCameraEngine::MockCameraEngine(QObject *parent)
    : QObject(parent) {
    m_timer.setInterval(66); // ~15 fps
    connect(&m_timer, &QTimer::timeout, this, &MockCameraEngine::onTick);
    m_clock.start();
}

void MockCameraEngine::ensureMediaInitialized() const {
    if (m_mediaInitialized) {
        return;
    }
    m_mediaInitialized = true;

    struct Preset {
        const char *title;
        const char *date;
        QColor sky;
        QColor accent;
    };
    const QVector<Preset> presets = {
        {"P1040211.JPG", "2026-12-05T18:10:00", QColor(34, 62, 98), QColor(232, 152, 74)},
        {"P1040212.JPG", "2026-12-05T18:14:22", QColor(26, 78, 68), QColor(126, 212, 166)},
        {"P1040213.JPG", "2026-12-05T18:21:05", QColor(68, 38, 86), QColor(235, 122, 168)},
        {"P1040214.RW2", "2026-12-05T18:25:12", QColor(42, 48, 62), QColor(112, 188, 245)},
        {"P1040215.MP4", "2026-12-05T18:35:40", QColor(58, 42, 34), QColor(245, 186, 92)},
    };

    int idx = 1;
    for (const auto &p : presets) {
        const QString title = QString::fromLatin1(p.title);
        const QByteArray bytes = renderSamplePhoto(title, p.sky, p.accent, 1280, 720);
        MediaItem item;
        item.id = QStringLiteral("mock-%1").arg(idx++);
        item.title = title;
        item.date = QString::fromLatin1(p.date);
        item.mediaType = title.endsWith(QLatin1String(".MP4"))
                             ? QStringLiteral("video")
                             : QStringLiteral("image");
        item.mimeType = title.endsWith(QLatin1String(".MP4"))
                            ? QStringLiteral("video/mp4")
                            : QStringLiteral("image/jpeg");
        item.url = QStringLiteral("mock://media/%1").arg(title);
        item.previewUrl = QStringLiteral("mock://thumb/%1").arg(title);
        item.thumbnailUrl = QStringLiteral("mock://thumb/%1").arg(title);
        item.size = bytes.size();
        item.resolution = QStringLiteral("1280x720");
        m_media.append({item, bytes});
    }
}

void MockCameraEngine::initializeState(CameraState &state) {
    m_statePtr = &state;
    state.mockMode = true;
    state.mode = QStringLiteral("rec");
    state.camMode = QStringLiteral("rec");
    state.recModeName = QStringLiteral("M");
    state.battery = QStringLiteral("3/3");
    state.remainCapacity = QStringLiteral("412");
    state.videoRemainTime = QStringLiteral("01:14:20");
    state.sdMemory = QStringLiteral("set");
    state.focusMax = 1024;
    state.focusInfinityRatio = 0.875;
    state.focusPos = qRound(m_focusPos * state.focusMax);
    state.focusPosKnown = true;
    state.lensMinMm = 14;
    state.lensMaxMm = 42;
    state.zoomNorm = qBound(0.0, (m_zoom - 0.6) / 1.6, 1.0);
    state.powerZoomSupported = true;
    state.menuOptions = LumixProtocol::defaultGh4Options();
    state.settings = {
        {QStringLiteral("iso"), QStringLiteral("400")},
        {QStringLiteral("shtrspeed"), QStringLiteral("1792/256")},
        {QStringLiteral("focal"), QStringLiteral("768/256")},
        {QStringLiteral("excomp"), QStringLiteral("0")},
        {QStringLiteral("whitebalance"), QStringLiteral("daylight")},
        {QStringLiteral("focusmode"), QStringLiteral("afs")},
        {QStringLiteral("afmode"), QStringLiteral("1area")},
        {QStringLiteral("drivemode"), QStringLiteral("single")},
        {QStringLiteral("lightmetering"), QStringLiteral("multi")},
        {QStringLiteral("colormode"), QStringLiteral("cinelike_d")},
        {QStringLiteral("quality"), QStringLiteral("raw_fine")},
        {QStringLiteral("aspectratio"), QStringLiteral("16:9")},
        {QStringLiteral("videoformat"), QStringLiteral("mp4")},
        {QStringLiteral("videoquality"), QStringLiteral("4k_24p_100m")},
        {QStringLiteral("liveviewsize"), QStringLiteral("vga")},
    };
}

void MockCameraEngine::startStream(CameraState &state) {
    m_statePtr = &state;
    state.streaming = true;
    if (!m_timer.isActive()) {
        m_timer.start();
    }
    onTick();
}

void MockCameraEngine::stopStream(CameraState &state) {
    state.streaming = false;
    m_timer.stop();
}

QString MockCameraEngine::capturePhoto(CameraState &state) {
    ensureMediaInitialized();
    m_shutterFlashUntilMs = m_clock.elapsed() + 140;
    const int num = 1040216 + m_media.size();
    const QString title = QStringLiteral("P%1.JPG").arg(num);
    const QByteArray bytes = renderSamplePhoto(title, QColor(32, 56, 84), QColor(244, 166, 92), 1280, 720);

    MediaItem item;
    item.id = QStringLiteral("mock-%1").arg(m_media.size() + 1);
    item.title = title;
    item.date = QDateTime::currentDateTime().toString(Qt::ISODate);
    item.mediaType = QStringLiteral("image");
    item.mimeType = QStringLiteral("image/jpeg");
    item.url = QStringLiteral("mock://media/%1").arg(title);
    item.previewUrl = QStringLiteral("mock://thumb/%1").arg(title);
    item.thumbnailUrl = QStringLiteral("mock://thumb/%1").arg(title);
    item.size = bytes.size();
    item.resolution = QStringLiteral("1280x720");
    m_media.prepend({item, bytes});

    const int rem = qMax(0, state.remainCapacity.toInt() - 1);
    state.remainCapacity = QString::number(rem);
    return title;
}

void MockCameraEngine::setTouchAf(double xNorm, double yNorm) {
    m_afX = qBound(0.05, xNorm, 0.95);
    m_afY = qBound(0.05, yNorm, 0.95);
    m_afFlashUntilMs = m_clock.elapsed() + 900;
}

void MockCameraEngine::stepFocus(CameraState &state, const QString &direction) {
    if (direction == QLatin1String("tele-fast")) {
        m_focusPos = qMin(1.0, m_focusPos + 0.08);
    } else if (direction == QLatin1String("tele-normal")) {
        m_focusPos = qMin(1.0, m_focusPos + 0.025);
    } else if (direction == QLatin1String("wide-normal")) {
        m_focusPos = qMax(0.0, m_focusPos - 0.025);
    } else if (direction == QLatin1String("wide-fast")) {
        m_focusPos = qMax(0.0, m_focusPos - 0.08);
    }
    state.focusMax = 1024;
    state.focusPos = qBound(0, qRound(m_focusPos * state.focusMax), state.focusMax);
    state.focusPosKnown = true;
}

void MockCameraEngine::setFocusPosition(CameraState &state, int pos) {
    state.focusMax = qMax(1, state.focusMax);
    state.focusPos = qBound(0, pos, state.focusMax);
    m_focusPos = static_cast<double>(state.focusPos) / static_cast<double>(state.focusMax);
    state.focusPosKnown = true;
}

void MockCameraEngine::stepZoom(CameraState &state, const QString &direction) {
    if (direction == QLatin1String("tele-fast")) {
        m_zoom = qMin(2.2, m_zoom + 0.18);
    } else if (direction == QLatin1String("tele-normal")) {
        m_zoom = qMin(2.2, m_zoom + 0.08);
    } else if (direction == QLatin1String("wide-normal")) {
        m_zoom = qMax(0.6, m_zoom - 0.08);
    } else if (direction == QLatin1String("wide-fast")) {
        m_zoom = qMax(0.6, m_zoom - 0.18);
    }
    state.zoomNorm = qBound(0.0, (m_zoom - 0.6) / 1.6, 1.0);
}

void MockCameraEngine::setZoomNormalized(CameraState &state, double norm) {
    const double clamped = qBound(0.0, norm, 1.0);
    m_zoom = 0.6 + clamped * 1.6;
    state.zoomNorm = clamped;
}

QVector<MediaItem> MockCameraEngine::listMedia(int start, int count) const {
    ensureMediaInitialized();
    QVector<MediaItem> out;
    const int end = qMin(m_media.size(), start + count);
    for (int i = qMax(0, start); i < end; ++i) {
        out.append(m_media[i].first);
    }
    return out;
}

bool MockCameraEngine::fetchMedia(const QString &url, QByteArray &outBytes, QString &outMime) const {
    ensureMediaInitialized();
    const QString name = url.section(QLatin1Char('/'), -1);
    for (const auto &entry : m_media) {
        if (entry.first.title == name) {
            if (url.startsWith(QLatin1String("mock://thumb/"))) {
                QImage img;
                img.loadFromData(entry.second, "JPG");
                QImage thumb = img.scaled(320, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                QBuffer buf(&outBytes);
                buf.open(QIODevice::WriteOnly);
                thumb.save(&buf, "JPG", 78);
                outMime = QStringLiteral("image/jpeg");
                return true;
            }
            outBytes = entry.second;
            outMime = entry.first.mimeType;
            return true;
        }
    }
    return false;
}

void MockCameraEngine::onTick() {
    if (!m_statePtr || !m_statePtr->streaming) {
        return;
    }
    const double seconds = m_clock.elapsed() / 1000.0;
    QImage img = renderLiveFrame(seconds);
    QByteArray jpeg;
    QBuffer buf(&jpeg);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "JPG", 80);
    emit frameGenerated(jpeg, img);
}

QByteArray MockCameraEngine::renderSamplePhoto(
    const QString &title,
    const QColor &skyColor,
    const QColor &accentColor,
    int width,
    int height) const {
    QImage img(width, height, QImage::Format_RGB32);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient grad(0, 0, 0, height);
    grad.setColorAt(0.0, skyColor);
    grad.setColorAt(1.0, accentColor.darker(140));
    p.fillRect(0, 0, width, height, grad);

    const int cx = width / 2;
    const int cy = static_cast<int>(height * 0.45);
    const int rad = qMin(width, height) / 5;
    p.setBrush(accentColor);
    p.setPen(QPen(Qt::white, 3));
    p.drawEllipse(QPoint(cx, cy), rad, rad);

    QPainterPath ridge;
    ridge.moveTo(0, height);
    ridge.lineTo(width * 0.24, height * 0.58);
    ridge.lineTo(width * 0.50, height * 0.76);
    ridge.lineTo(width * 0.78, height * 0.52);
    ridge.lineTo(width, height * 0.72);
    ridge.lineTo(width, height);
    ridge.closeSubpath();
    p.fillPath(ridge, QColor(18, 22, 28));

    p.fillRect(24, height - 60, 360, 38, QColor(10, 12, 16, 200));
    p.setPen(QColor(238, 242, 248));
    QFont f = p.font();
    f.setPointSize(13);
    f.setBold(true);
    p.setFont(f);
    p.drawText(38, height - 35, QStringLiteral("LUMIX GH4  •  %1").arg(title));
    p.end();

    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "JPG", 88);
    return out;
}

QImage MockCameraEngine::renderLiveFrame(double seconds) const {
    const bool qvga = m_statePtr && m_statePtr->settings.value(QStringLiteral("liveviewsize")) == QLatin1String("qvga");
    const int w = qvga ? 320 : 640;
    const int h = qvga ? 180 : 360;

    QImage img(w, h, QImage::Format_RGB32);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient bg(0, 0, 0, h);
    bg.setColorAt(0.0, QColor(24, 34, 52));
    bg.setColorAt(0.65, QColor(42, 62, 86));
    bg.setColorAt(1.0, QColor(22, 28, 36));
    p.fillRect(0, 0, w, h, bg);

    // Moving subject scaled by simulated zoom
    const int cx = static_cast<int>(w * (0.5 + 0.22 * qSin(seconds * 1.1)));
    const int cy = static_cast<int>(h * (0.48 + 0.14 * qCos(seconds * 0.85)));
    const int rad = static_cast<int>(qMin(w, h) * 0.14 * m_zoom);
    p.setBrush(QColor(232, 144, 68));
    p.setPen(QPen(QColor(255, 224, 180), 2));
    p.drawEllipse(QPoint(cx, cy), rad, rad);

    // High-contrast test chart bars (great for verifying Focus Peaking & Histogram)
    const int barY = h - 54;
    for (int i = 0; i < 6; ++i) {
        const int bx = 18 + i * 24;
        const int lum = 40 + i * 40;
        p.fillRect(bx, barY, 18, 28, QColor(lum, lum, lum));
    }

    // AF target indicator baked into camera stream preview
    const int ax = static_cast<int>(m_afX * w);
    const int ay = static_cast<int>(m_afY * h);
    const int box = qMax(14, static_cast<int>(qMin(w, h) * 0.08));
    const QColor afColor = (m_clock.elapsed() < m_afFlashUntilMs)
                               ? QColor(74, 222, 128)
                               : QColor(250, 204, 21);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(afColor, 2));
    p.drawRect(ax - box, ay - box, box * 2, box * 2);

    if (m_clock.elapsed() < m_shutterFlashUntilMs) {
        p.fillRect(0, 0, w, h, QColor(250, 250, 250, 220));
    }
    p.end();
    return img;
}

} // namespace lumix
