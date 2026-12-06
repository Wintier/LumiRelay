#pragma once

#include "../core/CameraTypes.h"

#include <QElapsedTimer>
#include <QImage>
#include <QPointF>
#include <QRect>
#include <QWidget>

namespace lumix {

class ViewfinderWidget : public QWidget {
    Q_OBJECT
public:
    explicit ViewfinderWidget(QWidget *parent = nullptr);

    void setFrame(const QImage &image);
    void setCameraState(const CameraState &state);

    void setShowGrid(bool enabled);
    void setShowHud(bool enabled);
    void setShowHistogram(bool enabled);
    void setFocusPeaking(bool enabled);
    void setTouchShutter(bool enabled);

    bool showGrid() const { return m_showGrid; }
    bool showHud() const { return m_showHud; }
    bool showHistogram() const { return m_showHistogram; }
    bool focusPeaking() const { return m_focusPeaking; }
    bool touchShutter() const { return m_touchShutter; }

signals:
    void touchAfRequested(double xNorm, double yNorm, bool triggerShutter);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QRect computeImageRect() const;
    void drawHud(QPainter &p, const QRect &imgRect) const;
    void drawGrid(QPainter &p, const QRect &imgRect) const;
    void drawHistogram(QPainter &p, const QRect &imgRect) const;
    QImage applyFocusPeaking(const QImage &src) const;

    QImage m_frame;
    CameraState m_state;
    bool m_showGrid = true;
    bool m_showHud = true;
    bool m_showHistogram = true;
    bool m_focusPeaking = false;
    bool m_touchShutter = false;

    QPointF m_lastAfNorm{-1.0, -1.0};
    qint64 m_afFlashUntilMs = 0;

    QElapsedTimer m_clock;
    int m_fpsCounter = 0;
    qint64 m_fpsWindowStartMs = 0;
    double m_currentFps = 0.0;
    qint64 m_recStartMs = 0;
    bool m_wasRecording = false;
};

} // namespace lumix
