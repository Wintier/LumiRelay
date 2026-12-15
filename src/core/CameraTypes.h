#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

namespace lumix {

struct MediaItem {
    QString id;
    QString title;
    QString date;
    QString mediaType = QStringLiteral("image"); // "image" | "video"
    QString mimeType = QStringLiteral("image/jpeg");
    QString url;
    QString rawUrl;
    QString previewUrl;
    QString thumbnailUrl;
    qint64 size = 0;
    QString resolution;

    QJsonObject toJson() const {
        return QJsonObject{
            {QStringLiteral("id"), id},
            {QStringLiteral("title"), title},
            {QStringLiteral("date"), date},
            {QStringLiteral("media_type"), mediaType},
            {QStringLiteral("mime_type"), mimeType},
            {QStringLiteral("url"), url},
            {QStringLiteral("raw_url"), rawUrl},
            {QStringLiteral("preview_url"), previewUrl},
            {QStringLiteral("thumbnail_url"), thumbnailUrl},
            {QStringLiteral("size"), size},
            {QStringLiteral("resolution"), resolution},
        };
    }
};

struct CameraState {
    bool connected = false;
    bool mockMode = false;
    bool menuLoaded = false;
    QString cameraIp = QStringLiteral("192.168.54.1");
    QString mode = QStringLiteral("unknown"); // "rec" | "play" | "unknown"
    bool streaming = false;
    bool recording = false;
    QString battery;
    QString remainCapacity;
    QString videoRemainTime;
    QString sdMemory;
    QString camMode;
    QString recModeName;
    QMap<QString, QString> rawState;
    QMap<QString, QString> settings;
    QMap<QString, QStringList> menuOptions;
    QStringList disabledSettings;
    QString lastError;
    qint64 lastUpdatedMs = 0;

    // Lens focus & zoom telemetry
    int focusPos = 512;                // [0 .. focusMax] (0 = Near, focusMax = Past ∞)
    int focusMax = 1024;
    double focusInfinityRatio = 0.875; // ∞ mark position on [0..1]; values > this are red past-∞ zone
    bool focusPosKnown = false;
    int lensMinMm = 14;
    int lensMaxMm = 42;
    double zoomNorm = 0.0;             // [0.0 .. 1.0] (0 = wide, 1 = tele)
    bool powerZoomSupported = false;

    // Fail-safe check: only allow manual focus (camctrl&type=focus) when
    // mock mode is active, or when the camera is connected in rec mode and
    // has explicitly reported MF (never in AF mode or before curmenu loads,
    // since sending type=focus in AF mode can wedge the GH4's Touch AF state).
    bool isManualFocusAllowed() const {
        if (mockMode) {
            return true;
        }
        if (!connected || mode != QLatin1String("rec")) {
            return false;
        }
        const QString fm = settings.value(QStringLiteral("focusmode")).trimmed().toLower();
        if (fm == QLatin1String("mf")) {
            return true;
        }
        if (!fm.isEmpty()) {
            return false;
        }
        // Fallback when a model omits focusmode: on Lumix bodies, afmode is
        // disabled in curmenu whenever the physical AF/MF lever is in MF.
        return disabledSettings.contains(QStringLiteral("afmode"));
    }

    bool isPowerZoomAllowed() const {
        if (mockMode) {
            return true;
        }
        return connected && mode == QLatin1String("rec") && powerZoomSupported;
    }

    // Fail-safe check: only allow Touch AF (camctrl&type=touch) when mock mode
    // is active, or when connected in rec mode and confirmed to be in AF mode
    // (never in MF mode, where type=touch opens the camera's MF magnify overlay
    // with no remote way to close it).
    bool isTouchAfAllowed() const {
        if (mockMode) {
            return true;
        }
        if (!connected || mode != QLatin1String("rec") || !menuLoaded) {
            return false;
        }
        if (isManualFocusAllowed()) {
            return false;
        }
        const QString fm = settings.value(QStringLiteral("focusmode")).trimmed().toLower();
        if (!fm.isEmpty()) {
            return fm != QLatin1String("mf");
        }
        // Fallback when a model omits focusmode: allow once curmenu has loaded
        // and afmode is not disabled.
        return !disabledSettings.contains(QStringLiteral("afmode"));
    }

    QJsonObject toJson() const {
        QJsonObject rawObj;
        for (auto it = rawState.cbegin(); it != rawState.cend(); ++it) {
            rawObj.insert(it.key(), it.value());
        }
        QJsonObject setObj;
        for (auto it = settings.cbegin(); it != settings.cend(); ++it) {
            setObj.insert(it.key(), it.value());
        }
        QJsonObject optObj;
        for (auto it = menuOptions.cbegin(); it != menuOptions.cend(); ++it) {
            QJsonArray arr;
            for (const auto &v : it.value()) {
                arr.append(v);
            }
            optObj.insert(it.key(), arr);
        }
        return QJsonObject{
            {QStringLiteral("connected"), connected},
            {QStringLiteral("mock_mode"), mockMode},
            {QStringLiteral("menu_loaded"), menuLoaded},
            {QStringLiteral("camera_ip"), cameraIp},
            {QStringLiteral("mode"), mode},
            {QStringLiteral("streaming"), streaming},
            {QStringLiteral("recording"), recording},
            {QStringLiteral("battery"), battery},
            {QStringLiteral("remain_capacity"), remainCapacity},
            {QStringLiteral("video_remain_time"), videoRemainTime},
            {QStringLiteral("sd_memory"), sdMemory},
            {QStringLiteral("cammode"), camMode},
            {QStringLiteral("recmode_name"), recModeName},
            {QStringLiteral("raw_state"), rawObj},
            {QStringLiteral("settings"), setObj},
            {QStringLiteral("menu_options"), optObj},
            {QStringLiteral("disabled_settings"), QJsonArray::fromStringList(disabledSettings)},
            {QStringLiteral("last_error"), lastError},
            {QStringLiteral("last_updated_ms"), lastUpdatedMs},
            {QStringLiteral("focus_pos"), focusPos},
            {QStringLiteral("focus_max"), focusMax},
            {QStringLiteral("focus_infinity_ratio"), focusInfinityRatio},
            {QStringLiteral("focus_pos_known"), focusPosKnown},
            {QStringLiteral("lens_min_mm"), lensMinMm},
            {QStringLiteral("lens_max_mm"), lensMaxMm},
            {QStringLiteral("zoom_norm"), zoomNorm},
            {QStringLiteral("power_zoom"), powerZoomSupported},
            {QStringLiteral("manual_focus_allowed"), isManualFocusAllowed()},
            {QStringLiteral("power_zoom_allowed"), isPowerZoomAllowed()},
            {QStringLiteral("touch_af_allowed"), isTouchAfAllowed()},
        };
    }
};

} // namespace lumix

Q_DECLARE_METATYPE(lumix::MediaItem)
Q_DECLARE_METATYPE(lumix::CameraState)
