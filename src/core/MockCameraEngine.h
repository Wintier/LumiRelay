#pragma once

#include "CameraTypes.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPair>
#include <QTimer>
#include <QVector>

namespace lumix {

class MockCameraEngine : public QObject {
    Q_OBJECT
public:
    explicit MockCameraEngine(QObject *parent = nullptr);

    void initializeState(CameraState &state);
    void startStream(CameraState &state);
    void stopStream(CameraState &state);

    QString capturePhoto(CameraState &state);
    void setTouchAf(double xNorm, double yNorm);
    void stepFocus(CameraState &state, const QString &direction);
    void setFocusPosition(CameraState &state, int pos);
    void stepZoom(CameraState &state, const QString &direction);
    void setZoomNormalized(CameraState &state, double norm);

    QVector<MediaItem> listMedia(int start, int count) const;
    bool fetchMedia(const QString &url, QByteArray &outBytes, QString &outMime) const;

signals:
    void frameGenerated(const QByteArray &jpeg, const QImage &image);

private slots:
    void onTick();

private:
    void ensureMediaInitialized() const;
    QByteArray renderSamplePhoto(
        const QString &title,
        const QColor &skyColor,
        const QColor &accentColor,
        int width,
        int height) const;
    QImage renderLiveFrame(double seconds) const;

    QTimer m_timer;
    QElapsedTimer m_clock;
    CameraState *m_statePtr = nullptr;

    double m_afX = 0.5;
    double m_afY = 0.5;
    qint64 m_afFlashUntilMs = 0;
    qint64 m_shutterFlashUntilMs = 0;
    double m_zoom = 1.0;
    double m_focusPos = 0.5;

    mutable QVector<QPair<MediaItem, QByteArray>> m_media;
    mutable bool m_mediaInitialized = false;
};

} // namespace lumix
