#include "ViewfinderWidget.h"
#include "../core/LumixProtocol.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <array>

namespace lumix {

ViewfinderWidget::ViewfinderWidget(QWidget *parent)
    : QWidget(parent) {
    setMinimumSize(480, 270);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::CrossCursor);
    m_clock.start();
    m_fpsWindowStartMs = m_clock.elapsed();
}

void ViewfinderWidget::setFrame(const QImage &image) {
    m_frame = image;
    ++m_fpsCounter;
    const qint64 now = m_clock.elapsed();
    if (now - m_fpsWindowStartMs >= 1000) {
        m_currentFps = m_fpsCounter * 1000.0 / qMax<qint64>(1, now - m_fpsWindowStartMs);
        m_fpsCounter = 0;
        m_fpsWindowStartMs = now;
    }
    update();
}

void ViewfinderWidget::setCameraState(const CameraState &state) {
    if (state.recording && !m_wasRecording) {
        m_recStartMs = m_clock.elapsed();
    }
    m_wasRecording = state.recording;
    m_state = state;
    setCursor(m_state.isTouchAfAllowed() ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
}

void ViewfinderWidget::setShowGrid(bool enabled) {
    m_showGrid = enabled;
    update();
}

void ViewfinderWidget::setShowHud(bool enabled) {
    m_showHud = enabled;
    update();
}

void ViewfinderWidget::setShowHistogram(bool enabled) {
    m_showHistogram = enabled;
    update();
}

void ViewfinderWidget::setFocusPeaking(bool enabled) {
    m_focusPeaking = enabled;
    update();
}

void ViewfinderWidget::setTouchShutter(bool enabled) {
    m_touchShutter = enabled;
}

QRect ViewfinderWidget::computeImageRect() const {
    if (m_frame.isNull()) {
        return rect();
    }
    QSize scaled = m_frame.size();
    scaled.scale(size(), Qt::KeepAspectRatio);
    const int x = (width() - scaled.width()) / 2;
    const int y = (height() - scaled.height()) / 2;
    return QRect(x, y, scaled.width(), scaled.height());
}

void ViewfinderWidget::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || m_frame.isNull() || !m_state.isTouchAfAllowed()) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QRect r = computeImageRect();
    if (!r.contains(event->pos()) || r.width() <= 0 || r.height() <= 0) {
        return;
    }
    const double xn = qBound(0.0, static_cast<double>(event->pos().x() - r.left()) / r.width(), 1.0);
    const double yn = qBound(0.0, static_cast<double>(event->pos().y() - r.top()) / r.height(), 1.0);
    m_lastAfNorm = QPointF(xn, yn);
    m_afFlashUntilMs = m_clock.elapsed() + 1200;
    emit touchAfRequested(xn, yn, m_touchShutter);
    update();
}

QImage ViewfinderWidget::applyFocusPeaking(const QImage &src) const {
    QImage rgb = src.convertToFormat(QImage::Format_RGB32);
    QImage out = rgb.copy();
    const int w = rgb.width();
    const int h = rgb.height();
    constexpr int kThreshold = 75;

    for (int y = 1; y < h - 1; ++y) {
        const QRgb *prev = reinterpret_cast<const QRgb *>(rgb.constScanLine(y - 1));
        const QRgb *curr = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        const QRgb *next = reinterpret_cast<const QRgb *>(rgb.constScanLine(y + 1));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 1; x < w - 1; ++x) {
            const int gx = qGray(curr[x + 1]) - qGray(curr[x - 1]);
            const int gy = qGray(next[x]) - qGray(prev[x]);
            if (qAbs(gx) + qAbs(gy) > kThreshold) {
                dst[x] = qRgb(61, 174, 233); // Breeze cyan peaking highlight
            }
        }
    }
    return out;
}

void ViewfinderWidget::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor(14, 16, 18));

    if (m_frame.isNull()) {
        p.setPen(QColor(160, 168, 176));
        QFont f = font();
        f.setPointSize(f.pointSize() + 2);
        p.setFont(f);
        const QString msg = m_state.connected
                                ? tr("Waiting for Live View stream...")
                                : tr("Not connected to a Lumix camera\n"
                                     "Enter your camera's IP address (via Wi-Fi AP or local network) and click Connect");
        p.drawText(rect().adjusted(24, 24, -24, -24), Qt::AlignCenter | Qt::TextWordWrap, msg);
        return;
    }

    const QRect imgRect = computeImageRect();
    const QImage toDraw = m_focusPeaking ? applyFocusPeaking(m_frame) : m_frame;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(imgRect, toDraw);

    if (m_showGrid) {
        drawGrid(p, imgRect);
    }

    // Touch AF target box
    if (m_lastAfNorm.x() >= 0.0 && m_clock.elapsed() < m_afFlashUntilMs) {
        const int ax = imgRect.left() + static_cast<int>(m_lastAfNorm.x() * imgRect.width());
        const int ay = imgRect.top() + static_cast<int>(m_lastAfNorm.y() * imgRect.height());
        const int half = qMax(18, qMin(imgRect.width(), imgRect.height()) / 14);
        p.setPen(QPen(QColor(46, 204, 113), 2));
        p.drawRect(ax - half, ay - half, half * 2, half * 2);
    }

    if (m_showHistogram) {
        drawHistogram(p, imgRect);
    }
    if (m_showHud) {
        drawHud(p, imgRect);
    }
}

void ViewfinderWidget::drawGrid(QPainter &p, const QRect &imgRect) const {
    p.save();
    p.setPen(QPen(QColor(255, 255, 255, 64), 1));
    for (int i = 1; i <= 2; ++i) {
        const int x = imgRect.left() + imgRect.width() * i / 3;
        const int y = imgRect.top() + imgRect.height() * i / 3;
        p.drawLine(x, imgRect.top(), x, imgRect.bottom());
        p.drawLine(imgRect.left(), y, imgRect.right(), y);
    }
    // Subtle center crosshair
    const int cx = imgRect.center().x();
    const int cy = imgRect.center().y();
    p.drawLine(cx - 8, cy, cx + 8, cy);
    p.drawLine(cx, cy - 8, cx, cy + 8);
    p.restore();
}

void ViewfinderWidget::drawHistogram(QPainter &p, const QRect &imgRect) const {
    if (m_frame.isNull() || imgRect.width() < 240 || imgRect.height() < 160) {
        return;
    }
    QImage sample = m_frame.scaled(160, 90, Qt::IgnoreAspectRatio, Qt::FastTransformation)
                        .convertToFormat(QImage::Format_RGB32);
    std::array<int, 64> bins{};
    int maxBin = 1;
    for (int y = 0; y < sample.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(sample.constScanLine(y));
        for (int x = 0; x < sample.width(); ++x) {
            const int luma = qGray(row[x]);
            const int b = qBound(0, luma >> 2, 63);
            if (++bins[b] > maxBin) {
                maxBin = bins[b];
            }
        }
    }

    const int hw = 132;
    const int hh = 52;
    const QRect box(imgRect.right() - hw - 10, imgRect.bottom() - hh - 38, hw, hh);
    p.save();
    p.fillRect(box, QColor(12, 14, 16, 175));
    p.setPen(QColor(255, 255, 255, 60));
    p.drawRect(box);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(220, 232, 245, 195));
    for (int i = 0; i < 64; ++i) {
        const int barH = static_cast<int>((bins[i] * (hh - 6)) / maxBin);
        p.drawRect(box.left() + 2 + i * 2, box.bottom() - 2 - barH, 2, barH);
    }
    p.restore();
}

void ViewfinderWidget::drawHud(QPainter &p, const QRect &imgRect) const {
    p.save();
    const auto &s = m_state.settings;

    // Top telemetry strip
    const QRect topBar(imgRect.left(), imgRect.top(), imgRect.width(), 28);
    p.fillRect(topBar, QColor(12, 14, 18, 175));

    QFont f = font();
    f.setPointSize(qMax(9, f.pointSize()));
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor(238, 242, 246));

    const QString leftInfo = QStringLiteral("  %1  |  %2  |  AF: %3  |  %4  |  %5")
                                 .arg(m_state.recModeName.isEmpty() ? m_state.mode.toUpper() : m_state.recModeName)
                                 .arg(s.value(QStringLiteral("focusmode"), QStringLiteral("--")).toUpper())
                                 .arg(s.value(QStringLiteral("afmode"), QStringLiteral("--")))
                                 .arg(s.value(QStringLiteral("quality"), QStringLiteral("--")).toUpper())
                                 .arg(s.value(QStringLiteral("aspectratio"), QStringLiteral("--")));
    p.drawText(topBar, Qt::AlignVCenter | Qt::AlignLeft, leftInfo);

    QString rightInfo = QStringLiteral("BATT %1  |  REM %2  |  %3 fps  ")
                            .arg(m_state.battery.isEmpty() ? QStringLiteral("--") : m_state.battery)
                            .arg(m_state.remainCapacity.isEmpty() ? QStringLiteral("--") : m_state.remainCapacity)
                            .arg(QString::number(m_currentFps, 'f', 1));
    if (m_state.recording) {
        const qint64 elapsedSec = qMax<qint64>(0, (m_clock.elapsed() - m_recStartMs) / 1000);
        const QString recTime = QStringLiteral("%1:%2")
                                    .arg(elapsedSec / 60, 2, 10, QLatin1Char('0'))
                                    .arg(elapsedSec % 60, 2, 10, QLatin1Char('0'));
        rightInfo.prepend(QStringLiteral("● REC %1  |  ").arg(recTime));
        p.setPen(QColor(255, 110, 118));
    }
    p.drawText(topBar, Qt::AlignVCenter | Qt::AlignRight, rightInfo);

    // Bottom exposure strip (matches Panasonic Image App bottom bar)
    const QRect botBar(imgRect.left(), imgRect.bottom() - 28, imgRect.width(), 29);
    p.fillRect(botBar, QColor(12, 14, 18, 185));
    p.setPen(QColor(242, 245, 248));
    const QString focalRaw = s.value(QStringLiteral("focal"));
    const QString focalFmt = LumixProtocol::formatSettingValue(QStringLiteral("focal"), focalRaw);
    const QString focalDisp = m_state.disabledSettings.contains(QStringLiteral("focal"))
                                  ? (focalRaw.isEmpty() ? QStringLiteral("F Auto") : QStringLiteral("%1 (Auto)").arg(focalFmt))
                                  : focalFmt;

    const QString shutterRaw = s.value(QStringLiteral("shtrspeed"));
    const QString shutterFmt = LumixProtocol::formatSettingValue(QStringLiteral("shtrspeed"), shutterRaw);
    const QString shutterDisp = m_state.disabledSettings.contains(QStringLiteral("shtrspeed"))
                                    ? (shutterRaw.isEmpty() ? QStringLiteral("SS Auto") : QStringLiteral("%1 (Auto)").arg(shutterFmt))
                                    : shutterFmt;

    const QString exposureLine = QStringLiteral("  %1    %2    ISO %3    %4    WB %5    %6")
                                     .arg(focalDisp)
                                     .arg(shutterDisp)
                                     .arg(s.value(QStringLiteral("iso"), QStringLiteral("--")))
                                     .arg(LumixProtocol::formatSettingValue(QStringLiteral("excomp"), s.value(QStringLiteral("excomp"), QStringLiteral("0"))))
                                     .arg(s.value(QStringLiteral("whitebalance"), QStringLiteral("--")))
                                     .arg(s.value(QStringLiteral("colormode"), QStringLiteral("--")));
    p.drawText(botBar, Qt::AlignVCenter | Qt::AlignLeft, exposureLine);

    if (m_touchShutter) {
        p.setPen(QColor(61, 174, 233));
        p.drawText(botBar.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("TOUCH SHUTTER ON"));
    }
    p.restore();
}

} // namespace lumix
