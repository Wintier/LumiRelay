#include "ControlPanelWidget.h"
#include "../core/LumixProtocol.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QVBoxLayout>

namespace lumix {

FocusSlider::FocusSlider(QWidget *parent)
    : QSlider(Qt::Horizontal, parent) {
    setRange(0, 1024);
    setValue(512);
    setMinimumHeight(40);
    setToolTip(tr("Manual Focus: drag to focus (∞ marks infinity; red zone is focus past infinity)"));
}

void FocusSlider::setInfinityRatio(double ratio) {
    const double clamped = qBound(0.55, ratio, 0.98);
    if (qAbs(clamped - m_infinityRatio) > 1e-4) {
        m_infinityRatio = clamped;
        update();
    }
}

int FocusSlider::infinityValue() const {
    return qRound(minimum() + m_infinityRatio * (maximum() - minimum()));
}

int FocusSlider::valueForMouseX(int x) const {
    QStyleOptionSlider opt;
    initStyleOption(&opt);
    const QRect groove = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, this);
    const QRect handle = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
    const int avail = qMax(1, groove.width() - handle.width());
    const int pos = qBound(0, x - groove.x() - handle.width() / 2, avail);
    return QStyle::sliderValueFromPosition(minimum(), maximum(), pos, avail);
}

void FocusSlider::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        m_draggingTrack = true;
        setSliderDown(true);
        const int val = valueForMouseX(event->pos().x());
        setSliderPosition(val);
        setValue(val);
        event->accept();
        return;
    }
    QSlider::mousePressEvent(event);
}

void FocusSlider::mouseMoveEvent(QMouseEvent *event) {
    if (m_draggingTrack) {
        const int val = valueForMouseX(event->pos().x());
        setSliderPosition(val);
        setValue(val);
        event->accept();
        return;
    }
    QSlider::mouseMoveEvent(event);
}

void FocusSlider::mouseReleaseEvent(QMouseEvent *event) {
    if (m_draggingTrack && event->button() == Qt::LeftButton) {
        m_draggingTrack = false;
        const int val = valueForMouseX(event->pos().x());
        setSliderPosition(val);
        setValue(val);
        setSliderDown(false);
        emit positionCommitted(val);
        event->accept();
        return;
    }
    QSlider::mouseReleaseEvent(event);
}

void FocusSlider::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const int yShift = 6;
    QStyleOptionSlider opt;
    initStyleOption(&opt);
    opt.rect.translate(0, yShift);

    // 1. Let KDE Breeze paint the exact native slider groove (matches Zoom slider identically)
    opt.subControls = QStyle::SC_SliderGroove;
    style()->drawComplexControl(QStyle::CC_Slider, &opt, &p, this);

    const QRect groove = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, this);
    const QRect handle = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
    const int avail = qMax(1, groove.width() - handle.width());

    const int infVal = infinityValue();
    const int infX = groove.x() + handle.width() / 2 +
                     QStyle::sliderPositionFromValue(minimum(), maximum(), infVal, avail);

    const int trackH = qBound(4, groove.height(), 6);
    const int trackY = groove.center().y() - trackH / 2;
    const int grooveRight = groove.right() - 1;

    // 2. Overlay the past-infinity red zone on top of Breeze's native groove
    const QColor pastInfRed = isEnabled() ? QColor(218, 68, 83) : QColor(170, 88, 96);
    if (infX < grooveRight) {
        p.setPen(Qt::NoPen);
        p.setBrush(pastInfRed);
        p.drawRoundedRect(QRect(infX, trackY, grooveRight - infX + 1, trackH), trackH / 2.0, trackH / 2.0);
    }

    // 3. Infinity tick mark & "∞" symbol
    const QColor tickColor = isEnabled() ? palette().color(QPalette::WindowText)
                                         : palette().color(QPalette::Disabled, QPalette::WindowText);
    p.setPen(QPen(tickColor, 1.5));
    p.drawLine(infX, trackY - 4, infX, trackY + trackH + 3);

    QFont f = font();
    f.setPointSizeF(qMax(8.5, f.pointSizeF() * 0.92));
    f.setBold(true);
    p.setFont(f);
    const QRect infLabelRect(infX - 12, 0, 24, qMax(14, trackY - 4));
    p.setPen(value() > infVal ? pastInfRed : tickColor);
    p.drawText(infLabelRect, Qt::AlignHCenter | Qt::AlignBottom, QStringLiteral("∞"));

    // 4. Let KDE Breeze paint the native slider handle on top
    opt.subControls = QStyle::SC_SliderHandle;
    style()->drawComplexControl(QStyle::CC_Slider, &opt, &p, this);
}

ControlPanelWidget::ControlPanelWidget(LumixClient *client, QWidget *parent)
    : QScrollArea(parent), m_client(client) {
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setMinimumWidth(290);

    auto *container = new QWidget(this);
    auto *root = new QVBoxLayout(container);
    root->setSpacing(10);

    // 1. Capture & Recording Group
    auto *capBox = new QGroupBox(tr("Shutter && Recording"), container);
    auto *capLayout = new QVBoxLayout(capBox);

    auto *btnRow = new QHBoxLayout();
    m_afBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("zoom-fit-best")), tr("AF"), capBox);
    m_shutterBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("camera-photo")), tr("Shutter"), capBox);
    m_shutterBtn->setDefault(true);
    m_recBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("media-record")), tr("REC"), capBox);
    m_recBtn->setCheckable(true);

    btnRow->addWidget(m_afBtn);
    btnRow->addWidget(m_shutterBtn, 2);
    btnRow->addWidget(m_recBtn);
    capLayout->addLayout(btnRow);

    m_touchShutterCheck = new QCheckBox(tr("Touch Shutter (click to focus && shoot)"), capBox);
    m_touchShutterCheck->setToolTip(tr("Click anywhere in the viewfinder to focus and immediately take a photo"));
    capLayout->addWidget(m_touchShutterCheck);
    root->addWidget(capBox);

    connect(m_afBtn, &QPushButton::clicked, this, [this]() {
        if (m_client) m_client->halfPressAf();
    });
    connect(m_shutterBtn, &QPushButton::clicked, this, [this]() {
        if (m_client) m_client->capturePhoto();
    });
    connect(m_recBtn, &QPushButton::clicked, this, [this](bool checked) {
        if (m_client) m_client->setVideoRecording(checked);
    });
    connect(m_touchShutterCheck, &QCheckBox::toggled, this, &ControlPanelWidget::touchShutterToggled);

    // 2. Exposure Settings Group
    auto *expBox = new QGroupBox(tr("Exposure"), container);
    auto *expForm = new QFormLayout(expBox);
    addSettingRow(expForm, tr("Aperture (F):"), QStringLiteral("focal"));
    addSettingRow(expForm, tr("Shutter Speed:"), QStringLiteral("shtrspeed"));
    addSettingRow(expForm, tr("ISO Sensitivity:"), QStringLiteral("iso"));
    addSettingRow(expForm, tr("Exposure Comp:"), QStringLiteral("excomp"));
    addSettingRow(expForm, tr("White Balance:"), QStringLiteral("whitebalance"));
    addSettingRow(expForm, tr("Metering:"), QStringLiteral("lightmetering"));
    root->addWidget(expBox);

    // 3. Focus, Drive & Image Quality Group
    auto *imgBox = new QGroupBox(tr("Focus, Quality && Video"), container);
    auto *imgForm = new QFormLayout(imgBox);
    m_focusModeLabel = new QLabel(tr("-- (set on camera body)"), imgBox);
    m_focusModeLabel->setEnabled(false);
    imgForm->addRow(tr("Focus Mode:"), m_focusModeLabel);
    addSettingRow(imgForm, tr("AF Area Mode:"), QStringLiteral("afmode"));
    addSettingRow(imgForm, tr("Drive Mode:"), QStringLiteral("drivemode"));
    addSettingRow(imgForm, tr("Photo Style:"), QStringLiteral("colormode"));
    addSettingRow(imgForm, tr("Quality:"), QStringLiteral("quality"));
    addSettingRow(imgForm, tr("Aspect Ratio:"), QStringLiteral("aspectratio"));
    addSettingRow(imgForm, tr("Video Format:"), QStringLiteral("videoformat"));
    addSettingRow(imgForm, tr("Video Quality:"), QStringLiteral("videoquality"));
    addSettingRow(imgForm, tr("Live View:"), QStringLiteral("liveviewsize"));
    root->addWidget(imgBox);

    // 4. Lens: Manual Focus & Power Zoom (sliders + press-and-hold fine control)
    auto *lensBox = new QGroupBox(tr("Lens (Manual Focus && Power Zoom)"), container);
    auto *lensLayout = new QVBoxLayout(lensBox);

    m_mfRepeatTimer.setInterval(260);
    connect(&m_mfRepeatTimer, &QTimer::timeout, this, [this]() {
        if (m_client && !m_activeMfDir.isEmpty()) {
            m_client->stepFocus(m_activeMfDir);
        }
    });

    // Focus header + slider with infinity mark & red past-infinity zone (greyed out in AF mode)
    m_focusSection = new QWidget(lensBox);
    auto *focusLayout = new QVBoxLayout(m_focusSection);
    focusLayout->setContentsMargins(0, 0, 0, 0);

    auto *focusHdr = new QHBoxLayout();
    focusHdr->addWidget(new QLabel(tr("Focus:"), m_focusSection));
    m_focusValLabel = new QLabel(tr("50%"), m_focusSection);
    focusHdr->addWidget(m_focusValLabel, 1);
    m_focusInfBtn = new QPushButton(QStringLiteral("∞"), m_focusSection);
    m_focusInfBtn->setMaximumWidth(32);
    m_focusInfBtn->setToolTip(tr("Move focus to infinity (∞)"));
    focusHdr->addWidget(m_focusInfBtn);
    focusLayout->addLayout(focusHdr);

    auto *focusSliderRow = new QHBoxLayout();
    auto *nearLbl = new QLabel(tr("Near"), m_focusSection);
    nearLbl->setContentsMargins(0, 12, 0, 0);
    m_focusSlider = new FocusSlider(m_focusSection);
    auto *farLbl = new QLabel(tr("Far"), m_focusSection);
    farLbl->setContentsMargins(0, 12, 0, 0);
    focusSliderRow->addWidget(nearLbl);
    focusSliderRow->addWidget(m_focusSlider, 1);
    focusSliderRow->addWidget(farLbl);
    focusLayout->addLayout(focusSliderRow);

    connect(m_focusInfBtn, &QPushButton::clicked, this, [this]() {
        if (!m_focusSlider) return;
        const int infVal = m_focusSlider->infinityValue();
        m_focusSlider->setValue(infVal);
        updateFocusLabel(infVal, m_focusSlider->maximum(), m_focusSlider->infinityRatio());
        if (m_client) {
            m_client->setFocusPosition(infVal);
        }
    });
    connect(m_focusSlider, &QSlider::valueChanged, this, [this](int val) {
        updateFocusLabel(val, m_focusSlider->maximum(), m_focusSlider->infinityRatio());
        if (!m_syncing && m_client && m_client->isMockMode()) {
            m_client->setFocusPosition(val);
        }
    });
    connect(m_focusSlider, &FocusSlider::positionCommitted, this, [this](int val) {
        if (!m_syncing && m_client) {
            m_client->setFocusPosition(val);
        }
    });

    auto *mfRow = new QHBoxLayout();
    auto addMf = [&](const QString &label, const QString &dir) {
        auto *b = new QPushButton(label, m_focusSection);
        b->setToolTip(tr("Hold to focus continuously (requires physical AF/MF lever in MF on GH4)"));
        connect(b, &QPushButton::pressed, this, [this, dir]() {
            m_activeMfDir = dir;
            if (m_client) m_client->stepFocus(dir);
            m_mfRepeatTimer.start();
        });
        connect(b, &QPushButton::released, this, [this]() {
            m_mfRepeatTimer.stop();
            m_activeMfDir.clear();
        });
        mfRow->addWidget(b);
    };
    addMf(QStringLiteral("MF <<"), QStringLiteral("wide-fast"));
    addMf(QStringLiteral("MF <"), QStringLiteral("wide-normal"));
    addMf(QStringLiteral("MF >"), QStringLiteral("tele-normal"));
    addMf(QStringLiteral("MF >>"), QStringLiteral("tele-fast"));
    focusLayout->addLayout(mfRow);
    lensLayout->addWidget(m_focusSection);

    // Zoom header + slider + buttons (greyed out when attached lens lacks Power Zoom)
    m_zoomSection = new QWidget(lensBox);
    auto *zoomLayout = new QVBoxLayout(m_zoomSection);
    zoomLayout->setContentsMargins(0, 4, 0, 0);

    auto *zoomHdr = new QHBoxLayout();
    zoomHdr->addWidget(new QLabel(tr("Zoom:"), m_zoomSection));
    m_zoomValLabel = new QLabel(tr("14 mm"), m_zoomSection);
    zoomHdr->addWidget(m_zoomValLabel, 1);
    zoomLayout->addLayout(zoomHdr);

    auto *zoomSliderRow = new QHBoxLayout();
    m_zoomMinLabel = new QLabel(tr("14mm"), m_zoomSection);
    m_zoomSlider = new QSlider(Qt::Horizontal, m_zoomSection);
    m_zoomSlider->setRange(0, 100);
    m_zoomSlider->setValue(0);
    m_zoomSlider->setToolTip(tr("Power Zoom slider (for Power Zoom lenses or Simulator)"));
    m_zoomMaxLabel = new QLabel(tr("42mm"), m_zoomSection);
    zoomSliderRow->addWidget(m_zoomMinLabel);
    zoomSliderRow->addWidget(m_zoomSlider, 1);
    zoomSliderRow->addWidget(m_zoomMaxLabel);
    zoomLayout->addLayout(zoomSliderRow);

    connect(m_zoomSlider, &QSlider::valueChanged, this, [this](int val) {
        const double norm = val / 100.0;
        updateZoomLabel(norm);
        if (!m_syncing && m_client && m_client->isMockMode()) {
            m_client->setZoomNormalized(norm);
        }
    });
    connect(m_zoomSlider, &QSlider::sliderReleased, this, [this]() {
        if (!m_syncing && m_client) {
            m_client->setZoomNormalized(m_zoomSlider->value() / 100.0);
        }
    });

    auto *zoomRow = new QHBoxLayout();
    auto addZoom = [&](const QString &label, const QString &dir) {
        auto *b = new QPushButton(label, m_zoomSection);
        b->setToolTip(tr("Hold to zoom continuously; release to stop (Power Zoom lenses)"));
        connect(b, &QPushButton::pressed, this, [this, dir]() {
            if (m_client) m_client->stepZoom(dir);
        });
        connect(b, &QPushButton::released, this, [this]() {
            if (m_client) m_client->stepZoom(QStringLiteral("zoomstop"));
        });
        zoomRow->addWidget(b);
    };
    addZoom(QStringLiteral("W <<"), QStringLiteral("wide-fast"));
    addZoom(QStringLiteral("W <"), QStringLiteral("wide-normal"));
    addZoom(QStringLiteral("T >"), QStringLiteral("tele-normal"));
    addZoom(QStringLiteral("T >>"), QStringLiteral("tele-fast"));
    zoomLayout->addLayout(zoomRow);
    lensLayout->addWidget(m_zoomSection);
    root->addWidget(lensBox);

    // 5. Intervalometer
    auto *intBox = new QGroupBox(tr("Intervalometer / Timelapse"), container);
    auto *intForm = new QFormLayout(intBox);
    m_intervalSecSpin = new QSpinBox(intBox);
    m_intervalSecSpin->setRange(1, 3600);
    m_intervalSecSpin->setValue(5);
    m_intervalSecSpin->setSuffix(tr(" s"));

    m_intervalShotsSpin = new QSpinBox(intBox);
    m_intervalShotsSpin->setRange(1, 9999);
    m_intervalShotsSpin->setValue(20);

    m_intervalBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("chronometer")), tr("Start Intervalometer"), intBox);
    intForm->addRow(tr("Interval:"), m_intervalSecSpin);
    intForm->addRow(tr("Shots:"), m_intervalShotsSpin);
    intForm->addRow(m_intervalBtn);
    root->addWidget(intBox);

    connect(m_intervalBtn, &QPushButton::clicked, this, &ControlPanelWidget::toggleIntervalometer);
    connect(&m_intervalTimer, &QTimer::timeout, this, &ControlPanelWidget::onIntervalTick);

    root->addStretch(1);
    setWidget(container);
}

QComboBox *ControlPanelWidget::addSettingRow(QFormLayout *form, const QString &label, const QString &key) {
    auto *combo = new QComboBox();
    if (key == QLatin1String("focusmode")) {
        combo->setToolTip(tr("Note: On the GH4, switching to MF requires the physical AF/MF lever on the camera body."));
    }
    m_combos.insert(key, combo);
    form->addRow(label, combo);
    connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, key, combo](int idx) {
        if (m_syncing || idx < 0 || !m_client) {
            return;
        }
        const QString wireVal = combo->itemData(idx, Qt::UserRole).toString();
        m_client->setSetting(key, wireVal.isEmpty() ? combo->currentText() : wireVal);
    });
    return combo;
}

void ControlPanelWidget::updateFromState(const CameraState &state) {
    m_syncing = true;
    m_recBtn->setChecked(state.recording);
    m_recBtn->setText(state.recording ? tr("STOP REC") : tr("REC"));
    if (m_intervalTimer.isActive() && (!state.connected || state.mode != QLatin1String("rec"))) {
        m_intervalTimer.stop();
        m_intervalRemaining = 0;
        if (m_intervalBtn) {
            m_intervalBtn->setText(tr("Start Intervalometer"));
        }
    }

    if (m_focusModeLabel) {
        const QString fm = state.settings.value(QStringLiteral("focusmode"));
        m_focusModeLabel->setText(fm.isEmpty()
                                      ? tr("-- (set on camera body)")
                                      : tr("%1 (set on camera body)").arg(fm.toUpper()));
    }

    if (m_focusSlider) {
        m_mfAvailable = state.isManualFocusAllowed();
        if (m_focusSection) {
            m_focusSection->setEnabled(m_mfAvailable);
            m_focusSection->setToolTip(
                m_mfAvailable
                    ? QString()
                    : tr("Manual focus is only available when connected in MF mode (switch the camera's AF/MF lever to MF)"));
        }
        const int maxV = qMax(1, state.focusMax);
        if (m_focusSlider->maximum() != maxV) {
            m_focusSlider->setRange(0, maxV);
        }
        m_focusSlider->setInfinityRatio(state.focusInfinityRatio);
        if (!m_focusSlider->isSliderDown()) {
            m_focusSlider->setValue(qBound(0, state.focusPos, maxV));
            updateFocusLabel(m_focusSlider->value(), maxV, state.focusInfinityRatio);
        }
    }

    if (m_zoomSlider) {
        m_lensMinMm = state.lensMinMm;
        m_lensMaxMm = state.lensMaxMm;
        m_powerZoomSupported = state.isPowerZoomAllowed();
        if (m_zoomSection) {
            m_zoomSection->setEnabled(m_powerZoomSupported);
            m_zoomSection->setToolTip(
                m_powerZoomSupported
                    ? QString()
                    : tr("Attached lens does not support electronic Power Zoom"));
        }
        if (m_lensMinMm > 0 && m_lensMaxMm > m_lensMinMm) {
            m_zoomMinLabel->setText(QStringLiteral("%1mm").arg(m_lensMinMm));
            m_zoomMaxLabel->setText(QStringLiteral("%1mm").arg(m_lensMaxMm));
        } else {
            m_zoomMinLabel->setText(tr("W"));
            m_zoomMaxLabel->setText(tr("T"));
        }
        if (!m_zoomSlider->isSliderDown()) {
            m_zoomSlider->setValue(qBound(0, qRound(state.zoomNorm * 100.0), 100));
            updateZoomLabel(state.zoomNorm);
        }
    }

    for (auto it = m_combos.cbegin(); it != m_combos.cend(); ++it) {
        const QString &key = it.key();
        QComboBox *combo = it.value();
        const bool disabled = state.disabledSettings.contains(key);
        combo->setEnabled(!disabled);
        combo->setToolTip(disabled ? tr("Unavailable in the camera's current shooting mode") : QString());

        const QStringList opts = state.menuOptions.value(key);
        const QString curVal = state.settings.value(key);

        QStringList existingWire;
        for (int i = 0; i < combo->count(); ++i) {
            existingWire.append(combo->itemData(i, Qt::UserRole).toString());
        }
        if (existingWire != opts && !opts.isEmpty()) {
            combo->clear();
            for (const QString &wire : opts) {
                combo->addItem(LumixProtocol::formatSettingValue(key, wire), wire);
            }
        }
        if (!curVal.isEmpty()) {
            int idx = combo->findData(curVal, Qt::UserRole);
            if (idx == -1) {
                combo->addItem(LumixProtocol::formatSettingValue(key, curVal), curVal);
                idx = combo->count() - 1;
            }
            combo->setCurrentIndex(idx);
        }
    }
    m_syncing = false;
}

void ControlPanelWidget::updateFocusLabel(int pos, int maxVal, double infRatio) {
    if (!m_focusValLabel) return;
    if (!m_mfAvailable) {
        m_focusValLabel->setText(tr("AF mode (switch to MF)"));
        return;
    }
    const int infVal = qRound(infRatio * maxVal);
    const int tol = qMax(10, maxVal / 64);
    if (pos > infVal + tol) {
        m_focusValLabel->setText(QStringLiteral("<span style=\"color:#da4453;font-weight:bold;\">%1</span>")
                                     .arg(tr("Past ∞")));
    } else if (qAbs(pos - infVal) <= tol) {
        m_focusValLabel->setText(QStringLiteral("<b>∞</b>"));
    } else if (pos <= tol) {
        m_focusValLabel->setText(tr("Near"));
    } else {
        const int pct = qBound(0, qRound((pos * 100.0) / qMax(1, infVal)), 100);
        m_focusValLabel->setText(tr("%1% to ∞").arg(pct));
    }
}

void ControlPanelWidget::updateZoomLabel(double norm) {
    if (!m_zoomValLabel) return;
    if (!m_powerZoomSupported) {
        if (m_lensMinMm > 0 && m_lensMaxMm > m_lensMinMm) {
            m_zoomValLabel->setText(tr("%1–%2 mm (Manual Zoom)").arg(m_lensMinMm).arg(m_lensMaxMm));
        } else {
            m_zoomValLabel->setText(tr("Not supported by lens"));
        }
        return;
    }
    if (m_lensMinMm > 0 && m_lensMaxMm > m_lensMinMm) {
        const int mm = qRound(m_lensMinMm + qBound(0.0, norm, 1.0) * (m_lensMaxMm - m_lensMinMm));
        m_zoomValLabel->setText(tr("%1 mm").arg(mm));
    } else {
        m_zoomValLabel->setText(tr("%1%").arg(qRound(qBound(0.0, norm, 1.0) * 100.0)));
    }
}

void ControlPanelWidget::toggleIntervalometer() {
    if (m_intervalTimer.isActive()) {
        m_intervalTimer.stop();
        m_intervalRemaining = 0;
        m_intervalBtn->setText(tr("Start Intervalometer"));
        return;
    }
    m_intervalRemaining = m_intervalShotsSpin->value();
    m_intervalTimer.setInterval(m_intervalSecSpin->value() * 1000);
    m_intervalTimer.start();
    onIntervalTick();
}

void ControlPanelWidget::onIntervalTick() {
    if (m_intervalRemaining <= 0 || !m_client ||
        !m_client->state().connected || m_client->state().mode != QLatin1String("rec")) {
        m_intervalTimer.stop();
        m_intervalRemaining = 0;
        m_intervalBtn->setText(tr("Start Intervalometer"));
        return;
    }
    m_client->capturePhoto();
    --m_intervalRemaining;
    if (m_intervalRemaining <= 0) {
        m_intervalTimer.stop();
        m_intervalBtn->setText(tr("Start Intervalometer"));
    } else {
        m_intervalBtn->setText(tr("Stop (%1 left)").arg(m_intervalRemaining));
    }
}

} // namespace lumix
