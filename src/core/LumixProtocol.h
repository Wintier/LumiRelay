#pragma once

#include "CameraTypes.h"

#include <QByteArray>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

namespace lumix {

struct MenuOptionDef {
    QString itemId;
    QString cmdType;
    QString cmdValue;
};

struct MenuSchema {
    QMap<QString, MenuOptionDef> optionById;
    QMap<QString, QString> parentIdToCmdType;
    QMap<QString, QStringList> allOptionsByType;
    bool isEmpty() const { return optionById.isEmpty(); }
};

struct ParsedMenu {
    QMap<QString, QString> settings;
    QMap<QString, QStringList> options;
    QStringList disabledKeys;
    QMap<QString, QString> wireCmdTypes; // UI key -> exact GH4 cmd_type from allmenu
    QString detectedRecMode;             // "P", "A", "S", "M", "iA", etc.
};

struct UpnpServiceEndpoint {
    QString controlUrl;
    QString serviceType;
    bool valid() const { return !controlUrl.isEmpty(); }
};

struct UpnpBrowsePage {
    QVector<MediaItem> items;
    int numberReturned = 0;
    int totalMatches = 0;
};

struct LensInfo {
    bool valid = false;
    int minApertureApex = 0; // Widest F-stop (smallest Av*256, e.g. F3.5 = 929)
    int maxApertureApex = 0; // Narrowest F-stop (largest Av*256, e.g. F22 = 2304)
    bool hasShutterRange = false;
    int minShutterApex = 0;  // Slowest shutter (e.g. 60" = -1536)
    int maxShutterApex = 0;  // Fastest shutter (e.g. 1/8000 = 3328)
    bool powerZoom = false;
    int minFocalMm = 0;      // Wide focal length in mm (e.g. 14)
    int maxFocalMm = 0;      // Tele focal length in mm (e.g. 42)
    bool hasFocusInfinityRatio = false;
    double focusInfinityRatio = 0.875; // ∞ mark on [0..1] (e.g. 1 - 128/1024 = 0.875)
};

struct UdpLiveTelemetry {
    bool valid = false;
    QString apertureWire; // e.g. "929/256" (live metered F-stop)
    QString shutterWire;  // e.g. "1792/256" (live metered shutter speed)
    int minApertureApex = 0;
    int maxApertureApex = 0;
    int minShutterApex = 0;
    int maxShutterApex = 0;
};

class LumixProtocol {
public:
    // Extracts <result>ok</result> or error code from cam.cgi XML
    static QString parseCamCgiResult(const QString &xml);
    // Extracts value from <camrply><result>ok</result><settingvalue .../></camrply>
    static QMap<QString, QString> parseGetSettingXml(const QString &xml);
    // Parses cam.cgi?mode=getinfo&type=lens CSV response for min/max aperture, shutter & focal range
    static LensInfo parseLensInfoCsv(const QString &csv);
    // Parses cam.cgi?mode=camctrl&type=focus CSV response (e.g. "ok,512,1024")
    static bool parseFocusStepCsv(const QString &csv, int &posOut, int &maxOut);
    // Parses live metered aperture & shutter from the binary UDP live-view header
    static UdpLiveTelemetry parseUdpLiveViewTelemetry(const QByteArray &header);
    // Parses N/256 numerator from an APEX fraction string; returns false if invalid
    static bool parseApex256(const QString &wireValue, int &numeratorOut);

    static QMap<QString, QString> parseGetStateXml(const QString &xml);
    static MenuSchema parseAllMenuSchema(const QString &allMenuXml);
    static ParsedMenu applyCurMenu(const QString &curMenuXml, const MenuSchema &schema);
    static ParsedMenu parseMenuXml(const QString &xml);
    static QString normalizeUiSettingKey(const QString &cmdType);
    static QVector<MediaItem> parseDidlLiteXml(const QString &didlXml);
    static QString extractBrowseResultFromSoap(const QString &soapXml);
    static UpnpBrowsePage parseBrowseResponseSoap(const QString &soapXml);
    static UpnpServiceEndpoint extractContentDirectoryFromDdd(
        const QString &dddXml, const QString &baseUrl);
    static QByteArray buildBrowseSoapBody(
        const QString &serviceType,
        const QString &objectId,
        int startIndex,
        int requestedCount);

    // Extracts complete JPEG frames (0xFF 0xD8 .. 0xFF 0xD9) from Lumix UDP datagrams.
    static QVector<QByteArray> extractJpegFrames(const QByteArray &datagram, QByteArray &reassemblyBuffer);

    // Human-readable formatting for GH4 APEX/256 & EV/3 wire values
    static QString formatSettingValue(const QString &key, const QString &wireValue);
    static QString formatApertureApex(const QString &wireValue);
    static QString formatShutterApex(const QString &wireValue);
    static QString formatExcompValue(const QString &wireValue);

    // Default GH4 fallback options using true GH4 wire values (APEX/256 & EV/3)
    static QMap<QString, QStringList> defaultGh4Options();
    static QStringList buildApertureListForRange(int minApertureApex, int maxApertureApex);
    static QStringList buildShutterListForRange(int minShutterApex, int maxShutterApex);
};

} // namespace lumix
