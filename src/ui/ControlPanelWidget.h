#pragma once

#include "../core/LumixClient.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QMap>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>

namespace lumix {

class FocusSlider : public QSlider {
    Q_OBJECT
public:
    explicit FocusSlider(QWidget *parent = nullptr);

    void setInfinityRatio(double ratio);
    double infinityRatio() const { return m_infinityRatio; }
    int infinityValue() const;

signals:
    void positionCommitted(int value);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    int valueForMouseX(int x) const;
    double m_infinityRatio = 0.875;
    bool m_draggingTrack = false;
};

class ControlPanelWidget : public QScrollArea {
    Q_OBJECT
public:
    explicit ControlPanelWidget(LumixClient *client, QWidget *parent = nullptr);

    void updateFromState(const CameraState &state);

signals:
    void touchShutterToggled(bool enabled);

private slots:
    void onIntervalTick();

private:
    QComboBox *addSettingRow(QFormLayout *form, const QString &label, const QString &key);
    void toggleIntervalometer();

    LumixClient *m_client = nullptr;
    QMap<QString, QComboBox *> m_combos;
    bool m_syncing = false;

    QPushButton *m_shutterBtn = nullptr;
    QPushButton *m_afBtn = nullptr;
    QPushButton *m_recBtn = nullptr;
    QCheckBox *m_touchShutterCheck = nullptr;
    QLabel *m_focusModeLabel = nullptr;

    // Intervalometer controls
    QSpinBox *m_intervalSecSpin = nullptr;
    QSpinBox *m_intervalShotsSpin = nullptr;
    QPushButton *m_intervalBtn = nullptr;
    QTimer m_intervalTimer;
    int m_intervalRemaining = 0;

    // Continuous press-and-hold manual focus repeat timer
    QTimer m_mfRepeatTimer;
    QString m_activeMfDir;

    // Focus & Zoom sliders
    QWidget *m_focusSection = nullptr;
    FocusSlider *m_focusSlider = nullptr;
    QLabel *m_focusValLabel = nullptr;
    QPushButton *m_focusInfBtn = nullptr;
    QWidget *m_zoomSection = nullptr;
    QSlider *m_zoomSlider = nullptr;
    QLabel *m_zoomMinLabel = nullptr;
    QLabel *m_zoomMaxLabel = nullptr;
    QLabel *m_zoomValLabel = nullptr;
    int m_lensMinMm = 14;
    int m_lensMaxMm = 42;
    bool m_mfAvailable = true;
    bool m_powerZoomSupported = true;

    void updateFocusLabel(int pos, int maxVal, double infRatio);
    void updateZoomLabel(double norm);
};

} // namespace lumix
