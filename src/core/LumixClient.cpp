#include "LumixClient.h"
#include "LumixProtocol.h"

#include <QDateTime>
#include <QEventLoop>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <memory>

namespace lumix {

LumixClient::LumixClient(QObject *parent)
    : QObject(parent) {
    m_state.menuOptions = LumixProtocol::defaultGh4Options();
    m_keepAliveTimer.setInterval(5000);
    connect(&m_keepAliveTimer, &QTimer::timeout, this, &LumixClient::onKeepAliveTick);
    connect(&m_mock, &MockCameraEngine::frameGenerated, this, &LumixClient::onMockFrame);

    m_cgiPaceTimer.setSingleShot(true);
    connect(&m_cgiPaceTimer, &QTimer::timeout, this, [this]() {
        dispatchNextCgi();
    });

    m_focusSeekTimer.setSingleShot(true);
    connect(&m_focusSeekTimer, &QTimer::timeout, this, [this]() {
        continueFocusSeek();
    });

    m_zoomSeekStopTimer.setSingleShot(true);
    connect(&m_zoomSeekStopTimer, &QTimer::timeout, this, [this]() {
        if (!m_state.mockMode && m_state.connected) {
            stepZoom(QStringLiteral("zoomstop"));
        }
    });
}

LumixClient::~LumixClient() {
    m_destroying = true;
    disconnectFromCamera(false);
}

void LumixClient::resetSessionState() {
    const QString keepIp = m_state.cameraIp;
    const bool keepMock = m_state.mockMode;
    m_state = CameraState{};
    m_state.cameraIp = keepIp;
    m_state.mockMode = keepMock;
    m_state.menuOptions = LumixProtocol::defaultGh4Options();
    m_menuSchema = {};
    m_wireCmdTypes.clear();
    m_lastMinApertureApex = -1;
    m_lastMaxApertureApex = -1;
    m_lastMinShutterApex = 0;
    m_lastMaxShutterApex = 0;
    m_keepAliveCount = 0;
    m_consecutiveCgiErrors = 0;
}

void LumixClient::setMockMode(bool enabled) {
    if (m_state.mockMode == enabled) {
        return;
    }
    disconnectFromCamera(false);
    m_state.mockMode = enabled;
    if (enabled) {
        m_mock.initializeState(m_state);
        m_state.menuLoaded = true;
    } else {
        resetSessionState();
    }
    emitState();
}

void LumixClient::setCameraIp(const QString &ip) {
    const QString trimmed = ip.trimmed();
    if (!trimmed.isEmpty() && trimmed != m_state.cameraIp) {
        if (m_state.connected || m_state.streaming) {
            disconnectFromCamera(false);
        }
        m_state.cameraIp = trimmed;
        m_upnpControlUrl.clear();
        emitState();
    }
}

void LumixClient::connectToCamera(const QString &cameraIp) {
    if (!cameraIp.trimmed().isEmpty()) {
        setCameraIp(cameraIp);
    }

    if (m_state.connected || m_state.streaming) {
        disconnectFromCamera(false);
    }
    ++m_sessionGen;
    const quint64 gen = m_sessionGen;

    if (m_state.mockMode) {
        m_mock.initializeState(m_state);
        m_state.connected = true;
        m_state.menuLoaded = true;
        m_state.lastError.clear();
        emit statusMessage(QStringLiteral("Connected to Lumix Simulator"));
        emitState();
        startLiveView();
        return;
    }

    emit statusMessage(QStringLiteral("Connecting to Lumix camera at %1...").arg(m_state.cameraIp));
    camCgiGet(
        {
            {QStringLiteral("mode"), QStringLiteral("accctrl")},
            {QStringLiteral("type"), QStringLiteral("req_acc")},
            {QStringLiteral("value"), QStringLiteral("0")},
            {QStringLiteral("value2"), m_clientName},
        },
        [this, gen](bool ok, const QString &body, const QString &err) {
            if (gen != m_sessionGen) {
                return;
            }
            const QString res = LumixProtocol::parseCamCgiResult(body);
            // Older Lumix bodies (including GH4) return err_non_support for accctrl/req_acc;
            // newer bodies return "ok,MODEL,..." or "<result>ok</result>", or reject with err_reject/err_busy.
            const bool rejected = !res.isEmpty() &&
                                  res != QLatin1String("ok") &&
                                  res != QLatin1String("err_non_support");
            if (!ok || rejected) {
                m_state.connected = false;
                m_state.lastError = !ok ? err : res;
                emit errorOccurred(QStringLiteral("Camera handshake failed: %1").arg(m_state.lastError));
                emitState();
                return;
            }
            m_state.connected = true;
            m_state.menuLoaded = false;
            m_state.lastError.clear();
            m_state.mode = QStringLiteral("unknown");
            m_consecutiveCgiErrors = 0;
            m_keepAliveCount = 0;
            m_keepAliveTimer.start();
            emit statusMessage(QStringLiteral("Connected to Lumix camera (%1)").arg(m_state.cameraIp));
            emitState();

            // Sequence cleanly: recmode -> startstream first, then state & menu metadata
            // so we never hit GH4's embedded thttpd while it's still switching sensor modes.
            startLiveView();
            QTimer::singleShot(900, this, [this, gen]() {
                if (gen == m_sessionGen && m_state.connected && !m_state.mockMode) {
                    refreshState();
                    refreshMenu();
                }
            });
        },
        true);
}

void LumixClient::disconnectFromCamera(bool waitForStopStream) {
    ++m_sessionGen;
    m_keepAliveTimer.stop();
    m_cgiPaceTimer.stop();
    m_focusSeekTimer.stop();
    m_zoomSeekStopTimer.stop();
    m_focusSeekActive = false;
    ++m_focusSeekGen;
    ++m_browseGeneration;
    m_cgiHighQueue.clear();
    m_cgiNormalQueue.clear();
    if (m_activeCgiReply && m_activeCgiReply->isRunning()) {
        m_activeCgiReply->abort();
    }
    m_cgiInFlight = false;
    const bool wasStreamingReal = m_state.streaming && !m_state.mockMode && !m_state.cameraIp.isEmpty();
    if (m_state.streaming) {
        stopLiveView();
    }
    if (waitForStopStream && wasStreamingReal && !m_destroying) {
        // Wait briefly for stopstream HTTP request to finish cleanly so the GH4 stops
        // sending UDP packets instead of getting an ICMP Port Unreachable flood on exit.
        QEventLoop waitLoop;
        QTimer guard;
        guard.setSingleShot(true);
        connect(&guard, &QTimer::timeout, &waitLoop, &QEventLoop::quit);
        connect(this, &LumixClient::rawResponseReady, &waitLoop, [&waitLoop](const QString &url, const QString &) {
            if (url.contains(QLatin1String("stopstream"))) {
                waitLoop.quit();
            }
        });
        guard.start(900);
        waitLoop.exec();
    }
    resetSessionState();
    emitState();
}

void LumixClient::setMode(const QString &mode) {
    const QString target = (mode == QLatin1String("play")) ? QStringLiteral("play") : QStringLiteral("rec");
    if (target == QLatin1String("play") && m_state.streaming) {
        stopLiveView();
    }

    if (m_state.mockMode) {
        m_state.mode = target;
        m_state.camMode = target;
        emitState();
        return;
    }

    const QString cmd = (target == QLatin1String("play")) ? QStringLiteral("playmode") : QStringLiteral("recmode");
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("camcmd")}, {QStringLiteral("value"), cmd}},
        [this, target](bool ok, const QString &, const QString &err) {
            if (!ok) {
                emit errorOccurred(QStringLiteral("Failed to switch mode: %1").arg(err));
                return;
            }
            m_state.mode = target;
            m_state.camMode = target;
            emitState();
        },
        true);
}

void LumixClient::refreshState() {
    if (m_state.mockMode) {
        emitState();
        return;
    }
    camCgiGet({{QStringLiteral("mode"), QStringLiteral("getstate")}},
              [this](bool ok, const QString &body, const QString &err) {
                  if (!ok) {
                      m_state.lastError = err;
                      emitState();
                      return;
                  }
                  const auto parsed = LumixProtocol::parseGetStateXml(body);
                  m_state.rawState = parsed;
                  if (parsed.contains(QStringLiteral("batt"))) {
                      m_state.battery = parsed.value(QStringLiteral("batt"));
                  }
                  if (parsed.contains(QStringLiteral("remaincapacity"))) {
                      m_state.remainCapacity = parsed.value(QStringLiteral("remaincapacity"));
                  }
                  if (parsed.contains(QStringLiteral("video_remaincapacity"))) {
                      m_state.videoRemainTime = parsed.value(QStringLiteral("video_remaincapacity"));
                  }
                  if (parsed.contains(QStringLiteral("sd_memory"))) {
                      m_state.sdMemory = parsed.value(QStringLiteral("sd_memory"));
                  }
                  if (parsed.contains(QStringLiteral("cammode"))) {
                      m_state.camMode = parsed.value(QStringLiteral("cammode"));
                      if (m_state.camMode == QLatin1String("rec") || m_state.camMode == QLatin1String("play")) {
                          m_state.mode = m_state.camMode;
                      }
                  }
                  m_state.recording = (parsed.value(QStringLiteral("rec")) == QLatin1String("on"));
                  m_state.lastError.clear();
                  emitState();
              });
}

void LumixClient::refreshMenu() {
    if (m_state.mockMode) {
        emitState();
        return;
    }

    // Fetch allmenu schema FIRST so we can join it with curmenu's flat enable="yes|no" list
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("getinfo")}, {QStringLiteral("type"), QStringLiteral("allmenu")}},
        [this](bool ok, const QString &body, const QString &) {
            if (ok) {
                m_menuSchema = LumixProtocol::parseAllMenuSchema(body);
                for (auto it = m_menuSchema.allOptionsByType.cbegin(); it != m_menuSchema.allOptionsByType.cend(); ++it) {
                    const QString uiKey = LumixProtocol::normalizeUiSettingKey(it.key());
                    m_wireCmdTypes.insert(uiKey, it.key());
                    // Aperture & shutter ranges come from lens info + live UDP telemetry, not static allmenu items
                    if (uiKey == QLatin1String("focal") || uiKey == QLatin1String("shtrspeed")) {
                        continue;
                    }
                    if (!it.value().isEmpty()) {
                        m_state.menuOptions.insert(uiKey, it.value());
                    }
                }
            }
            queryCurMenu();
        });

    // Query attached lens aperture & shutter range and live camera settings
    queryLensInfo();
    pollLiveTelemetry();
}

void LumixClient::queryCurMenu() {
    if (m_state.mockMode || !m_state.connected) {
        return;
    }
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("getinfo")}, {QStringLiteral("type"), QStringLiteral("curmenu")}},
        [this](bool ok, const QString &body, const QString &) {
            if (!ok) {
                return;
            }
            const ParsedMenu parsed = LumixProtocol::applyCurMenu(body, m_menuSchema);
            for (auto it = parsed.wireCmdTypes.cbegin(); it != parsed.wireCmdTypes.cend(); ++it) {
                m_wireCmdTypes.insert(it.key(), it.value());
            }
            for (auto it = parsed.settings.cbegin(); it != parsed.settings.cend(); ++it) {
                m_state.settings.insert(it.key(), it.value());
            }
            // Replace option lists with ONLY the currently enabled options from curmenu!
            // Skip focal & shtrspeed: their full APEX ranges are populated by lens info + UDP telemetry.
            for (auto it = parsed.options.cbegin(); it != parsed.options.cend(); ++it) {
                if (it.key() == QLatin1String("focal") || it.key() == QLatin1String("shtrspeed")) {
                    continue;
                }
                if (!it.value().isEmpty()) {
                    m_state.menuOptions.insert(it.key(), it.value());
                }
            }
            m_state.disabledSettings = parsed.disabledKeys;
            m_state.menuLoaded = true;
            if (!parsed.detectedRecMode.isEmpty()) {
                m_state.recModeName = parsed.detectedRecMode;
            }
            updateModeDisabledSettings();
            if (!m_state.isManualFocusAllowed() && m_focusSeekActive) {
                m_focusSeekTimer.stop();
                m_focusSeekActive = false;
                ++m_focusSeekGen;
            }
            emitState();
        });
}

void LumixClient::pollLiveTelemetry() {
    if (m_state.mockMode || !m_state.connected || m_state.mode != QLatin1String("rec")) {
        return;
    }
    // Keep polling very lightweight so GH4's tiny embedded thttpd server never runs out of slots:
    // While streaming, focal & shtrspeed are already updated live from the UDP header (zero HTTP cost!).
    queryCurMenu();
    if (!m_state.streaming) {
        if (!m_state.disabledSettings.contains(QStringLiteral("focal"))) {
            querySingleSetting(QStringLiteral("focal"));
        }
        if (!m_state.disabledSettings.contains(QStringLiteral("shtrspeed"))) {
            querySingleSetting(QStringLiteral("shtrspeed"));
        }
    }
}

void LumixClient::updateModeDisabledSettings() {
    // Derive mode-based disables from recmodeName / rawState if curmenu didn't mark them
    const QString modeStr = m_state.rawState.value(QStringLiteral("rec_mode"),
                            m_state.settings.value(QStringLiteral("recmode"), m_state.recModeName)).toLower();
    if (!modeStr.isEmpty()) {
        m_state.recModeName = modeStr.toUpper();
    }
    auto markDisabled = [this](const QString &k) {
        if (!m_state.disabledSettings.contains(k)) {
            m_state.disabledSettings.append(k);
        }
    };
    if (modeStr == QLatin1String("p") || modeStr == QLatin1String("program") ||
        modeStr == QLatin1String("ia") || modeStr == QLatin1String("ia_plus")) {
        markDisabled(QStringLiteral("focal"));
        markDisabled(QStringLiteral("shtrspeed"));
    } else if (modeStr == QLatin1String("a") || modeStr == QLatin1String("aperture")) {
        markDisabled(QStringLiteral("shtrspeed"));
    } else if (modeStr == QLatin1String("s") || modeStr == QLatin1String("shutter")) {
        markDisabled(QStringLiteral("focal"));
    } else if (modeStr == QLatin1String("m") || modeStr == QLatin1String("manual")) {
        markDisabled(QStringLiteral("excomp"));
    }
}

void LumixClient::queryLensInfo() {
    if (m_state.mockMode) {
        return;
    }
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("getinfo")}, {QStringLiteral("type"), QStringLiteral("lens")}},
        [this](bool ok, const QString &body, const QString &) {
            if (!ok) {
                return;
            }
            const LensInfo lens = LumixProtocol::parseLensInfoCsv(body);
            if (!lens.valid) {
                return;
            }
            const QStringList filteredF = LumixProtocol::buildApertureListForRange(
                lens.minApertureApex, lens.maxApertureApex);
            if (!filteredF.isEmpty()) {
                m_lastMinApertureApex = lens.minApertureApex;
                m_lastMaxApertureApex = lens.maxApertureApex;
                m_state.menuOptions.insert(QStringLiteral("focal"), filteredF);
            }
            if (lens.hasShutterRange) {
                const QStringList filteredS = LumixProtocol::buildShutterListForRange(
                    lens.minShutterApex, lens.maxShutterApex);
                if (filteredS.size() > 2) {
                    m_lastMinShutterApex = lens.minShutterApex;
                    m_lastMaxShutterApex = lens.maxShutterApex;
                    m_state.menuOptions.insert(QStringLiteral("shtrspeed"), filteredS);
                }
            }
            m_state.powerZoomSupported = lens.powerZoom;
            if (lens.minFocalMm > 0 && lens.maxFocalMm >= lens.minFocalMm) {
                m_state.lensMinMm = lens.minFocalMm;
                m_state.lensMaxMm = lens.maxFocalMm;
            }
            if (lens.hasFocusInfinityRatio) {
                m_state.focusInfinityRatio = lens.focusInfinityRatio;
            }
            emitState();
        });
}

void LumixClient::querySingleSetting(const QString &type) {
    const QString wireType = (type == QLatin1String("excomp"))
                                 ? QStringLiteral("exposure")
                                 : m_wireCmdTypes.value(type, type);
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("getsetting")}, {QStringLiteral("type"), wireType}},
        [this, type, wireType](bool ok, const QString &body, const QString &) {
            if (!ok || LumixProtocol::parseCamCgiResult(body) != QLatin1String("ok")) {
                return;
            }
            const auto vals = LumixProtocol::parseGetSettingXml(body);
            QString v = vals.value(wireType);
            if (v.isEmpty()) {
                v = vals.value(type);
            }
            if (v.isEmpty() && !vals.isEmpty()) {
                v = vals.cbegin().value();
            }
            if (!v.isEmpty() && m_state.settings.value(type) != v) {
                m_state.settings.insert(type, v);
                emitState();
            }
        });
}

void LumixClient::startLiveView(const QString &quality) {
    // Cancel any pending UPnP gallery browse so it cannot error after switching back
    ++m_browseGeneration;

    if (!quality.isEmpty()) {
        setSetting(QStringLiteral("liveviewsize"), quality);
    }

    if (m_state.mockMode) {
        m_state.mode = QStringLiteral("rec");
        m_mock.startStream(m_state);
        emitState();
        return;
    }

    if (m_state.mode != QLatin1String("rec")) {
        const quint64 gen = m_sessionGen;
        camCgiGet(
            {{QStringLiteral("mode"), QStringLiteral("camcmd")}, {QStringLiteral("value"), QStringLiteral("recmode")}},
            [this, gen](bool ok, const QString &, const QString &err) {
                if (gen != m_sessionGen || !m_state.connected) {
                    return;
                }
                if (!ok) {
                    emit errorOccurred(QStringLiteral("Failed to switch to recmode: %1").arg(err));
                    return;
                }
                m_state.mode = QStringLiteral("rec");
                m_state.camMode = QStringLiteral("rec");
                emitState();
                QTimer::singleShot(300, this, [this, gen]() {
                    if (gen == m_sessionGen && m_state.connected && !m_state.mockMode) {
                        startStreamNow();
                    }
                });
            },
            true);
        return;
    }

    startStreamNow();
}

void LumixClient::startStreamNow() {
    if (!m_state.connected || m_state.mockMode) {
        return;
    }
    if (!ensureUdpBound()) {
        return;
    }
    const quint64 gen = m_sessionGen;
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("startstream")},
         {QStringLiteral("value"), QString::number(m_udpPort)}},
        [this, gen](bool ok, const QString &body, const QString &err) {
            if (gen != m_sessionGen || !m_state.connected) {
                return;
            }
            const QString res = LumixProtocol::parseCamCgiResult(body);
            if (!ok || (!res.isEmpty() && res != QLatin1String("ok"))) {
                m_state.streaming = false;
                emit errorOccurred(QStringLiteral("startstream failed: %1").arg(!ok ? err : res));
                emitState();
                return;
            }
            m_state.streaming = true;
            emit statusMessage(QStringLiteral("Live view streaming on UDP port %1").arg(m_udpPort));
            emitState();
        },
        true);
}

void LumixClient::stopLiveView() {
    if (m_state.mockMode) {
        m_mock.stopStream(m_state);
        emitState();
        return;
    }

    if (m_state.streaming) {
        camCgiGet({{QStringLiteral("mode"), QStringLiteral("stopstream")}}, nullptr, true);
    }
    m_state.streaming = false;
    closeUdp();
    emitState();
}

void LumixClient::capturePhoto() {
    if (m_state.mockMode) {
        const QString title = m_mock.capturePhoto(m_state);
        emit statusMessage(QStringLiteral("Captured %1 (simulated)").arg(title));
        emitState();
        return;
    }
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("camcmd")}, {QStringLiteral("value"), QStringLiteral("capture")}},
        [this](bool ok, const QString &, const QString &err) {
            if (!ok) {
                emit errorOccurred(QStringLiteral("Capture failed: %1").arg(err));
            } else {
                emit statusMessage(QStringLiteral("Shutter released"));
                refreshState();
            }
        },
        true);
}

void LumixClient::halfPressAf() {
    if (m_state.mockMode) {
        m_mock.setTouchAf(0.5, 0.5);
        emit statusMessage(QStringLiteral("Center AF triggered (simulated)"));
        return;
    }
    if (!m_state.isTouchAfAllowed()) {
        return;
    }
    // On the GH4, center Touch AF reliably engages autofocus
    touchAf(0.5, 0.5);
    emit statusMessage(QStringLiteral("Autofocus triggered"));
}

void LumixClient::cancelCapture() {
    if (m_state.mockMode) {
        return;
    }
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("camcmd")}, {QStringLiteral("value"), QStringLiteral("capture_cancel")}},
        nullptr,
        true);
}

void LumixClient::setVideoRecording(bool start) {
    if (m_state.mockMode) {
        m_state.recording = start;
        emit statusMessage(start ? QStringLiteral("Video recording started (simulated)")
                                 : QStringLiteral("Video recording stopped (simulated)"));
        emitState();
        return;
    }
    const QString cmd = start ? QStringLiteral("video_recstart") : QStringLiteral("video_recstop");
    camCgiGet(
        {{QStringLiteral("mode"), QStringLiteral("camcmd")}, {QStringLiteral("value"), cmd}},
        [this, start](bool ok, const QString &, const QString &err) {
            if (!ok) {
                emit errorOccurred(QStringLiteral("Video command failed: %1").arg(err));
                emitState();
                return;
            }
            m_state.recording = start;
            emitState();
        },
        true);
}

void LumixClient::touchAf(double xNorm, double yNorm) {
    const int x = qBound(0, static_cast<int>(qRound(xNorm * 1000.0)), 1000);
    const int y = qBound(0, static_cast<int>(qRound(yNorm * 1000.0)), 1000);
    if (m_state.mockMode) {
        m_mock.setTouchAf(xNorm, yNorm);
        emit statusMessage(QStringLiteral("Touch AF (%1, %2)").arg(x).arg(y));
        return;
    }
    if (!m_state.isTouchAfAllowed()) {
        return;
    }
    camCgiGet({
        {QStringLiteral("mode"), QStringLiteral("camctrl")},
        {QStringLiteral("type"), QStringLiteral("touch")},
        {QStringLiteral("value"), QStringLiteral("%1/%2").arg(x).arg(y)},
        {QStringLiteral("value2"), QStringLiteral("on")},
    }, nullptr, true);
}

void LumixClient::stepFocus(const QString &direction) {
    m_focusSeekTimer.stop();
    m_focusSeekActive = false;
    ++m_focusSeekGen;
    if (m_state.mockMode) {
        m_mock.stepFocus(m_state, direction);
        emit statusMessage(QStringLiteral("Manual focus: %1").arg(direction));
        emitState();
        return;
    }
    if (!m_state.isManualFocusAllowed()) {
        emit statusMessage(QStringLiteral("Manual focus ignored (camera is not in MF mode)"));
        return;
    }
    camCgiGet({
        {QStringLiteral("mode"), QStringLiteral("camctrl")},
        {QStringLiteral("type"), QStringLiteral("focus")},
        {QStringLiteral("value"), direction},
    },
    [this, direction](bool ok, const QString &body, const QString &) {
        if (!ok) {
            return;
        }
        int cur = 0, maxV = 0;
        if (LumixProtocol::parseFocusStepCsv(body, cur, maxV)) {
            m_state.focusPos = cur;
            m_state.focusMax = maxV;
            m_state.focusPosKnown = true;
            emitState();
        } else if (body.trimmed().startsWith(QLatin1String("ok"), Qt::CaseInsensitive) ||
                   LumixProtocol::parseCamCgiResult(body) == QLatin1String("ok")) {
            int delta = 0;
            if (direction == QLatin1String("tele-fast")) delta = qMax(1, m_state.focusMax / 20);
            else if (direction == QLatin1String("tele-normal")) delta = qMax(1, m_state.focusMax / 64);
            else if (direction == QLatin1String("wide-normal")) delta = -qMax(1, m_state.focusMax / 64);
            else if (direction == QLatin1String("wide-fast")) delta = -qMax(1, m_state.focusMax / 20);
            if (delta != 0) {
                m_state.focusPos = qBound(0, m_state.focusPos + delta, m_state.focusMax);
                emitState();
            }
        }
    },
    true);
}

void LumixClient::setFocusPosition(int targetPos) {
    const int maxV = qMax(1, m_state.focusMax);
    const int clamped = qBound(0, targetPos, maxV);
    if (m_state.mockMode) {
        m_mock.setFocusPosition(m_state, clamped);
        emitState();
        return;
    }
    if (!m_state.isManualFocusAllowed()) {
        m_focusSeekTimer.stop();
        m_focusSeekActive = false;
        emit statusMessage(QStringLiteral("Manual focus ignored (camera is not in MF mode)"));
        return;
    }
    m_focusSeekTimer.stop();
    ++m_focusSeekGen;
    m_focusSeekTarget = clamped;
    m_focusSeekStepsLeft = 40;
    m_focusSeekLastPos = -1;
    m_focusSeekFineOnly = false;
    m_focusSeekActive = true;
    continueFocusSeek();
}

void LumixClient::continueFocusSeek() {
    if (!m_focusSeekActive || !m_state.isManualFocusAllowed() || m_state.mockMode) {
        m_focusSeekTimer.stop();
        m_focusSeekActive = false;
        return;
    }
    const int maxV = qMax(1, m_state.focusMax);
    const int tol = qMax(12, maxV / 64);
    const int diff = m_focusSeekTarget - m_state.focusPos;
    if (qAbs(diff) <= tol || m_focusSeekStepsLeft <= 0) {
        m_focusSeekActive = false;
        return;
    }
    --m_focusSeekStepsLeft;
    // Only use fast steps when well beyond one full fast-step jump (~215 on GH4)
    // so we never ping-pong back and forth across the target!
    const int fastThreshold = qMax(m_focusFastStep + 35, maxV / 4);
    const bool fast = !m_focusSeekFineOnly && (qAbs(diff) >= fastThreshold);
    const QString dir = (diff > 0)
                            ? (fast ? QStringLiteral("tele-fast") : QStringLiteral("tele-normal"))
                            : (fast ? QStringLiteral("wide-fast") : QStringLiteral("wide-normal"));
    const int prevPos = m_state.focusPos;
    const quint64 gen = m_focusSeekGen;

    camCgiGet({
        {QStringLiteral("mode"), QStringLiteral("camctrl")},
        {QStringLiteral("type"), QStringLiteral("focus")},
        {QStringLiteral("value"), dir},
    },
    [this, dir, prevPos, diff, fast, gen](bool ok, const QString &body, const QString &) {
        if (!ok || !m_focusSeekActive || gen != m_focusSeekGen) {
            if (gen == m_focusSeekGen) {
                m_focusSeekActive = false;
            }
            return;
        }
        int cur = 0, maxVal = 0;
        if (LumixProtocol::parseFocusStepCsv(body, cur, maxVal)) {
            const int stepDelta = qAbs(cur - prevPos);
            if (fast && stepDelta >= 40) {
                m_focusFastStep = stepDelta;
            }
            m_state.focusPos = cur;
            m_state.focusMax = maxVal;
            m_state.focusPosKnown = true;
            emitState();
            // Stop if we hit a physical lens stop (position didn't move)
            if (cur == prevPos && m_focusSeekLastPos == prevPos) {
                m_focusSeekActive = false;
                return;
            }
            const bool crossed = (diff > 0 && cur >= m_focusSeekTarget) ||
                                 (diff < 0 && cur <= m_focusSeekTarget);
            if (crossed) {
                if (!fast) {
                    // Normal step reached/crossed target -> done!
                    m_focusSeekActive = false;
                    return;
                }
                // Fast step crossed target -> lock to fine steps only so it can never ping-pong
                m_focusSeekFineOnly = true;
            }
            m_focusSeekLastPos = cur;
            // Pace consecutive lens motor steps (~160 ms) so GH4's embedded cam.cgi stays healthy
            m_focusSeekTimer.start(160);
        } else if (body.trimmed().startsWith(QLatin1String("ok"), Qt::CaseInsensitive) ||
                   LumixProtocol::parseCamCgiResult(body) == QLatin1String("ok")) {
            int delta = 0;
            if (dir == QLatin1String("tele-fast")) delta = qMax(1, m_state.focusMax / 5);
            else if (dir == QLatin1String("tele-normal")) delta = qMax(1, m_state.focusMax / 48);
            else if (dir == QLatin1String("wide-normal")) delta = -qMax(1, m_state.focusMax / 48);
            else if (dir == QLatin1String("wide-fast")) delta = -qMax(1, m_state.focusMax / 5);
            m_state.focusPos = qBound(0, m_state.focusPos + delta, m_state.focusMax);
            emitState();
            m_focusSeekTimer.start(160);
        } else {
            m_focusSeekActive = false;
        }
    },
    true);
}

void LumixClient::stepZoom(const QString &direction) {
    if (direction != QLatin1String("zoomstop")) {
        m_zoomSeekStopTimer.stop();
    }
    if (m_state.mockMode) {
        m_mock.stepZoom(m_state, direction);
        emit statusMessage(QStringLiteral("Power zoom: %1").arg(direction));
        emitState();
        return;
    }
    if (!m_state.isPowerZoomAllowed()) {
        m_zoomSeekStopTimer.stop();
        return;
    }
    camCgiGet({
        {QStringLiteral("mode"), QStringLiteral("camcmd")},
        {QStringLiteral("value"), direction},
    }, nullptr, true);
}

void LumixClient::setZoomNormalized(double normPos) {
    const double clamped = qBound(0.0, normPos, 1.0);
    if (m_state.mockMode) {
        m_mock.setZoomNormalized(m_state, clamped);
        emitState();
        return;
    }
    if (!m_state.isPowerZoomAllowed()) {
        m_zoomSeekStopTimer.stop();
        return;
    }
    const double delta = clamped - m_state.zoomNorm;
    if (qAbs(delta) < 0.02) {
        return;
    }
    const bool fast = qAbs(delta) > 0.25;
    const QString dir = (delta > 0.0)
                            ? (fast ? QStringLiteral("tele-fast") : QStringLiteral("tele-normal"))
                            : (fast ? QStringLiteral("wide-fast") : QStringLiteral("wide-normal"));
    m_state.zoomNorm = clamped;
    emitState();
    stepZoom(dir);
    const int durationMs = qBound(120, static_cast<int>(qAbs(delta) * (fast ? 1200.0 : 1800.0)), 1400);
    m_zoomSeekStopTimer.start(durationMs);
}

void LumixClient::setSetting(const QString &type, const QString &value) {
    if (m_state.mockMode) {
        m_state.settings.insert(type, value);
        emit statusMessage(QStringLiteral("Set %1 = %2").arg(type, LumixProtocol::formatSettingValue(type, value)));
        emitState();
        return;
    }
    if (!m_state.connected || m_state.mode != QLatin1String("rec") || m_state.disabledSettings.contains(type)) {
        return;
    }
    const QString wireType = m_wireCmdTypes.value(type, type);
    camCgiGet(
        {
            {QStringLiteral("mode"), QStringLiteral("setsetting")},
            {QStringLiteral("type"), wireType},
            {QStringLiteral("value"), value},
        },
        [this, type, value](bool ok, const QString &body, const QString &err) {
            if (!ok) {
                emit errorOccurred(QStringLiteral("Failed to set %1=%2: %3").arg(type, value, err));
                emitState();
                return;
            }
            const QString res = LumixProtocol::parseCamCgiResult(body);
            if (!res.isEmpty() && res != QLatin1String("ok")) {
                // On some GH4 modes/firmwares, exposure comp uses type=exposure instead of excomp
                if (type == QLatin1String("excomp")) {
                    camCgiGet(
                        {
                            {QStringLiteral("mode"), QStringLiteral("setsetting")},
                            {QStringLiteral("type"), QStringLiteral("exposure")},
                            {QStringLiteral("value"), value},
                        },
                        [this, value](bool ok2, const QString &body2, const QString &) {
                            const QString res2 = LumixProtocol::parseCamCgiResult(body2);
                            if (ok2 && (res2.isEmpty() || res2 == QLatin1String("ok"))) {
                                m_state.settings.insert(QStringLiteral("excomp"), value);
                                emit statusMessage(QStringLiteral("Set EV = %1").arg(LumixProtocol::formatExcompValue(value)));
                            } else {
                                emit errorOccurred(QStringLiteral("GH4 rejected exposure comp (%1) — unavailable in Manual (M) mode").arg(res2));
                            }
                            emitState();
                        });
                    return;
                }
                if (type == QLatin1String("focusmode")) {
                    emit errorOccurred(QStringLiteral("GH4 rejected focus mode (%1) — switch the physical AF/MF lever on the camera body").arg(res));
                } else {
                    emit errorOccurred(QStringLiteral("GH4 rejected %1=%2 (%3)").arg(type, value, res));
                }
                // Snap UI back to the camera's actual value
                querySingleSetting(type);
                emitState();
                return;
            }
            // Always re-read the camera's actual value so clamped apertures or
            // hardware-locked focus modes immediately reflect reality.
            const bool verifyWithCamera = (type == QLatin1String("focal") ||
                                           type == QLatin1String("shtrspeed") ||
                                           type == QLatin1String("excomp") ||
                                           type == QLatin1String("iso") ||
                                           type == QLatin1String("focusmode"));
            if (!verifyWithCamera) {
                m_state.settings.insert(type, value);
                emitState();
            } else {
                QTimer::singleShot(150, this, [this, type]() {
                    querySingleSetting(type);
                    emitState();
                });
            }
            emit statusMessage(QStringLiteral("Sent %1 = %2").arg(type, LumixProtocol::formatSettingValue(type, value)));
        },
        true);
}

void LumixClient::sendRawCommand(const QMap<QString, QString> &params) {
    if (m_state.mockMode) {
        QUrlQuery q;
        for (auto it = params.cbegin(); it != params.cend(); ++it) {
            q.addQueryItem(it.key(), it.value());
        }
        const QString url = QStringLiteral("http://%1/cam.cgi?%2").arg(m_state.cameraIp, q.toString());
        emit rawResponseReady(url, QStringLiteral("<camrply><result>ok</result><mock>true</mock></camrply>"));
        return;
    }
    camCgiGet(params);
}

void LumixClient::listMedia(int start, int maxItems) {
    if (m_state.mockMode) {
        QVector<MediaItem> all = m_mock.listMedia(start, maxItems);
        std::reverse(all.begin(), all.end());
        emit mediaListReady(all);
        return;
    }

    if (m_state.streaming) {
        stopLiveView();
    }

    // Properly wait for playmode switch + UPnP server settle before issuing Browse
    if (m_state.mode != QLatin1String("play")) {
        const quint64 gen = m_sessionGen;
        camCgiGet(
            {{QStringLiteral("mode"), QStringLiteral("camcmd")}, {QStringLiteral("value"), QStringLiteral("playmode")}},
            [this, maxItems, gen](bool ok, const QString &, const QString &err) {
                if (gen != m_sessionGen || !m_state.connected) {
                    return;
                }
                if (!ok) {
                    emit errorOccurred(QStringLiteral("Failed to switch to playmode: %1").arg(err));
                    emit mediaListReady({});
                    return;
                }
                m_state.mode = QStringLiteral("play");
                m_state.camMode = QStringLiteral("play");
                emitState();
                QTimer::singleShot(650, this, [this, maxItems, gen]() {
                    if (gen == m_sessionGen && m_state.connected && !m_state.mockMode) {
                        startUpnpBrowseAll(maxItems);
                    }
                });
            },
            true);
        return;
    }

    startUpnpBrowseAll(maxItems);
}

void LumixClient::listMediaPage(int pageIndex, int pageSize) {
    pageIndex = qMax(0, pageIndex);
    pageSize = qBound(1, pageSize, 200);

    if (m_state.mockMode) {
        QVector<MediaItem> all = m_mock.listMedia(0, 5000);
        std::reverse(all.begin(), all.end());
        const int total = all.size();
        const int startIdx = pageIndex * pageSize;
        const int endIdx = qMin(total, startIdx + pageSize);
        QVector<MediaItem> slice;
        for (int i = startIdx; i < endIdx; ++i) {
            slice.append(all[i]);
        }
        emit mediaPageReady(slice, pageIndex, pageSize, total);
        return;
    }

    if (m_state.streaming) {
        stopLiveView();
    }

    if (m_state.mode != QLatin1String("play")) {
        const quint64 gen = m_sessionGen;
        camCgiGet(
            {{QStringLiteral("mode"), QStringLiteral("camcmd")}, {QStringLiteral("value"), QStringLiteral("playmode")}},
            [this, pageIndex, pageSize, gen](bool ok, const QString &, const QString &err) {
                if (gen != m_sessionGen || !m_state.connected) {
                    return;
                }
                if (!ok) {
                    emit errorOccurred(QStringLiteral("Failed to switch to playmode: %1").arg(err));
                    emit mediaPageReady({}, pageIndex, pageSize, 0);
                    return;
                }
                m_state.mode = QStringLiteral("play");
                m_state.camMode = QStringLiteral("play");
                emitState();
                QTimer::singleShot(650, this, [this, pageIndex, pageSize, gen]() {
                    if (gen == m_sessionGen && m_state.connected && !m_state.mockMode) {
                        startUpnpBrowseNewestPage(pageIndex, pageSize);
                    }
                });
            },
            true);
        return;
    }

    startUpnpBrowseNewestPage(pageIndex, pageSize);
}

void LumixClient::startUpnpBrowseAll(int maxItems) {
    ++m_browseGeneration;
    m_browseAccumulated.clear();
    const QString ctrlUrl = m_upnpControlUrl.isEmpty()
                                ? QStringLiteral("http://%1:60606/Server0/CDS_control").arg(m_state.cameraIp)
                                : m_upnpControlUrl;
    sendUpnpBrowseRange(ctrlUrl, m_upnpServiceType, 0, maxItems, false, 0, maxItems, 0, true, 2);
}

void LumixClient::startUpnpBrowseNewestPage(int pageIndex, int pageSize) {
    ++m_browseGeneration;
    m_browseAccumulated.clear();
    const int gen = m_browseGeneration;
    const QString ctrlUrl = m_upnpControlUrl.isEmpty()
                                ? QStringLiteral("http://%1:60606/Server0/CDS_control").arg(m_state.cameraIp)
                                : m_upnpControlUrl;

    // 1. Lightweight 1-item probe to learn TotalMatches without scanning the whole SD card
    auto sendProbe = std::make_shared<std::function<void(const QString &, bool, int)>>();
    *sendProbe = [this, ctrlUrl, pageIndex, pageSize, gen, sendProbe](
                     const QString &serviceType, bool allowFallback, int retriesLeft) {
        QNetworkRequest req{QUrl(ctrlUrl)};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("text/xml; charset=\"utf-8\""));
        req.setRawHeader("SOAPAction", QStringLiteral("\"%1#Browse\"").arg(serviceType).toUtf8());
        req.setRawHeader("Connection", "close");

        const QByteArray payload = LumixProtocol::buildBrowseSoapBody(serviceType, QStringLiteral("0"), 0, 1);
        QNetworkReply *reply = m_nam.post(req, payload);
        QTimer::singleShot(8000, reply, [reply]() {
            if (reply->isRunning()) reply->abort();
        });

        connect(reply, &QNetworkReply::finished, this,
                [this, reply, ctrlUrl, serviceType, pageIndex, pageSize, allowFallback, retriesLeft, gen, sendProbe]() {
                    const QByteArray raw = reply->readAll();
                    const auto err = reply->error();
                    const QString errStr = reply->errorString();
                    reply->deleteLater();

                    if (gen != m_browseGeneration) {
                        return;
                    }
                    if (err != QNetworkReply::NoError) {
                        if (allowFallback) {
                            const QString alt = serviceType.endsWith(QLatin1String(":1"))
                                                    ? QStringLiteral("urn:schemas-upnp-org:service:ContentDirectory:2")
                                                    : QStringLiteral("urn:schemas-upnp-org:service:ContentDirectory:1");
                            (*sendProbe)(alt, false, retriesLeft);
                            return;
                        }
                        if (retriesLeft > 0) {
                            QTimer::singleShot(700, this, [this, serviceType, retriesLeft, gen, sendProbe]() {
                                if (gen == m_browseGeneration) {
                                    (*sendProbe)(serviceType, true, retriesLeft - 1);
                                }
                            });
                            return;
                        }
                        emit errorOccurred(QStringLiteral("UPnP Browse probe failed: %1").arg(errStr));
                        emit mediaPageReady({}, pageIndex, pageSize, 0);
                        return;
                    }

                    m_upnpControlUrl = ctrlUrl;
                    m_upnpServiceType = serviceType;

                    const UpnpBrowsePage probe = LumixProtocol::parseBrowseResponseSoap(QString::fromUtf8(raw));
                    const int total = probe.totalMatches;
                    if (total <= 0) {
                        emit mediaPageReady({}, pageIndex, pageSize, 0);
                        return;
                    }

                    // Panasonic UPnP Browse is oldest-first [0 .. total-1].
                    // Map newest-first pageIndex to the exact oldest-first UPnP slice.
                    const int endExclusive = qMax(0, total - pageIndex * pageSize);
                    const int startIdx = qMax(0, endExclusive - pageSize);
                    if (endExclusive <= startIdx) {
                        emit mediaPageReady({}, pageIndex, pageSize, total);
                        return;
                    }

                    sendUpnpBrowseRange(ctrlUrl, serviceType, startIdx, endExclusive,
                                        true, pageIndex, pageSize, total, false, 2);
                });
    };

    (*sendProbe)(m_upnpServiceType, true, 2);
}

void LumixClient::sendUpnpBrowseRange(
    const QString &controlUrl,
    const QString &serviceType,
    int startIndex,
    int endExclusive,
    bool isPaged,
    int pageIndex,
    int pageSize,
    int knownTotal,
    bool allowServiceFallback,
    int retriesLeft) {
    const int gen = m_browseGeneration;
    // GH4 natively returns up to 15 items per UPnP Browse page
    constexpr int kUpnpChunkSize = 15;
    const int reqCount = qMin(kUpnpChunkSize, qMax(1, endExclusive - startIndex));

    QNetworkRequest req{QUrl(controlUrl)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("text/xml; charset=\"utf-8\""));
    req.setRawHeader("SOAPAction", QStringLiteral("\"%1#Browse\"").arg(serviceType).toUtf8());
    req.setRawHeader("Connection", "close");

    const QByteArray payload = LumixProtocol::buildBrowseSoapBody(serviceType, QStringLiteral("0"), startIndex, reqCount);
    QNetworkReply *reply = m_nam.post(req, payload);

    QTimer::singleShot(8000, reply, [reply]() {
        if (reply->isRunning()) {
            reply->abort();
        }
    });

    connect(reply, &QNetworkReply::finished, this,
            [this, reply, controlUrl, serviceType, startIndex, endExclusive, isPaged, pageIndex, pageSize, knownTotal, allowServiceFallback, retriesLeft, gen]() {
                const QByteArray raw = reply->readAll();
                const auto err = reply->error();
                const QString errStr = reply->errorString();
                reply->deleteLater();

                if (gen != m_browseGeneration) {
                    return; // Superseded by a newer refresh
                }

                if (err != QNetworkReply::NoError) {
                    if (allowServiceFallback) {
                        const QString alt = serviceType.endsWith(QLatin1String(":1"))
                                                ? QStringLiteral("urn:schemas-upnp-org:service:ContentDirectory:2")
                                                : QStringLiteral("urn:schemas-upnp-org:service:ContentDirectory:1");
                        sendUpnpBrowseRange(controlUrl, alt, startIndex, endExclusive,
                                            isPaged, pageIndex, pageSize, knownTotal, false, retriesLeft);
                        return;
                    }
                    if (retriesLeft > 0) {
                        QTimer::singleShot(700, this, [this, controlUrl, serviceType, startIndex, endExclusive, isPaged, pageIndex, pageSize, knownTotal, retriesLeft, gen]() {
                            if (gen == m_browseGeneration) {
                                sendUpnpBrowseRange(controlUrl, serviceType, startIndex, endExclusive,
                                                    isPaged, pageIndex, pageSize, knownTotal, true, retriesLeft - 1);
                            }
                        });
                        return;
                    }
                    emit errorOccurred(QStringLiteral("UPnP Browse failed: %1").arg(errStr));
                    QVector<MediaItem> out = m_browseAccumulated;
                    std::reverse(out.begin(), out.end());
                    if (isPaged) {
                        emit mediaPageReady(out, pageIndex, pageSize, knownTotal);
                    } else {
                        emit mediaListReady(out);
                    }
                    return;
                }

                m_upnpControlUrl = controlUrl;
                m_upnpServiceType = serviceType;

                const UpnpBrowsePage page = LumixProtocol::parseBrowseResponseSoap(QString::fromUtf8(raw));
                const int total = page.totalMatches > 0 ? page.totalMatches : knownTotal;
                const int effectiveEnd = isPaged ? qMin(endExclusive, total) : qMin(endExclusive, total);
                for (const auto &it : page.items) {
                    m_browseAccumulated.append(it);
                }
                emit mediaListProgress(m_browseAccumulated.size(), isPaged ? pageSize : total);

                const int nextStart = startIndex + page.numberReturned;
                if (page.numberReturned > 0 && nextStart < effectiveEnd) {
                    sendUpnpBrowseRange(controlUrl, serviceType, nextStart, effectiveEnd,
                                        isPaged, pageIndex, pageSize, total, false, 1);
                } else {
                    // Reverse oldest-first UPnP items so index 0 is always the NEWEST photo/video
                    QVector<MediaItem> newestFirst = m_browseAccumulated;
                    std::reverse(newestFirst.begin(), newestFirst.end());
                    if (isPaged) {
                        emit mediaPageReady(newestFirst, pageIndex, pageSize, total);
                    } else {
                        emit mediaListReady(newestFirst);
                    }
                }
            });
}

bool LumixClient::isAllowedMediaUrl(const QUrl &parsed) const {
    if (!parsed.isValid()) {
        return false;
    }
    if (parsed.scheme().compare(QLatin1String("http"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    if (m_state.cameraIp.isEmpty() || parsed.host().compare(m_state.cameraIp, Qt::CaseInsensitive) != 0) {
        return false;
    }
    return true;
}

QNetworkReply *LumixClient::openMediaStream(const QString &url, QString *errorOut) {
    const QUrl parsed(url);
    if (!isAllowedMediaUrl(parsed)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Refusing non-camera media URL: %1").arg(parsed.host());
        }
        return nullptr;
    }
    QNetworkRequest req(parsed);
    req.setRawHeader("Connection", "close");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    req.setTransferTimeout(30000);
    return m_nam.get(req);
}

void LumixClient::fetchMedia(
    const QString &url,
    std::function<void(bool, const QByteArray &, const QString &, const QString &)> callback,
    std::function<void(qint64, qint64)> progressCallback) {
    if (m_state.mockMode) {
        QByteArray data;
        QString mime;
        if (m_mock.fetchMedia(url, data, mime)) {
            if (progressCallback) progressCallback(data.size(), data.size());
            callback(true, data, mime, {});
        } else {
            callback(false, {}, {}, QStringLiteral("Mock media not found: %1").arg(url));
        }
        return;
    }

    QString errMsg;
    QNetworkReply *reply = openMediaStream(url, &errMsg);
    if (!reply) {
        callback(false, {}, {}, errMsg);
        return;
    }
    if (progressCallback) {
        connect(reply, &QNetworkReply::downloadProgress, this,
                [reply, progressCallback](qint64 received, qint64 total) {
                    qint64 effectiveTotal = total;
                    if (effectiveTotal <= 0) {
                        effectiveTotal = reply->rawHeader("X-FILE_SIZE").trimmed().toLongLong();
                    }
                    progressCallback(received, effectiveTotal);
                });
    }
    connect(reply, &QNetworkReply::finished, this, [reply, callback]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray data = reply->readAll();
        const QString mime = reply->header(QNetworkRequest::ContentTypeHeader).toString();
        reply->deleteLater();
        if (err != QNetworkReply::NoError) {
            callback(false, {}, {}, errStr);
        } else {
            callback(true, data, mime.isEmpty() ? QStringLiteral("application/octet-stream") : mime, {});
        }
    });
}

void LumixClient::camCgiGet(
    const QMap<QString, QString> &params,
    std::function<void(bool, const QString &, const QString &)> callback,
    bool highPriority) {
    // Coalesce duplicate/rapid focus commands already waiting in the queue
    // so press-and-hold or rapid clicking can never pile up unbounded CGI bursts.
    const QString mode = params.value(QStringLiteral("mode"));
    const QString type = params.value(QStringLiteral("type"));
    if (mode == QLatin1String("camctrl") && type == QLatin1String("focus")) {
        auto dropQueuedFocus = [](QQueue<PendingCgi> &q) {
            for (int i = q.size() - 1; i >= 0; --i) {
                if (q[i].params.value(QStringLiteral("mode")) == QLatin1String("camctrl") &&
                    q[i].params.value(QStringLiteral("type")) == QLatin1String("focus")) {
                    q.removeAt(i);
                }
            }
        };
        dropQueuedFocus(m_cgiHighQueue);
        dropQueuedFocus(m_cgiNormalQueue);
    }

    PendingCgi item{params, std::move(callback), m_sessionGen};
    if (highPriority) {
        // Strict FIFO within high-priority commands so pairs like touchAf+capture,
        // stepZoom+zoomstop, and stopstream+playmode NEVER execute out of order.
        if (m_cgiHighQueue.size() >= 24) {
            if (item.callback) {
                item.callback(false, {}, QStringLiteral("Camera command queue full"));
            }
            return;
        }
        m_cgiHighQueue.enqueue(std::move(item));
    } else {
        if (m_cgiNormalQueue.size() >= 16) {
            if (item.callback) {
                item.callback(false, {}, QStringLiteral("Camera background queue busy"));
            }
            return;
        }
        m_cgiNormalQueue.enqueue(std::move(item));
    }
    if (!m_cgiInFlight && !m_cgiPaceTimer.isActive()) {
        dispatchNextCgi();
    }
}

void LumixClient::dispatchNextCgi() {
    if (m_cgiInFlight || !hasQueuedCgi()) {
        return;
    }
    m_cgiInFlight = true;
    const PendingCgi next = !m_cgiHighQueue.isEmpty()
                                ? m_cgiHighQueue.dequeue()
                                : m_cgiNormalQueue.dequeue();

    QUrl url(QStringLiteral("http://%1/cam.cgi").arg(m_state.cameraIp));
    QUrlQuery query;
    for (auto it = next.params.cbegin(); it != next.params.cend(); ++it) {
        query.addQueryItem(it.key(), it.value());
    }
    url.setQuery(query);

    QNetworkRequest req(url);
    // Avoid holding persistent HTTP/1.1 Keep-Alive sockets open against GH4's tiny embedded thttpd
    req.setRawHeader("Connection", "close");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    QNetworkReply *reply = m_nam.get(req);
    m_activeCgiReply = reply;

    // 6s timeout guard
    QTimer::singleShot(6000, reply, [reply]() {
        if (reply->isRunning()) {
            reply->abort();
        }
    });

    const quint64 reqGen = next.sessionGen;
    const bool isStopStream = (next.params.value(QStringLiteral("mode")) == QLatin1String("stopstream"));
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, callback = next.callback, reqGen, isStopStream]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString body = QString::fromUtf8(reply->readAll());
        reply->deleteLater();
        if (m_activeCgiReply == reply) {
            m_activeCgiReply.clear();
        }

        m_cgiInFlight = false;
        const bool ok = (err == QNetworkReply::NoError && httpStatus != 503);
        if (ok) {
            m_consecutiveCgiErrors = 0;
        } else {
            ++m_consecutiveCgiErrors;
        }
        if (!m_destroying) {
            emit rawResponseReady(url.toString(), ok ? body : QStringLiteral("ERROR: %1\n%2").arg(errStr, body));
            // Drop stale callbacks from previous sessions (except stopstream on shutdown)
            if (callback && (reqGen == m_sessionGen || isStopStream)) {
                callback(ok, body, errStr);
            }
        }
        if (hasQueuedCgi()) {
            // Always pace cam.cgi requests (120 ms normal; 1000 ms backoff on 503/timeout)
            // so the GH4's embedded thttpd worker never gets overloaded or wedged.
            const int delayMs = ok ? 120 : 1000;
            m_cgiPaceTimer.start(delayMs);
        }
    });
}

bool LumixClient::ensureUdpBound() {
    if (m_udpSocket) {
        return true;
    }
    m_udpSocket = new QUdpSocket(this);
    if (!m_udpSocket->bind(QHostAddress::AnyIPv4, m_udpPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        const QString err = m_udpSocket->errorString();
        m_udpSocket->deleteLater();
        m_udpSocket = nullptr;
        emit errorOccurred(QStringLiteral("Failed to bind UDP port %1: %2").arg(m_udpPort).arg(err));
        return false;
    }
    connect(m_udpSocket, &QUdpSocket::readyRead, this, &LumixClient::onUdpReadyRead);
    return true;
}

void LumixClient::closeUdp() {
    if (m_udpSocket) {
        m_udpSocket->close();
        m_udpSocket->deleteLater();
        m_udpSocket = nullptr;
    }
    m_udpReassembly.clear();
}

void LumixClient::onUdpReadyRead() {
    if (!m_udpSocket) {
        return;
    }
    while (m_udpSocket->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<int>(m_udpSocket->pendingDatagramSize()));
        m_udpSocket->readDatagram(datagram.data(), datagram.size());

        const int soi = datagram.indexOf(QByteArray("\xff\xd8", 2));
        if (soi > 0 && soi <= 512) {
            m_latestUdpHeader = datagram.left(soi);
            const UdpLiveTelemetry telem = LumixProtocol::parseUdpLiveViewTelemetry(m_latestUdpHeader);
            if (telem.valid) {
                bool changed = false;
                if (m_state.settings.value(QStringLiteral("focal")) != telem.apertureWire) {
                    m_state.settings.insert(QStringLiteral("focal"), telem.apertureWire);
                    changed = true;
                }
                if (m_state.settings.value(QStringLiteral("shtrspeed")) != telem.shutterWire) {
                    m_state.settings.insert(QStringLiteral("shtrspeed"), telem.shutterWire);
                    changed = true;
                }
                // Live zoom / hot-swap aperture range update from UDP header
                if (telem.maxApertureApex > telem.minApertureApex &&
                    (telem.minApertureApex != m_lastMinApertureApex ||
                     telem.maxApertureApex != m_lastMaxApertureApex)) {
                    const QStringList filteredF = LumixProtocol::buildApertureListForRange(
                        telem.minApertureApex, telem.maxApertureApex);
                    if (!filteredF.isEmpty()) {
                        m_lastMinApertureApex = telem.minApertureApex;
                        m_lastMaxApertureApex = telem.maxApertureApex;
                        m_state.menuOptions.insert(QStringLiteral("focal"), filteredF);
                        changed = true;
                    }
                }
                if (telem.maxShutterApex > telem.minShutterApex &&
                    (telem.minShutterApex != m_lastMinShutterApex ||
                     telem.maxShutterApex != m_lastMaxShutterApex)) {
                    const QStringList filteredS = LumixProtocol::buildShutterListForRange(
                        telem.minShutterApex, telem.maxShutterApex);
                    if (filteredS.size() > 2) {
                        m_lastMinShutterApex = telem.minShutterApex;
                        m_lastMaxShutterApex = telem.maxShutterApex;
                        m_state.menuOptions.insert(QStringLiteral("shtrspeed"), filteredS);
                        changed = true;
                    }
                }
                if (changed) {
                    emitState();
                }
            }
        }

        const auto frames = LumixProtocol::extractJpegFrames(datagram, m_udpReassembly);
        for (const QByteArray &jpeg : frames) {
            QImage img;
            if (img.loadFromData(jpeg, "JPG")) {
                m_latestJpeg = jpeg;
                m_latestImage = img;
                emit frameReady(jpeg, img);
            }
        }
    }
}

void LumixClient::onMockFrame(const QByteArray &jpeg, const QImage &image) {
    m_latestJpeg = jpeg;
    m_latestImage = image;
    emit frameReady(jpeg, image);
}

void LumixClient::fetchMediaHead(
    const QString &url,
    std::function<void(bool, qint64, const QString &, bool)> callback,
    int retriesLeft) {
    if (m_state.mockMode) {
        QByteArray data;
        QString mime;
        if (m_mock.fetchMedia(url, data, mime)) {
            callback(true, data.size(), {}, false);
        } else {
            callback(false, 0, {}, true);
        }
        return;
    }

    const QUrl parsed(url);
    if (!isAllowedMediaUrl(parsed)) {
        callback(false, 0, {}, true);
        return;
    }

    // Panasonic's port 50001 KDM SERVER responds to Range: bytes=0-15 with
    // X-FILE_SIZE, Content-Range: bytes 0-15/<total>, and X-REC_DATE_TIME.
    QNetworkRequest req(parsed);
    req.setRawHeader("Range", "bytes=0-15");
    req.setRawHeader("Connection", "close");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    QNetworkReply *reply = m_nam.get(req);

    const quint64 gen = m_sessionGen;
    auto completed = std::make_shared<bool>(false);
    auto finishOnce = [this, completed, callback, url, retriesLeft, gen](bool ok, qint64 len, const QString &recDate, bool notFound) {
        if (*completed) return;
        *completed = true;
        if (!ok && !notFound && retriesLeft > 0) {
            // Transient 503/timeout on port 50001: retry once after a brief pause
            QTimer::singleShot(450, this, [this, url, callback, retriesLeft, gen]() {
                if (gen == m_sessionGen && m_state.connected) {
                    fetchMediaHead(url, callback, retriesLeft - 1);
                } else {
                    callback(false, 0, {}, false);
                }
            });
            return;
        }
        callback(ok, len, recDate, notFound);
    };

    auto extractMeta = [](QNetworkReply *r) -> QPair<qint64, QString> {
        qint64 totalLen = r->rawHeader("X-FILE_SIZE").trimmed().toLongLong();
        if (totalLen <= 0) {
            const QByteArray cr = r->rawHeader("Content-Range");
            const int slash = cr.lastIndexOf('/');
            if (slash > 0) {
                totalLen = cr.mid(slash + 1).trimmed().toLongLong();
            }
        }
        if (totalLen <= 0) {
            totalLen = r->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        }
        const QString recDate = QString::fromUtf8(r->rawHeader("X-REC_DATE_TIME")).trimmed();
        return {totalLen, recDate};
    };

    QTimer::singleShot(4000, reply, [reply]() {
        if (reply->isRunning()) {
            reply->abort();
        }
    });

    connect(reply, &QNetworkReply::metaDataChanged, this, [reply, finishOnce, extractMeta]() {
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (httpStatus == 404) {
            finishOnce(false, 0, {}, true);
            reply->abort();
            return;
        }
        if (httpStatus >= 400) {
            finishOnce(false, 0, {}, false);
            reply->abort();
            return;
        }
        const auto [totalLen, recDate] = extractMeta(reply);
        if (totalLen > 0) {
            finishOnce(true, totalLen, recDate, false);
            reply->abort();
        }
    });

    connect(reply, &QNetworkReply::finished, this, [reply, finishOnce, extractMeta]() {
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto [totalLen, recDate] = extractMeta(reply);
        const bool is404 = (httpStatus == 404);
        const bool ok = (reply->error() == QNetworkReply::NoError && httpStatus < 400 && totalLen > 0);
        reply->deleteLater();
        finishOnce(ok, totalLen, recDate, is404);
    });
}

void LumixClient::onKeepAliveTick() {
    if (!m_state.connected || m_state.mockMode) {
        return;
    }
    // Never pile background polls on top of active commands, focus seeks, or error backoff
    if (m_focusSeekActive || m_cgiInFlight || m_cgiPaceTimer.isActive() || hasQueuedCgi()) {
        return;
    }
    ++m_keepAliveCount;
    if (m_consecutiveCgiErrors >= 3) {
        // Circuit breaker: back off keep-alive to every 3rd tick (~15s) until camera recovers
        if ((m_keepAliveCount % 3) != 0) {
            return;
        }
    }
    refreshState();
    // Refresh curmenu every 3rd tick (~15s) instead of every tick to keep cam.cgi light
    if ((m_keepAliveCount % 3) == 0 && m_consecutiveCgiErrors == 0) {
        pollLiveTelemetry();
    }
}

void LumixClient::emitState() {
    if (m_destroying) {
        return;
    }
    m_state.lastUpdatedMs = QDateTime::currentMSecsSinceEpoch();
    emit stateChanged(m_state);
}

} // namespace lumix
