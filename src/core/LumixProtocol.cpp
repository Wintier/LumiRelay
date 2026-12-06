#include "LumixProtocol.h"

#include <QUrl>
#include <QXmlStreamReader>
#include <QtMath>

namespace lumix {

namespace {

QString mapMenuItemIdToKey(const QString &id) {
    static const QMap<QString, QString> kMap = {
        {QStringLiteral("menu_item_id_sensitivity"), QStringLiteral("iso")},
        {QStringLiteral("menu_item_id_iso"), QStringLiteral("iso")},
        {QStringLiteral("menu_item_id_shtrspeed"), QStringLiteral("shtrspeed")},
        {QStringLiteral("menu_item_id_focal"), QStringLiteral("focal")},
        {QStringLiteral("menu_item_id_aperture"), QStringLiteral("focal")},
        {QStringLiteral("menu_item_id_excomp"), QStringLiteral("excomp")},
        {QStringLiteral("menu_item_id_exposure"), QStringLiteral("excomp")},
        {QStringLiteral("menu_item_id_whitebalance"), QStringLiteral("whitebalance")},
        {QStringLiteral("menu_item_id_focusmode"), QStringLiteral("focusmode")},
        {QStringLiteral("menu_item_id_afmode"), QStringLiteral("afmode")},
        {QStringLiteral("menu_item_id_drivemode"), QStringLiteral("drivemode")},
        {QStringLiteral("menu_item_id_lightmetering"), QStringLiteral("lightmetering")},
        {QStringLiteral("menu_item_id_colormode"), QStringLiteral("colormode")},
        {QStringLiteral("menu_item_id_quality"), QStringLiteral("quality")},
        {QStringLiteral("menu_item_id_aspectratio"), QStringLiteral("aspectratio")},
        {QStringLiteral("menu_item_id_pictsize"), QStringLiteral("pictsize")},
        {QStringLiteral("menu_item_id_videoformat"), QStringLiteral("videoformat")},
        {QStringLiteral("menu_item_id_recformat"), QStringLiteral("videoformat")},
        {QStringLiteral("menu_item_id_v_format"), QStringLiteral("videoformat")},
        {QStringLiteral("menu_item_id_videoquality"), QStringLiteral("videoquality")},
        {QStringLiteral("menu_item_id_v_quality"), QStringLiteral("videoquality")},
        {QStringLiteral("menu_item_id_recquality"), QStringLiteral("videoquality")},
        {QStringLiteral("menu_item_id_liveview_size"), QStringLiteral("liveviewsize")},
    };
    return kMap.value(id);
}

bool parseFraction(const QString &s, double &num, double &den) {
    const int slash = s.indexOf(QLatin1Char('/'));
    if (slash <= 0) {
        return false;
    }
    bool ok1 = false, ok2 = false;
    num = s.left(slash).toDouble(&ok1);
    den = s.mid(slash + 1).toDouble(&ok2);
    return ok1 && ok2 && den != 0.0;
}

} // namespace

QString LumixProtocol::parseCamCgiResult(const QString &xml) {
    QXmlStreamReader reader(xml.trimmed());
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == QLatin1String("result")) {
            return reader.readElementText().trimmed();
        }
    }
    return {};
}

QMap<QString, QString> LumixProtocol::parseGetSettingXml(const QString &xml) {
    QMap<QString, QString> result;
    QXmlStreamReader reader(xml.trimmed());
    bool inSettingValue = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            const QString name = reader.name().toString();
            if (name == QLatin1String("settingvalue")) {
                inSettingValue = true;
                for (const auto &attr : reader.attributes()) {
                    result.insert(attr.name().toString(), attr.value().toString().trimmed());
                }
            } else if (inSettingValue) {
                result.insert(name, reader.readElementText().trimmed());
            }
        } else if (reader.isEndElement() && reader.name() == QLatin1String("settingvalue")) {
            inSettingValue = false;
        }
    }
    return result;
}

bool LumixProtocol::parseApex256(const QString &wireValue, int &numeratorOut) {
    double num = 0.0, den = 0.0;
    if (!parseFraction(wireValue.trimmed(), num, den) || qRound(den) != 256) {
        return false;
    }
    numeratorOut = qRound(num);
    return true;
}

QString LumixProtocol::normalizeUiSettingKey(const QString &cmdType) {
    static const QMap<QString, QString> kAlias = {
        {QStringLiteral("sensitivity"), QStringLiteral("iso")},
        {QStringLiteral("aperture"), QStringLiteral("focal")},
        {QStringLiteral("exposure"), QStringLiteral("excomp")},
        {QStringLiteral("photo_style"), QStringLiteral("colormode")},
        {QStringLiteral("ph_sty"), QStringLiteral("colormode")},
        {QStringLiteral("asprat"), QStringLiteral("aspectratio")},
        {QStringLiteral("pctsiz"), QStringLiteral("pictsize")},
        {QStringLiteral("v_format"), QStringLiteral("videoformat")},
        {QStringLiteral("recformat"), QStringLiteral("videoformat")},
        {QStringLiteral("v_quality"), QStringLiteral("videoquality")},
        {QStringLiteral("recquality"), QStringLiteral("videoquality")},
    };
    return kAlias.value(cmdType, cmdType);
}

LensInfo LumixProtocol::parseLensInfoCsv(const QString &csv) {
    // GH4 getinfo&type=lens returns comma-separated values:
    // ok,<max_fstop>,<min_fstop>,<max_shutter>,<min_shutter>,...
    // Example from GH4: ok,2304/256,929/256,3328/256,-1536/256,0,off,42,14,on,128/1024,on
    LensInfo info;
    const QString trimmed = csv.trimmed();
    if (!trimmed.startsWith(QLatin1String("ok"), Qt::CaseInsensitive)) {
        return info;
    }
    const QStringList parts = trimmed.split(QLatin1Char(','));
    int a1 = 0, a2 = 0;
    if (parts.size() >= 3 && parseApex256(parts[1], a1) && parseApex256(parts[2], a2)) {
        info.minApertureApex = qMin(a1, a2);
        info.maxApertureApex = qMax(a1, a2);
        info.valid = (info.maxApertureApex > info.minApertureApex && info.minApertureApex >= 0);
    }
    int s1 = 0, s2 = 0;
    if (parts.size() >= 5 && parseApex256(parts[3], s1) && parseApex256(parts[4], s2)) {
        // GH4 encodes negative APEX numerators as unsigned 16-bit when > 32767,
        // and sends 16384/256 (Bulb sentinel) in the min_shutter slot in Manual (M) mode!
        if (s1 >= 32768 && s1 < 65536) s1 -= 65536;
        if (s2 >= 32768 && s2 < 65536) s2 -= 65536;
        if (s2 == 16384 || s2 >= 8192) {
            // Bulb mode allowed: slowest timed exposure is 60" (-1536/256)
            info.minShutterApex = -1536;
            info.maxShutterApex = s1;
        } else {
            info.minShutterApex = qMin(s1, s2);
            info.maxShutterApex = qMax(s1, s2);
        }
        info.hasShutterRange = (info.maxShutterApex > info.minShutterApex);
    }
    if (parts.size() >= 7) {
        info.powerZoom = (parts[6].trimmed().compare(QLatin1String("on"), Qt::CaseInsensitive) == 0);
    }
    if (parts.size() >= 9) {
        bool ok1 = false, ok2 = false;
        const int f1 = parts[7].trimmed().toInt(&ok1);
        const int f2 = parts[8].trimmed().toInt(&ok2);
        if (ok1 && ok2 && f1 > 0 && f2 > 0) {
            info.minFocalMm = qMin(f1, f2);
            info.maxFocalMm = qMax(f1, f2);
        }
    }
    if (parts.size() >= 11) {
        double num = 0.0, den = 0.0;
        if (parseFraction(parts[10].trimmed(), num, den) && den > 0.0 && num > 0.0 && num < den) {
            const double ratio = num / den;
            // Panasonic reports past-infinity overshoot fraction (e.g. 128/1024 = 0.125 -> ∞ at 0.875)
            const double infPos = (ratio < 0.5) ? (1.0 - ratio) : ratio;
            info.focusInfinityRatio = qBound(0.55, infPos, 0.98);
            info.hasFocusInfinityRatio = true;
        }
    }
    return info;
}

bool LumixProtocol::parseFocusStepCsv(const QString &csv, int &posOut, int &maxOut) {
    const QString trimmed = csv.trimmed();
    if (!trimmed.startsWith(QLatin1String("ok,"), Qt::CaseInsensitive)) {
        return false;
    }
    const QStringList parts = trimmed.split(QLatin1Char(','));
    if (parts.size() < 3) {
        return false;
    }
    bool ok1 = false, ok2 = false;
    const int cur = parts[1].trimmed().toInt(&ok1);
    const int maxV = parts[2].trimmed().toInt(&ok2);
    if (!ok1 || !ok2 || maxV <= 0 || cur < 0) {
        return false;
    }
    // Panasonic GH4 raw focus encoder runs from maxV (Near) down to 0 (Past ∞),
    // with ∞ at field[10] (e.g. 128/1024 -> raw 128). Invert to UI scale [0=Near .. maxV=Past ∞]
    // so wide-* (Near) moves left toward 0 and tele-* (Far/∞) moves right toward maxV!
    posOut = maxV - qBound(0, cur, maxV);
    maxOut = maxV;
    return true;
}

UdpLiveTelemetry LumixProtocol::parseUdpLiveViewTelemetry(const QByteArray &header) {
    // GH4 UDP live-view binary header embeds 6 consecutive big-endian (int16 num, uint16 denom=256)
    // APEX rationals starting at offset 64:
    //   +0: maxAperture, +4: minAperture, +8: currentAperture (live metered!)
    //   +12: maxShutter, +16: minShutter, +20: currentShutter (live metered!)
    UdpLiveTelemetry out;
    if (header.size() < 88) {
        return out;
    }

    auto readBeU16 = [&header](int off) -> quint16 {
        return (static_cast<quint16>(static_cast<unsigned char>(header[off])) << 8) |
               static_cast<quint16>(static_cast<unsigned char>(header[off + 1]));
    };
    auto readBeS16 = [&readBeU16](int off) -> qint16 {
        return static_cast<qint16>(readBeU16(off));
    };

    auto tryAt = [&](int base) -> bool {
        if (base < 0 || base + 24 > header.size()) {
            return false;
        }
        // Validate all 6 denominators are 256 (0x0100)
        for (int k = 0; k < 6; ++k) {
            if (readBeU16(base + k * 4 + 2) != 256) {
                return false;
            }
        }
        const qint16 maxF = readBeS16(base + 0);
        const qint16 minF = readBeS16(base + 4);
        const qint16 curF = readBeS16(base + 8);
        const qint16 maxS = readBeS16(base + 12);
        const qint16 minS = readBeS16(base + 16);
        const qint16 curS = readBeS16(base + 20);
        if (maxF <= 0 || minF < 0 || curF < 0 || curF > 4096) {
            return false;
        }
        out.apertureWire = QStringLiteral("%1/256").arg(curF);
        out.shutterWire = QStringLiteral("%1/256").arg(curS);
        out.minApertureApex = qMin(minF, maxF);
        out.maxApertureApex = qMax(minF, maxF);
        // In Manual (M) mode, GH4 puts the Bulb sentinel (16384) in the minS slot!
        if (minS == 16384 || minS >= 8192) {
            out.minShutterApex = -1536; // 60" slowest timed shutter + Bulb
            out.maxShutterApex = maxS;
        } else {
            out.minShutterApex = qMin(minS, maxS);
            out.maxShutterApex = qMax(minS, maxS);
        }
        out.valid = true;
        return true;
    };

    if (tryAt(64)) {
        return out;
    }
    for (int off = 32; off + 24 <= header.size(); ++off) {
        if (tryAt(off)) {
            return out;
        }
    }
    return out;
}

MenuSchema LumixProtocol::parseAllMenuSchema(const QString &allMenuXml) {
    MenuSchema schema;
    QXmlStreamReader reader(allMenuXml.trimmed());
    QStringList itemIdStack;

    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            if (reader.name() == QLatin1String("item")) {
                const auto attrs = reader.attributes();
                const QString id = attrs.value(QLatin1String("id")).toString();
                const QString cmdMode = attrs.value(QLatin1String("cmd_mode")).toString();
                const QString cmdType = attrs.value(QLatin1String("cmd_type")).toString();
                const QString cmdValue = attrs.value(QLatin1String("cmd_value")).toString();

                if (!id.isEmpty() && cmdMode == QLatin1String("setsetting") && !cmdType.isEmpty() && !cmdValue.isEmpty()) {
                    // Ignore sub-pattern options like custom_multi_horizontal so they don't pollute top-level afmode
                    const bool isAfSubPattern = (cmdType == QLatin1String("afmode") &&
                                                 id.startsWith(QLatin1String("menu_item_id_afmode_custom_multi_")));
                    if (!isAfSubPattern) {
                        schema.optionById.insert(id, {id, cmdType, cmdValue});
                        auto &list = schema.allOptionsByType[cmdType];
                        if (!list.contains(cmdValue)) {
                            list.append(cmdValue);
                        }
                        if (!itemIdStack.isEmpty()) {
                            const QString &parentId = itemIdStack.last();
                            if (parentId != QLatin1String("menu_item_id_afmode_custom_multi")) {
                                schema.parentIdToCmdType.insert(parentId, cmdType);
                            }
                        }
                    }
                }
                itemIdStack.append(id);
            }
        } else if (reader.isEndElement() && reader.name() == QLatin1String("item")) {
            if (!itemIdStack.isEmpty()) {
                itemIdStack.removeLast();
            }
        }
    }
    return schema;
}

ParsedMenu LumixProtocol::applyCurMenu(const QString &curMenuXml, const MenuSchema &schema) {
    ParsedMenu parsed;
    QXmlStreamReader reader(curMenuXml.trimmed());

    // Track GH4 <qmenu2> hardware mode flags directly
    int apertureEn = -1;     // -1 unknown, 0 no, 1 yes
    int shutterEn = -1;
    int fAndSsEn = -1;
    int progShiftEn = -1;

    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement() || reader.name() != QLatin1String("item")) {
            continue;
        }
        const auto attrs = reader.attributes();
        const QString id = attrs.value(QLatin1String("id")).toString();
        const QString enable = attrs.value(QLatin1String("enable")).toString();
        const QString value = attrs.value(QLatin1String("value")).toString();
        if (id.isEmpty()) {
            continue;
        }

        const bool isEnabled = (enable != QLatin1String("no"));

        // Exact GH4 <qmenu2> exposure & mode flags.
        // Note: GH4 emits BOTH menu_item_id_aperture and menu_item_id_f (and both
        // menu_item_id_shutter_speed and menu_item_id_ss). In A mode, aperture="yes"
        // while f="no"; in S mode, shutter_speed="yes" while ss="no". Always OR them!
        if (id == QLatin1String("menu_item_id_aperture") || id == QLatin1String("menu_item_id_f")) {
            if (isEnabled) {
                apertureEn = 1;
            } else if (apertureEn == -1) {
                apertureEn = 0;
            }
            continue;
        }
        if (id == QLatin1String("menu_item_id_shutter_speed") || id == QLatin1String("menu_item_id_ss")) {
            if (isEnabled) {
                shutterEn = 1;
            } else if (shutterEn == -1) {
                shutterEn = 0;
            }
            continue;
        }
        if (id == QLatin1String("menu_item_id_f_and_ss")) {
            fAndSsEn = isEnabled ? 1 : 0;
            continue;
        }
        if (id == QLatin1String("menu_item_id_program_shift")) {
            progShiftEn = isEnabled ? 1 : 0;
            continue;
        }
        if (id == QLatin1String("menu_item_id_exposure2") || id == QLatin1String("menu_item_id_exposure")) {
            parsed.wireCmdTypes.insert(QStringLiteral("excomp"), QStringLiteral("exposure"));
            if (!value.isEmpty()) {
                parsed.settings.insert(QStringLiteral("excomp"), value);
            }
            if (!isEnabled && !parsed.disabledKeys.contains(QStringLiteral("excomp"))) {
                parsed.disabledKeys.append(QStringLiteral("excomp"));
            }
            continue;
        }
        if (id == QLatin1String("menu_item_id_focusmode")) {
            if (!value.isEmpty()) {
                parsed.settings.insert(QStringLiteral("focusmode"), value);
            }
            continue;
        }

        // 1. Parent setting row (carries enable="yes|no" and current value="...")
        if (schema.parentIdToCmdType.contains(id)) {
            const QString wireType = schema.parentIdToCmdType.value(id);
            const QString uiKey = normalizeUiSettingKey(wireType);
            parsed.wireCmdTypes.insert(uiKey, wireType);
            if (!value.isEmpty()) {
                parsed.settings.insert(uiKey, value);
            }
            if (!isEnabled && !parsed.disabledKeys.contains(uiKey)) {
                parsed.disabledKeys.append(uiKey);
            }
            continue;
        }

        // 2. Option row (flat sibling in curmenu: enable="yes" means valid right now!)
        if (schema.optionById.contains(id)) {
            const MenuOptionDef def = schema.optionById.value(id);
            const QString uiKey = normalizeUiSettingKey(def.cmdType);
            parsed.wireCmdTypes.insert(uiKey, def.cmdType);
            if (isEnabled) {
                auto &list = parsed.options[uiKey];
                if (!list.contains(def.cmdValue)) {
                    list.append(def.cmdValue);
                }
            }
            continue;
        }

        // 3. Fallback for known parent IDs if allmenu hasn't loaded yet
        const QString fallbackKey = mapMenuItemIdToKey(id);
        if (!fallbackKey.isEmpty()) {
            if (!value.isEmpty()) {
                parsed.settings.insert(fallbackKey, value);
            }
            if (!isEnabled && !parsed.disabledKeys.contains(fallbackKey)) {
                parsed.disabledKeys.append(fallbackKey);
            }
        }
    }

    // Apply authoritative GH4 aperture / shutter enable flags and derive P / A / S / M / iA
    const bool canAperture = (apertureEn == 1) || (fAndSsEn == 1);
    const bool canShutter = (shutterEn == 1) || (fAndSsEn == 1);
    if (apertureEn == 0 && fAndSsEn != 1 && !parsed.disabledKeys.contains(QStringLiteral("focal"))) {
        parsed.disabledKeys.append(QStringLiteral("focal"));
    }
    if (shutterEn == 0 && fAndSsEn != 1 && !parsed.disabledKeys.contains(QStringLiteral("shtrspeed"))) {
        parsed.disabledKeys.append(QStringLiteral("shtrspeed"));
    }

    if (progShiftEn == 1) {
        parsed.detectedRecMode = QStringLiteral("P");
    } else if (fAndSsEn == 1 || (canAperture && canShutter)) {
        parsed.detectedRecMode = QStringLiteral("M");
    } else if (canAperture && !canShutter) {
        parsed.detectedRecMode = QStringLiteral("A");
    } else if (canShutter && !canAperture) {
        parsed.detectedRecMode = QStringLiteral("S");
    } else if (apertureEn == 0 && shutterEn == 0) {
        parsed.detectedRecMode = QStringLiteral("iA");
    }

    return parsed;
}

QMap<QString, QString> LumixProtocol::parseGetStateXml(const QString &xml) {
    QMap<QString, QString> result;
    QXmlStreamReader reader(xml.trimmed());
    bool inState = false;

    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            const QString name = reader.name().toString();
            if (name == QLatin1String("result")) {
                result.insert(QStringLiteral("result"), reader.readElementText().trimmed());
            } else if (name == QLatin1String("state")) {
                inState = true;
            } else if (inState) {
                result.insert(name, reader.readElementText().trimmed());
            }
        } else if (reader.isEndElement() && reader.name() == QLatin1String("state")) {
            inState = false;
        }
    }
    return result;
}

ParsedMenu LumixProtocol::parseMenuXml(const QString &xml) {
    ParsedMenu parsed;
    QXmlStreamReader reader(xml.trimmed());

    QString activeGroupKey;
    int groupDepth = -1;
    int depth = 0;

    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            ++depth;
            if (reader.name() == QLatin1String("item")) {
                const auto attrs = reader.attributes();
                const QString id = attrs.value(QLatin1String("id")).toString();
                const QString cmdType = attrs.value(QLatin1String("cmd_type")).toString();
                QString val = attrs.value(QLatin1String("value")).toString();
                if (val.isEmpty()) {
                    val = attrs.value(QLatin1String("cmd_value")).toString();
                }
                const QString enable = attrs.value(QLatin1String("enable")).toString();
                const QString mapped = !cmdType.isEmpty() ? cmdType : mapMenuItemIdToKey(id);

                if (!mapped.isEmpty() && (activeGroupKey.isEmpty() || depth <= groupDepth)) {
                    if (!val.isEmpty()) {
                        parsed.settings.insert(mapped, val);
                    }
                    if (enable == QLatin1String("no") && !parsed.disabledKeys.contains(mapped)) {
                        parsed.disabledKeys.append(mapped);
                    }
                    activeGroupKey = mapped;
                    groupDepth = depth;
                } else if (!activeGroupKey.isEmpty() && depth == groupDepth + 1) {
                    const QString targetKey = !cmdType.isEmpty() ? cmdType : activeGroupKey;
                    if (!val.isEmpty() && enable != QLatin1String("no")) {
                        auto &list = parsed.options[targetKey];
                        if (!list.contains(val)) {
                            list.append(val);
                        }
                    }
                } else if (!cmdType.isEmpty() && !val.isEmpty() && enable != QLatin1String("no")) {
                    auto &list = parsed.options[cmdType];
                    if (!list.contains(val)) {
                        list.append(val);
                    }
                }
            }
        } else if (reader.isEndElement()) {
            if (depth == groupDepth) {
                activeGroupKey.clear();
                groupDepth = -1;
            }
            --depth;
        }
    }
    return parsed;
}

QString LumixProtocol::extractBrowseResultFromSoap(const QString &soapXml) {
    QXmlStreamReader reader(soapXml.trimmed());
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == QLatin1String("Result")) {
            return reader.readElementText();
        }
    }
    return {};
}

UpnpBrowsePage LumixProtocol::parseBrowseResponseSoap(const QString &soapXml) {
    UpnpBrowsePage page;
    QString didl;
    QXmlStreamReader reader(soapXml.trimmed());
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement()) {
            continue;
        }
        const QString name = reader.name().toString();
        if (name == QLatin1String("Result")) {
            didl = reader.readElementText();
        } else if (name == QLatin1String("NumberReturned")) {
            page.numberReturned = reader.readElementText().trimmed().toInt();
        } else if (name == QLatin1String("TotalMatches")) {
            page.totalMatches = reader.readElementText().trimmed().toInt();
        }
    }
    page.items = parseDidlLiteXml(didl);
    if (page.numberReturned == 0 && !page.items.isEmpty()) {
        page.numberReturned = page.items.size();
    }
    if (page.totalMatches < page.numberReturned) {
        page.totalMatches = page.numberReturned;
    }
    return page;
}

QVector<MediaItem> LumixProtocol::parseDidlLiteXml(const QString &didlXml) {
    QVector<MediaItem> items;
    if (didlXml.trimmed().isEmpty()) {
        return items;
    }

    QXmlStreamReader reader(didlXml.trimmed());
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement() || reader.name() != QLatin1String("item")) {
            continue;
        }

        MediaItem item;
        item.id = reader.attributes().value(QLatin1String("id")).toString();

        struct ResEntry {
            QString url;
            QString proto;
            qint64 size = 0;
            QString resolution;
        };
        QVector<ResEntry> resources;

        while (!reader.atEnd()) {
            reader.readNext();
            if (reader.isEndElement() && reader.name() == QLatin1String("item")) {
                break;
            }
            if (!reader.isStartElement()) {
                continue;
            }
            const QString tag = reader.name().toString();
            if (tag == QLatin1String("title")) {
                item.title = reader.readElementText().trimmed();
            } else if (tag == QLatin1String("date")) {
                item.date = reader.readElementText().trimmed();
            } else if (tag == QLatin1String("res")) {
                ResEntry r;
                const auto attrs = reader.attributes();
                r.proto = attrs.value(QLatin1String("protocolInfo")).toString();
                r.size = attrs.value(QLatin1String("size")).toLongLong();
                r.resolution = attrs.value(QLatin1String("resolution")).toString();
                r.url = reader.readElementText().trimmed();
                if (!r.url.isEmpty()) {
                    resources.append(r);
                }
            }
        }

        if (resources.isEmpty()) {
            continue;
        }

        // Rank resources carefully because Panasonic GH4 DIDL-Lite omits size="" on <res> tags
        // and lists multiple URLs: DO* (Original full-res), DL* (Screen-nail preview), DT* (Thumbnail).
        int bestOrigScore = -1;
        int bestPrevScore = -1;
        int bestThumbScore = -1;

        for (const auto &r : resources) {
            const QString protoUpper = r.proto.toUpper();
            const QString filePart = r.url.section(QLatin1Char('/'), -1).toUpper();

            const bool isTn = protoUpper.contains(QLatin1String("JPEG_TN")) ||
                              protoUpper.contains(QLatin1String("CAM_TN")) ||
                              filePart.startsWith(QLatin1String("DT")) ||
                              filePart.contains(QLatin1String("_TN"));
            const bool isSm = protoUpper.contains(QLatin1String("JPEG_SM")) ||
                              protoUpper.contains(QLatin1String("CAM_LRGTN")) ||
                              filePart.startsWith(QLatin1String("DS"));
            const bool isMed = protoUpper.contains(QLatin1String("JPEG_MED")) ||
                               filePart.startsWith(QLatin1String("DL"));
            const bool isLrg = protoUpper.contains(QLatin1String("JPEG_LRG"));
            const bool isOrg = protoUpper.contains(QLatin1String("CAM_ORG")) ||
                               filePart.startsWith(QLatin1String("DO")) ||
                               filePart.endsWith(QLatin1String(".RW2")) ||
                               filePart.endsWith(QLatin1String(".MP4")) ||
                               filePart.endsWith(QLatin1String(".MOV")) ||
                               filePart.endsWith(QLatin1String(".MTS"));

            // 1. Thumbnail ranking (prefer DT / JPEG_TN)
            int thumbScore = isTn ? 100 : (isSm ? 50 : (isMed ? 25 : 5));
            if (thumbScore > bestThumbScore) {
                bestThumbScore = thumbScore;
                item.thumbnailUrl = r.url;
            }

            // 2. Preview ranking (prefer DL / JPEG_MED / JPEG_LRG for fast crisp display)
            int prevScore = isMed ? 100 : (isSm ? 80 : (isLrg ? 60 : (isTn ? 30 : 10)));
            if (prevScore > bestPrevScore) {
                bestPrevScore = prevScore;
                item.previewUrl = r.url;
            }

            // 3. Original full-resolution ranking (NEVER let DT/DL overwrite DO/CAM_ORG/JPEG_LRG!)
            int origScore = 0;
            if (isOrg) origScore = 100;
            else if (isLrg) origScore = 85;
            else if (isMed) origScore = 40;
            else if (isSm) origScore = 20;
            else if (isTn) origScore = 5;
            else origScore = 60; // Unknown/generic original resource

            if (r.size > 0) {
                origScore += 5;
            }
            if (origScore > bestOrigScore || (origScore == bestOrigScore && r.size > item.size)) {
                bestOrigScore = origScore;
                item.url = r.url;
                item.size = r.size;
                item.resolution = r.resolution;
                const QStringList parts = r.proto.split(QLatin1Char(':'));
                if (parts.size() >= 3 && !parts[2].isEmpty()) {
                    item.mimeType = parts[2];
                }
                const QString lowerUrl = r.url.toLower();
                if (item.mimeType.contains(QLatin1String("video"), Qt::CaseInsensitive) ||
                    lowerUrl.endsWith(QLatin1String(".mp4")) ||
                    lowerUrl.endsWith(QLatin1String(".mov")) ||
                    lowerUrl.endsWith(QLatin1String(".mts"))) {
                    item.mediaType = QStringLiteral("video");
                } else {
                    item.mediaType = QStringLiteral("image");
                }
            }
        }

        if (item.url.isEmpty()) {
            item.url = resources.first().url;
        }
        if (item.previewUrl.isEmpty()) {
            item.previewUrl = item.thumbnailUrl.isEmpty() ? item.url : item.thumbnailUrl;
        }
        if (item.thumbnailUrl.isEmpty() && item.mediaType == QLatin1String("image")) {
            item.thumbnailUrl = item.previewUrl;
        }
        if (item.title.isEmpty()) {
            item.title = item.url.section(QLatin1Char('/'), -1);
        } else if (!item.title.contains(QLatin1Char('.'))) {
            // GH4 dc:title is e.g. "106-0746" without extension; append real extension from original URL
            const QString urlFile = item.url.section(QLatin1Char('/'), -1);
            const int dot = urlFile.lastIndexOf(QLatin1Char('.'));
            if (dot > 0) {
                item.title += urlFile.mid(dot);
            }
        }
        if (item.id.isEmpty()) {
            item.id = item.title;
        }
        // GH4 serves the matching full .RW2 RAW file on port 50001 at DO<id>.RW2 even when
        // UPnP Browse only advertises DO<id>.JPG!
        if (item.url.toUpper().endsWith(QLatin1String(".RW2"))) {
            item.rawUrl = item.url;
        } else if (item.mediaType == QLatin1String("image") &&
                   item.url.toUpper().endsWith(QLatin1String(".JPG")) &&
                   item.url.section(QLatin1Char('/'), -1).toUpper().startsWith(QLatin1String("DO"))) {
            item.rawUrl = item.url.left(item.url.size() - 4) + QStringLiteral(".RW2");
        }
        items.append(item);
    }
    return items;
}

UpnpServiceEndpoint LumixProtocol::extractContentDirectoryFromDdd(
    const QString &dddXml, const QString &baseUrl) {
    QXmlStreamReader reader(dddXml.trimmed());
    const QUrl base(baseUrl);

    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement() || reader.name() != QLatin1String("service")) {
            continue;
        }
        QString serviceType;
        QString controlUrl;
        while (!reader.atEnd()) {
            reader.readNext();
            if (reader.isEndElement() && reader.name() == QLatin1String("service")) {
                break;
            }
            if (!reader.isStartElement()) {
                continue;
            }
            if (reader.name() == QLatin1String("serviceType")) {
                serviceType = reader.readElementText().trimmed();
            } else if (reader.name() == QLatin1String("controlURL")) {
                controlUrl = reader.readElementText().trimmed();
            }
        }
        if (serviceType.contains(QLatin1String("ContentDirectory")) && !controlUrl.isEmpty()) {
            return {base.resolved(QUrl(controlUrl)).toString(), serviceType};
        }
    }
    return {};
}

QByteArray LumixProtocol::buildBrowseSoapBody(
    const QString &serviceType,
    const QString &objectId,
    int startIndex,
    int requestedCount) {
    const QString body = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
        "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">\n"
        "  <s:Body>\n"
        "    <u:Browse xmlns:u=\"%1\">\n"
        "      <ObjectID>%2</ObjectID>\n"
        "      <BrowseFlag>BrowseDirectChildren</BrowseFlag>\n"
        "      <Filter>*</Filter>\n"
        "      <StartingIndex>%3</StartingIndex>\n"
        "      <RequestedCount>%4</RequestedCount>\n"
        "      <SortCriteria></SortCriteria>\n"
        "    </u:Browse>\n"
        "  </s:Body>\n"
        "</s:Envelope>\n")
        .arg(serviceType, objectId)
        .arg(startIndex)
        .arg(requestedCount);
    return body.toUtf8();
}

QVector<QByteArray> LumixProtocol::extractJpegFrames(
    const QByteArray &datagram, QByteArray &reassemblyBuffer) {
    static const QByteArray kSoi("\xff\xd8", 2);
    static const QByteArray kEoi("\xff\xd9", 2);

    QVector<QByteArray> frames;
    if (datagram.isEmpty()) {
        return frames;
    }

    const int soi = datagram.indexOf(kSoi);
    if (soi != -1) {
        const int eoi = datagram.lastIndexOf(kEoi);
        if (eoi != -1 && eoi > soi) {
            frames.append(datagram.mid(soi, (eoi + 2) - soi));
            reassemblyBuffer.clear();
            return frames;
        }
    }

    reassemblyBuffer.append(datagram);
    constexpr int kMaxBufferBytes = 2 * 1024 * 1024;
    if (reassemblyBuffer.size() > kMaxBufferBytes) {
        reassemblyBuffer = reassemblyBuffer.right(512 * 1024);
    }

    while (true) {
        const int start = reassemblyBuffer.indexOf(kSoi);
        if (start == -1) {
            reassemblyBuffer.clear();
            break;
        }
        if (start > 0) {
            reassemblyBuffer.remove(0, start);
        }
        const int end = reassemblyBuffer.indexOf(kEoi, 2);
        if (end == -1) {
            break;
        }
        frames.append(reassemblyBuffer.left(end + 2));
        reassemblyBuffer.remove(0, end + 2);
    }
    return frames;
}

QString LumixProtocol::formatApertureApex(const QString &wireValue) {
    double num = 0.0, den = 0.0;
    if (!parseFraction(wireValue, num, den) || den != 256.0) {
        return wireValue.startsWith(QLatin1Char('F')) ? wireValue : (QStringLiteral("F") + wireValue);
    }
    const double av = num / 256.0;
    const double fNum = qPow(2.0, av / 2.0);
    if (fNum >= 10.0) {
        return QStringLiteral("F%1").arg(qRound(fNum));
    }
    return QStringLiteral("F%1").arg(QString::number(fNum, 'f', 1));
}

QString LumixProtocol::formatShutterApex(const QString &wireValue) {
    if (wireValue == QLatin1String("16384/256") ||
        wireValue == QLatin1String("258/256") ||
        wireValue.compare(QLatin1String("bulb"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("B (Bulb)");
    }
    double num = 0.0, den = 0.0;
    if (!parseFraction(wireValue, num, den) || den != 256.0) {
        return wireValue;
    }
    // Panasonic GH4 encodes negative APEX shutter numerators (exposures > 1")
    // as unsigned 16-bit (e.g. 65024/256 = -512/256) or 32-bit two's complement!
    if (num >= 2147483648.0) {
        num -= 4294967296.0;
    } else if (num >= 32768.0 && num < 65536.0) {
        num -= 65536.0;
    }
    const double tv = num / 256.0;
    if (tv < -10.0 || tv > 20.0) {
        return wireValue; // Guard against impossible exponents / int overflow
    }
    if (tv <= 0.01) {
        const double sec = qPow(2.0, -tv);
        static const double kStdSlow[] = {
            1.0, 1.3, 1.6, 2.0, 2.5, 3.2, 4.0, 5.0, 6.0, 8.0,
            10.0, 13.0, 15.0, 20.0, 25.0, 30.0, 40.0, 50.0, 60.0
        };
        double best = sec;
        double bestRelErr = 1.0;
        for (double s : kStdSlow) {
            const double rel = qAbs(sec - s) / s;
            if (rel < 0.08 && rel < bestRelErr) {
                bestRelErr = rel;
                best = s;
            }
        }
        if (best >= 10.0 || qAbs(best - qRound(best)) < 0.05) {
            return QStringLiteral("%1\"").arg(qRound(best));
        }
        return QStringLiteral("%1\"").arg(QString::number(best, 'f', 1));
    }
    const double inv = qPow(2.0, tv);
    static const int kStdDenoms[] = {
        2, 3, 4, 5, 6, 8, 10, 13, 15, 20, 25, 30, 40, 50, 60, 80,
        100, 125, 160, 200, 250, 320, 400, 500, 640, 800, 1000,
        1250, 1600, 2000, 2500, 3200, 4000, 5000, 6400, 8000, 16000
    };
    int best = qRound(inv);
    double bestRelErr = 1.0;
    for (int s : kStdDenoms) {
        const double rel = qAbs(inv - s) / static_cast<double>(s);
        if (rel < 0.06 && rel < bestRelErr) {
            bestRelErr = rel;
            best = s;
        }
    }
    return QStringLiteral("1/%1").arg(best);
}

QString LumixProtocol::formatExcompValue(const QString &wireValue) {
    bool okInt = false;
    const int wholeInt = wireValue.trimmed().toInt(&okInt);
    if (okInt) {
        if (wholeInt == 0) {
            return QStringLiteral("0 EV");
        }
        return QStringLiteral("%1%2 EV").arg(wholeInt > 0 ? QStringLiteral("+") : QStringLiteral("")).arg(wholeInt);
    }

    double num = 0.0, den = 0.0;
    if (!parseFraction(wireValue, num, den) || den != 3.0) {
        return wireValue;
    }
    const int n = qRound(num);
    if (n == 0) {
        return QStringLiteral("0 EV");
    }
    const QString sign = (n > 0) ? QStringLiteral("+") : QStringLiteral("-");
    const int absN = qAbs(n);
    const int whole = absN / 3;
    const int rem = absN % 3;
    if (rem == 0) {
        return QStringLiteral("%1%2 EV").arg(sign).arg(whole);
    }
    if (whole == 0) {
        return QStringLiteral("%1%2/3 EV").arg(sign).arg(rem);
    }
    return QStringLiteral("%1%2 %3/3 EV").arg(sign).arg(whole).arg(rem);
}

QString LumixProtocol::formatSettingValue(const QString &key, const QString &wireValue) {
    if (wireValue.isEmpty()) {
        return QStringLiteral("--");
    }
    if (key == QLatin1String("focal")) {
        return formatApertureApex(wireValue);
    }
    if (key == QLatin1String("shtrspeed")) {
        return formatShutterApex(wireValue);
    }
    if (key == QLatin1String("excomp")) {
        return formatExcompValue(wireValue);
    }
    return wireValue;
}

QMap<QString, QStringList> LumixProtocol::defaultGh4Options() {
    return {
        {QStringLiteral("iso"),
         {QStringLiteral("auto"), QStringLiteral("200"), QStringLiteral("400"),
          QStringLiteral("800"), QStringLiteral("1600"), QStringLiteral("3200"),
          QStringLiteral("6400"), QStringLiteral("12800"), QStringLiteral("25600")}},
        {QStringLiteral("shtrspeed"),
         {QStringLiteral("16384/256"),
          QStringLiteral("-1512/256"), QStringLiteral("-1451/256"), QStringLiteral("-1365/256"),
          QStringLiteral("-1280/256"), QStringLiteral("-1195/256"), QStringLiteral("-1109/256"),
          QStringLiteral("-1024/256"), QStringLiteral("-939/256"), QStringLiteral("-853/256"),
          QStringLiteral("-768/256"), QStringLiteral("-683/256"), QStringLiteral("-597/256"),
          QStringLiteral("-512/256"), QStringLiteral("-427/256"), QStringLiteral("-341/256"),
          QStringLiteral("-256/256"), QStringLiteral("-171/256"), QStringLiteral("-85/256"),
          QStringLiteral("0/256"),
          QStringLiteral("256/256"), QStringLiteral("512/256"), QStringLiteral("768/256"),
          QStringLiteral("1024/256"), QStringLiteral("1195/256"), QStringLiteral("1280/256"),
          QStringLiteral("1365/256"), QStringLiteral("1451/256"), QStringLiteral("1536/256"),
          QStringLiteral("1621/256"), QStringLiteral("1707/256"), QStringLiteral("1792/256"),
          QStringLiteral("1877/256"), QStringLiteral("1963/256"), QStringLiteral("2048/256"),
          QStringLiteral("2133/256"), QStringLiteral("2219/256"), QStringLiteral("2304/256"),
          QStringLiteral("2389/256"), QStringLiteral("2475/256"), QStringLiteral("2560/256"),
          QStringLiteral("2816/256"), QStringLiteral("3072/256"), QStringLiteral("3328/256"),
          QStringLiteral("3584/256")}},
        {QStringLiteral("focal"),
         {QStringLiteral("0/256"), QStringLiteral("85/256"), QStringLiteral("171/256"),
          QStringLiteral("256/256"), QStringLiteral("341/256"), QStringLiteral("427/256"),
          QStringLiteral("512/256"), QStringLiteral("597/256"), QStringLiteral("683/256"),
          QStringLiteral("768/256"), QStringLiteral("853/256"), QStringLiteral("939/256"),
          QStringLiteral("1024/256"), QStringLiteral("1109/256"), QStringLiteral("1195/256"),
          QStringLiteral("1280/256"), QStringLiteral("1365/256"), QStringLiteral("1451/256"),
          QStringLiteral("1536/256"), QStringLiteral("1621/256"), QStringLiteral("1707/256"),
          QStringLiteral("1792/256"), QStringLiteral("2048/256"), QStringLiteral("2304/256")}},
        {QStringLiteral("excomp"),
         {QStringLiteral("-3"), QStringLiteral("-8/3"), QStringLiteral("-7/3"),
          QStringLiteral("-2"), QStringLiteral("-5/3"), QStringLiteral("-4/3"),
          QStringLiteral("-1"), QStringLiteral("-2/3"), QStringLiteral("-1/3"),
          QStringLiteral("0"), QStringLiteral("1/3"), QStringLiteral("2/3"),
          QStringLiteral("1"), QStringLiteral("4/3"), QStringLiteral("5/3"),
          QStringLiteral("2"), QStringLiteral("7/3"), QStringLiteral("8/3"),
          QStringLiteral("3")}},
        {QStringLiteral("whitebalance"),
         {QStringLiteral("auto"), QStringLiteral("daylight"), QStringLiteral("cloudy"),
          QStringLiteral("shade"), QStringLiteral("incandescent"), QStringLiteral("flash"),
          QStringLiteral("white_set1"), QStringLiteral("white_set2"), QStringLiteral("color_temp")}},
        {QStringLiteral("focusmode"),
         {QStringLiteral("afs"), QStringLiteral("aff"), QStringLiteral("afc"), QStringLiteral("mf")}},
        {QStringLiteral("afmode"),
         {QStringLiteral("facedetection"), QStringLiteral("tracking"),
          QStringLiteral("49area"), QStringLiteral("custom_multi"),
          QStringLiteral("1area"), QStringLiteral("pinpoint")}},
        {QStringLiteral("drivemode"),
         {QStringLiteral("single"), QStringLiteral("burst_h"), QStringLiteral("burst_m"),
          QStringLiteral("burst_l"), QStringLiteral("timer_2s"), QStringLiteral("timer_10s")}},
        {QStringLiteral("lightmetering"),
         {QStringLiteral("multi"), QStringLiteral("center"), QStringLiteral("spot")}},
        {QStringLiteral("colormode"),
         {QStringLiteral("standard"), QStringLiteral("vivid"), QStringLiteral("natural"),
          QStringLiteral("monochrome"), QStringLiteral("scenery"), QStringLiteral("portrait"),
          QStringLiteral("cinelike_d"), QStringLiteral("cinelike_v")}},
        {QStringLiteral("quality"),
         {QStringLiteral("fine"), QStringLiteral("standard"),
          QStringLiteral("raw_fine"), QStringLiteral("raw_standard"), QStringLiteral("raw")}},
        {QStringLiteral("aspectratio"),
         {QStringLiteral("4:3"), QStringLiteral("3:2"), QStringLiteral("16:9"), QStringLiteral("1:1")}},
        {QStringLiteral("videoformat"),
         {QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("avchd")}},
        {QStringLiteral("videoquality"),
         {QStringLiteral("mp4_24p_100m_4k"), QStringLiteral("mp4_30p_100m_4k"),
          QStringLiteral("mp4_60p_28m_fhd"), QStringLiteral("mp4_30p_20m_fhd"),
          QStringLiteral("mp4_24p_24m_fhd"), QStringLiteral("mov_24p_100m_4k"),
          QStringLiteral("mov_60p_100m_fhd"), QStringLiteral("avchd_60p_28m_fhd")}},
        {QStringLiteral("liveviewsize"),
         {QStringLiteral("vga"), QStringLiteral("qvga")}},
    };
}

QStringList LumixProtocol::buildApertureListForRange(int minApertureApex, int maxApertureApex) {
    if (maxApertureApex <= minApertureApex || minApertureApex < 0) {
        return {};
    }
    const QStringList allF = defaultGh4Options().value(QStringLiteral("focal"));
    QStringList filtered;
    filtered.append(QStringLiteral("%1/256").arg(minApertureApex));
    for (const QString &f : allF) {
        int num = 0;
        if (parseApex256(f, num) && num > minApertureApex + 20 && num <= maxApertureApex + 10) {
            filtered.append(f);
        }
    }
    return filtered;
}

QStringList LumixProtocol::buildShutterListForRange(int minShutterApex, int maxShutterApex) {
    if (maxShutterApex <= minShutterApex) {
        return {};
    }
    const QStringList allS = defaultGh4Options().value(QStringLiteral("shtrspeed"));
    QStringList filtered;
    filtered.append(QStringLiteral("16384/256")); // Bulb
    bool hasMin = false;
    for (const QString &s : allS) {
        if (s == QLatin1String("16384/256")) continue;
        int num = 0;
        if (parseApex256(s, num) && num >= minShutterApex - 10 && num <= maxShutterApex + 10) {
            if (qAbs(num - minShutterApex) <= 30) {
                hasMin = true;
            }
            filtered.append(s);
        }
    }
    if (!hasMin) {
        filtered.insert(1, QStringLiteral("%1/256").arg(minShutterApex));
    }
    return filtered;
}

} // namespace lumix
