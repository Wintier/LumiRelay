#include "core/CameraDiscovery.h"
#include "core/LumixClient.h"
#include "core/LumixProtocol.h"
#include "core/QrGenerator.h"
#include "web/WebBridgeServer.h"

#include <QCryptographicHash>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QtTest/QtTest>

using namespace lumix;

class LumixTests : public QObject {
    Q_OBJECT
private slots:
    void testParseGetStateXml() {
        const QString xml = QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<camrply><result>ok</result><state>"
            "<batt>3/3</batt><cammode>rec</cammode><remaincapacity>248</remaincapacity>"
            "<sd_memory>set</sd_memory><rec>off</rec>"
            "</state></camrply>");
        const auto state = LumixProtocol::parseGetStateXml(xml);
        QCOMPARE(state.value("result"), QStringLiteral("ok"));
        QCOMPARE(state.value("batt"), QStringLiteral("3/3"));
        QCOMPARE(state.value("cammode"), QStringLiteral("rec"));
        QCOMPARE(state.value("remaincapacity"), QStringLiteral("248"));
        QCOMPARE(state.value("rec"), QStringLiteral("off"));
    }

    void testParseMenuXml() {
        const QString xml = QStringLiteral(
            "<camrply><result>ok</result><menuinfo>"
            "<item id=\"menu_item_id_sensitivity\" value=\"800\" enable=\"yes\">"
            "  <item id=\"iso_200\" value=\"200\" enable=\"yes\"/>"
            "  <item id=\"iso_800\" value=\"800\" enable=\"yes\"/>"
            "  <item id=\"iso_hi\" value=\"25600\" enable=\"no\"/>"
            "</item>"
            "<item id=\"menu_item_id_whitebalance\" value=\"daylight\" enable=\"yes\"/>"
            "</menuinfo></camrply>");
        const auto parsed = LumixProtocol::parseMenuXml(xml);
        QCOMPARE(parsed.settings.value("iso"), QStringLiteral("800"));
        QCOMPARE(parsed.settings.value("whitebalance"), QStringLiteral("daylight"));
        QCOMPARE(parsed.options.value("iso"), QStringList({"200", "800"}));
    }

    void testParseDidlLiteAndSoap() {
        const QString soap = QStringLiteral(
            "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\">"
            "<s:Body><u:BrowseResponse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\">"
            "<Result>&lt;DIDL-Lite xmlns=&quot;urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/&quot; "
            "xmlns:dc=&quot;http://purl.org/dc/elements/1.1/&quot;&gt;"
            "&lt;item id=&quot;100-0001&quot;&gt;"
            "&lt;dc:title&gt;P1000001.JPG&lt;/dc:title&gt;"
            "&lt;dc:date&gt;2026-12-05T12:00:00&lt;/dc:date&gt;"
            "&lt;res protocolInfo=&quot;http-get:*:image/jpeg:DLNA.ORG_PN=JPEG_TN&quot; size=&quot;12000&quot;&gt;http://192.168.54.1:50001/DT1000001.JPG&lt;/res&gt;"
            "&lt;res protocolInfo=&quot;http-get:*:image/jpeg:DLNA.ORG_PN=JPEG_LRG&quot; size=&quot;4800000&quot; resolution=&quot;4608x3456&quot;&gt;http://192.168.54.1:50001/DO1000001.JPG&lt;/res&gt;"
            "&lt;/item&gt;&lt;/DIDL-Lite&gt;</Result>"
            "</u:BrowseResponse></s:Body></s:Envelope>");
        const QString didl = LumixProtocol::extractBrowseResultFromSoap(soap);
        QVERIFY(!didl.isEmpty());
        const auto items = LumixProtocol::parseDidlLiteXml(didl);
        QCOMPARE(items.size(), 1);
        QCOMPARE(items[0].title, QStringLiteral("P1000001.JPG"));
        QCOMPARE(items[0].url, QStringLiteral("http://192.168.54.1:50001/DO1000001.JPG"));
        QCOMPARE(items[0].thumbnailUrl, QStringLiteral("http://192.168.54.1:50001/DT1000001.JPG"));
        QCOMPARE(items[0].size, 4800000);
        QCOMPARE(items[0].resolution, QStringLiteral("4608x3456"));
    }

    void testApexFormattingAndPagination() {
        QCOMPARE(LumixProtocol::formatApertureApex("768/256"), QStringLiteral("F2.8"));
        QCOMPARE(LumixProtocol::formatApertureApex("1536/256"), QStringLiteral("F8.0"));
        QCOMPARE(LumixProtocol::formatApertureApex("1792/256"), QStringLiteral("F11"));

        QCOMPARE(LumixProtocol::formatShutterApex("0/256"), QStringLiteral("1\""));
        QCOMPARE(LumixProtocol::formatShutterApex("-512/256"), QStringLiteral("4\""));
        QCOMPARE(LumixProtocol::formatShutterApex("65024/256"), QStringLiteral("4\""));       // unsigned 16-bit -512
        QCOMPARE(LumixProtocol::formatShutterApex("4294966784/256"), QStringLiteral("4\""));  // unsigned 32-bit -512
        QCOMPARE(LumixProtocol::formatShutterApex("-1280/256"), QStringLiteral("30\""));
        QCOMPARE(LumixProtocol::formatShutterApex("-1512/256"), QStringLiteral("60\""));
        QCOMPARE(LumixProtocol::formatShutterApex("16384/256"), QStringLiteral("B (Bulb)"));
        QCOMPARE(LumixProtocol::formatShutterApex("1792/256"), QStringLiteral("1/125"));
        QCOMPARE(LumixProtocol::formatShutterApex("2048/256"), QStringLiteral("1/250"));
        QCOMPARE(LumixProtocol::formatShutterApex("3328/256"), QStringLiteral("1/8000"));

        QCOMPARE(LumixProtocol::formatExcompValue("0"), QStringLiteral("0 EV"));
        QCOMPARE(LumixProtocol::formatExcompValue("1"), QStringLiteral("+1 EV"));
        QCOMPARE(LumixProtocol::formatExcompValue("-2"), QStringLiteral("-2 EV"));
        QCOMPARE(LumixProtocol::formatExcompValue("-1/3"), QStringLiteral("-1/3 EV"));
        QCOMPARE(LumixProtocol::formatExcompValue("-4/3"), QStringLiteral("-1 1/3 EV"));

        const LensInfo lens = LumixProtocol::parseLensInfoCsv(
            "ok,2304/256,929/256,3328/256,-1536/256,0,off,42,14,on,128/1024,on");
        QVERIFY(lens.valid);
        QCOMPARE(lens.minApertureApex, 929);
        QCOMPARE(lens.maxApertureApex, 2304);
        QVERIFY(lens.hasShutterRange);
        QCOMPARE(lens.minShutterApex, -1536);
        QCOMPARE(lens.maxShutterApex, 3328);
        QCOMPARE(lens.minFocalMm, 14);
        QCOMPARE(lens.maxFocalMm, 42);
        QCOMPARE(lens.powerZoom, false);
        QVERIFY(lens.hasFocusInfinityRatio);
        QVERIFY(qAbs(lens.focusInfinityRatio - 0.875) < 1e-4);

        int fPos = 0, fMax = 0;
        // GH4 raw encoder: 1024 = Near, 128 = ∞, 0 = Past ∞ -> inverted to UI scale [0=Near .. 1024=Past ∞]
        QVERIFY(LumixProtocol::parseFocusStepCsv("ok,640,1024", fPos, fMax));
        QCOMPARE(fPos, 384);
        QCOMPARE(fMax, 1024);
        QVERIFY(LumixProtocol::parseFocusStepCsv("ok,128,1024", fPos, fMax));
        QCOMPARE(fPos, 896); // ∞ mark at 87.5%
        QVERIFY(!LumixProtocol::parseFocusStepCsv("err_param", fPos, fMax));
        QCOMPARE(LumixProtocol::formatApertureApex("929/256"), QStringLiteral("F3.5"));
        QCOMPARE(LumixProtocol::formatShutterApex("-1536/256"), QStringLiteral("60\""));

        // Manual (M) mode lens response where GH4 puts Bulb sentinel 16384/256 in min_shutter slot
        const LensInfo manualLens = LumixProtocol::parseLensInfoCsv(
            "ok,2304/256,929/256,3328/256,16384/256,0,off,42,14,on,128/1024,on");
        QVERIFY(manualLens.valid);
        QVERIFY(manualLens.hasShutterRange);
        QCOMPARE(manualLens.minShutterApex, -1536);
        QCOMPARE(manualLens.maxShutterApex, 3328);
        const QStringList manualShutters = LumixProtocol::buildShutterListForRange(
            manualLens.minShutterApex, manualLens.maxShutterApex);
        QVERIFY(manualShutters.size() >= 40);
        QCOMPARE(manualShutters.first(), QStringLiteral("16384/256"));
        QCOMPARE(manualShutters.last(), QStringLiteral("3328/256"));

        // Real GH4 allmenu + flat curmenu schema join
        const QString allMenu = QStringLiteral(
            "<camrply><result>ok</result><menuset model=\"GH4\">"
            "<photosettings><menu>"
            "<item id=\"menu_item_id_ph_sty\" func_type=\"select\"><group>"
            "<item id=\"menu_item_id_ph_sty_standard\" cmd_mode=\"setsetting\" cmd_type=\"colormode\" cmd_value=\"standard\"/>"
            "<item id=\"menu_item_id_ph_sty_vivid\" cmd_mode=\"setsetting\" cmd_type=\"colormode\" cmd_value=\"vivid\"/>"
            "<item id=\"menu_item_id_ph_sty_cinelike_d\" cmd_mode=\"setsetting\" cmd_type=\"colormode\" cmd_value=\"cinelike_d\"/>"
            "</group></item>"
            "<item id=\"menu_item_id_afmode\" func_type=\"select\"><group>"
            "<item id=\"menu_item_id_afmode_49area\" cmd_mode=\"setsetting\" cmd_type=\"afmode\" cmd_value=\"49area\"/>"
            "<item id=\"menu_item_id_afmode_1area\" cmd_mode=\"setsetting\" cmd_type=\"afmode\" cmd_value=\"1area\"/>"
            "<item id=\"menu_item_id_afmode_custom_multi\" cmd_mode=\"setsetting\" cmd_type=\"afmode\" cmd_value=\"custom_multi\"><group>"
            "<item id=\"menu_item_id_afmode_custom_multi_horizontal\" cmd_mode=\"setsetting\" cmd_type=\"afmode\" cmd_value=\"horizontal\"/>"
            "</group></item>"
            "</group></item>"
            "</menu></photosettings></menuset></camrply>");
        const QString curMenu = QStringLiteral(
            "<camrply><result>ok</result><menuinfo model=\"GH4\">"
            "<photosettings>"
            "<item id=\"menu_item_id_ph_sty\" enable=\"yes\" value=\"standard\"/>"
            "<item id=\"menu_item_id_ph_sty_standard\" enable=\"yes\"/>"
            "<item id=\"menu_item_id_ph_sty_vivid\" enable=\"yes\"/>"
            "<item id=\"menu_item_id_ph_sty_cinelike_d\" enable=\"no\"/>"
            "<item id=\"menu_item_id_afmode\" enable=\"yes\" value=\"49area\"/>"
            "<item id=\"menu_item_id_afmode_49area\" enable=\"yes\"/>"
            "<item id=\"menu_item_id_afmode_1area\" enable=\"yes\"/>"
            "<item id=\"menu_item_id_afmode_custom_multi\" enable=\"yes\" value=\"horizontal\"/>"
            "<item id=\"menu_item_id_afmode_custom_multi_horizontal\" enable=\"yes\"/>"
            "</photosettings></menuinfo></camrply>");
        const MenuSchema schema = LumixProtocol::parseAllMenuSchema(allMenu);
        const ParsedMenu joined = LumixProtocol::applyCurMenu(curMenu, schema);
        QCOMPARE(joined.settings.value("colormode"), QStringLiteral("standard"));
        QCOMPARE(joined.options.value("colormode"), QStringList({"standard", "vivid"}));
        QCOMPARE(joined.wireCmdTypes.value("colormode"), QStringLiteral("colormode"));
        QCOMPARE(joined.settings.value("afmode"), QStringLiteral("49area"));
        QVERIFY(!joined.options.value("afmode").contains("horizontal"));

        // Verify A-mode (aperture=yes, f=no) and S-mode (shutter_speed=yes, ss=no) detection
        const QString curModeA = QStringLiteral(
            "<camrply><result>ok</result><menuinfo><qmenu2>"
            "<item id=\"menu_item_id_f_and_ss\" enable=\"no\"/>"
            "<item id=\"menu_item_id_shutter_speed\" enable=\"no\"/>"
            "<item id=\"menu_item_id_aperture\" enable=\"yes\"/>"
            "<item id=\"menu_item_id_ss\" enable=\"no\"/>"
            "<item id=\"menu_item_id_f\" enable=\"no\"/>"
            "<item id=\"menu_item_id_program_shift\" enable=\"no\"/>"
            "</qmenu2></menuinfo></camrply>");
        const ParsedMenu parsedA = LumixProtocol::applyCurMenu(curModeA, schema);
        QCOMPARE(parsedA.detectedRecMode, QStringLiteral("A"));
        QVERIFY(!parsedA.disabledKeys.contains("focal"));
        QVERIFY(parsedA.disabledKeys.contains("shtrspeed"));

        const QString curModeS = QStringLiteral(
            "<camrply><result>ok</result><menuinfo><qmenu2>"
            "<item id=\"menu_item_id_f_and_ss\" enable=\"no\"/>"
            "<item id=\"menu_item_id_shutter_speed\" enable=\"yes\"/>"
            "<item id=\"menu_item_id_aperture\" enable=\"no\"/>"
            "<item id=\"menu_item_id_ss\" enable=\"no\"/>"
            "<item id=\"menu_item_id_f\" enable=\"no\"/>"
            "<item id=\"menu_item_id_program_shift\" enable=\"no\"/>"
            "</qmenu2></menuinfo></camrply>");
        const ParsedMenu parsedS = LumixProtocol::applyCurMenu(curModeS, schema);
        QCOMPARE(parsedS.detectedRecMode, QStringLiteral("S"));
        QVERIFY(parsedS.disabledKeys.contains("focal"));
        QVERIFY(!parsedS.disabledKeys.contains("shtrspeed"));

        // Verify live metered aperture & shutter decoding from a real 191-byte GH4 UDP header
        const QByteArray realGh4Hdr = QByteArray::fromHex(
            "66a801000000000000fcc2de30ac1a0021ffffffffffffffffffffffffff009f"
            "000a000a0001feffffff01010001f80101dd01d5020b0213ffffff0400000000"
            "0900010003a1010003a101000d000100fa000100070001000001010000010100"
            "0001010000000e00ff012a4a0300000100000000000000000000000200080000"
            "0000000002000000000000010f000000000000000000000000ff000000000003"
            "03010100000100000000000000000000000000000000000000010000000100");
        const UdpLiveTelemetry telem = LumixProtocol::parseUdpLiveViewTelemetry(realGh4Hdr);
        QVERIFY(telem.valid);
        QCOMPARE(telem.apertureWire, QStringLiteral("929/256"));
        QCOMPARE(telem.shutterWire, QStringLiteral("1792/256"));
        QCOMPARE(telem.minApertureApex, 929);
        QCOMPARE(telem.maxApertureApex, 2304);
        QCOMPARE(telem.minShutterApex, -1536);
        QCOMPARE(telem.maxShutterApex, 3328);
        QCOMPARE(LumixProtocol::formatApertureApex(telem.apertureWire), QStringLiteral("F3.5"));
        QCOMPARE(LumixProtocol::formatShutterApex(telem.shutterWire), QStringLiteral("1/125"));
        const QStringList dynF = LumixProtocol::buildApertureListForRange(telem.minApertureApex, telem.maxApertureApex);
        QCOMPARE(dynF.first(), QStringLiteral("929/256"));
        QCOMPARE(dynF.last(), QStringLiteral("2304/256"));

        // Verify DIDL-Lite without size="" ALWAYS selects DO* original, DL* preview, DT* thumbnail
        const QString noSizeDidl = QStringLiteral(
            "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
            "<item id=\"100-0002\"><dc:title>P1000002.JPG</dc:title>"
            "<res protocolInfo=\"http-get:*:image/jpeg:DLNA.ORG_PN=JPEG_LRG\">http://192.168.54.1:50001/DO1000002.JPG</res>"
            "<res protocolInfo=\"http-get:*:image/jpeg:DLNA.ORG_PN=JPEG_MED\">http://192.168.54.1:50001/DL1000002.JPG</res>"
            "<res protocolInfo=\"http-get:*:image/jpeg:DLNA.ORG_PN=JPEG_TN\">http://192.168.54.1:50001/DT1000002.JPG</res>"
            "</item></DIDL-Lite>");
        const auto noSizeItems = LumixProtocol::parseDidlLiteXml(noSizeDidl);
        QCOMPARE(noSizeItems.size(), 1);
        QCOMPARE(noSizeItems[0].url, QStringLiteral("http://192.168.54.1:50001/DO1000002.JPG"));
        QCOMPARE(noSizeItems[0].rawUrl, QStringLiteral("http://192.168.54.1:50001/DO1000002.RW2"));
        QCOMPARE(noSizeItems[0].previewUrl, QStringLiteral("http://192.168.54.1:50001/DL1000002.JPG"));
        QCOMPARE(noSizeItems[0].thumbnailUrl, QStringLiteral("http://192.168.54.1:50001/DT1000002.JPG"));

        QCOMPARE(LumixProtocol::parseCamCgiResult("<camrply><result>err_param</result></camrply>"),
                 QStringLiteral("err_param"));
        const auto sv = LumixProtocol::parseGetSettingXml(
            "<camrply><result>ok</result><settingvalue focal=\"768/256\"/></camrply>");
        QCOMPARE(sv.value("focal"), QStringLiteral("768/256"));

        const QString pagedSoap = QStringLiteral(
            "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\">"
            "<s:Body><u:BrowseResponse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\">"
            "<Result></Result><NumberReturned>15</NumberReturned><TotalMatches>42</TotalMatches>"
            "</u:BrowseResponse></s:Body></s:Envelope>");
        const auto page = LumixProtocol::parseBrowseResponseSoap(pagedSoap);
        QCOMPARE(page.numberReturned, 15);
        QCOMPARE(page.totalMatches, 42);
    }

    void testUdpJpegExtractionSingleAndFragmented() {
        QByteArray buf;
        const QByteArray fakeHeader(132, '\x11');
        const QByteArray fakeJpeg = QByteArray("\xff\xd8\x01\x02\x03\xff\xd9", 7);

        // Single datagram with Lumix header
        auto frames = LumixProtocol::extractJpegFrames(fakeHeader + fakeJpeg, buf);
        QCOMPARE(frames.size(), 1);
        QCOMPARE(frames[0], fakeJpeg);

        // Fragmented across two datagrams
        auto f1 = LumixProtocol::extractJpegFrames(fakeHeader + fakeJpeg.left(4), buf);
        QCOMPARE(f1.size(), 0);
        auto f2 = LumixProtocol::extractJpegFrames(fakeJpeg.mid(4), buf);
        QCOMPARE(f2.size(), 1);
        QCOMPARE(f2[0], fakeJpeg);
    }

    void testQrGenerator() {
        // Verify pixel-for-pixel ISO/IEC 18004 ECC-L Mask 0 match across versions 1..4
        struct QrCase {
            const char *text;
            int expectedModules;
            const char *expectedSha16;
        };
        const QrCase cases[] = {
            {"http://a:8", 21, "63ee2f8fbc761c3b"},
            {"http://192.168.1.42:8080", 25, "b022dd456c7a8165"},
            {"http://192.168.100.200:8080/gallery?refresh=1", 29, "d002f9d67b7092da"},
            {"http://192.168.100.200:8080/gallery?refresh=1&filter=raw&page=2", 33, "7ecf1acef3bb0550"},
        };
        for (const auto &c : cases) {
            const QImage qr = QrGenerator::encodeToImage(QString::fromUtf8(c.text), 1, 0);
            QVERIFY(!qr.isNull());
            QCOMPARE(qr.width(), c.expectedModules);
            QCOMPARE(qr.height(), c.expectedModules);
            QByteArray bits;
            bits.reserve(c.expectedModules * c.expectedModules);
            for (int y = 0; y < qr.height(); ++y) {
                for (int x = 0; x < qr.width(); ++x) {
                    bits.append(qGray(qr.pixel(x, y)) < 128 ? '1' : '0');
                }
            }
            const QByteArray sha16 = QCryptographicHash::hash(bits, QCryptographicHash::Sha256).toHex().left(16);
            QCOMPARE(sha16, QByteArray(c.expectedSha16));
        }

        // Also check scaled image with quiet zone
        const QImage scaled = QrGenerator::encodeToImage(QStringLiteral("http://192.168.1.42:8080"), 4, 4);
        QCOMPARE(scaled.width(), (25 + 8) * 4);
        QCOMPARE(scaled.height(), (25 + 8) * 4);
    }

    void testCameraDiscoveryHelpers() {
        const QByteArray ssdpReply =
            "HTTP/1.1 200 OK\r\n"
            "CACHE-CONTROL: max-age=1800\r\n"
            "LOCATION: http://192.168.3.152:60606/Server0/ddd\r\n"
            "ST: urn:schemas-upnp-org:device:MediaServer:1\r\n\r\n";
        QCOMPARE(CameraDiscovery::extractSsdpLocation(ssdpReply),
                 QStringLiteral("http://192.168.3.152:60606/Server0/ddd"));

        const QString gh4Ddd = QStringLiteral(
            "<root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device>"
            "<friendlyName>DMC-GH4</friendlyName>"
            "<manufacturer>Panasonic</manufacturer>"
            "<modelName>DMC-GH4</modelName>"
            "</device></root>");
        QString name;
        QVERIFY(CameraDiscovery::parseUpnpDddForLumix(gh4Ddd, name));
        QCOMPARE(name, QStringLiteral("DMC-GH4"));

        const QString nonLumixDdd = QStringLiteral(
            "<root><device><friendlyName>Plex Media Server</friendlyName>"
            "<manufacturer>Plex</manufacturer><modelName>PMS</modelName></device></root>");
        QVERIFY(!CameraDiscovery::parseUpnpDddForLumix(nonLumixDdd, name));

        QVERIFY(CameraDiscovery::isCameraApSubnetIp(QStringLiteral("192.168.54.2")));
        QVERIFY(!CameraDiscovery::isCameraApSubnetIp(QStringLiteral("192.168.3.152")));

        // Last 5 unique IPs, most recent first, deduplicated
        QStringList ips;
        for (const char *ip : {"192.168.54.1", "192.168.3.152", "10.0.0.5", "192.168.1.20", "172.16.0.9", "192.168.1.99"}) {
            ips = CameraDiscovery::updateRecentIpsList(ips, QString::fromLatin1(ip), 5);
        }
        QCOMPARE(ips.size(), 5);
        QCOMPARE(ips.first(), QStringLiteral("192.168.1.99"));
        QVERIFY(!ips.contains(QStringLiteral("192.168.54.1"))); // evicted 6th oldest

        // Re-using an existing IP moves it to the front without duplicating
        ips = CameraDiscovery::updateRecentIpsList(ips, QStringLiteral("192.168.3.152"), 5);
        QCOMPARE(ips.size(), 5);
        QCOMPARE(ips.first(), QStringLiteral("192.168.3.152"));
        QCOMPARE(ips.count(QStringLiteral("192.168.3.152")), 1);
    }

    void testWebBridgeWithMockCamera() {
        LumixClient client;
        client.setMockMode(true);
        client.connectToCamera();
        QVERIFY(client.state().connected);

        WebBridgeServer server(&client);
        QVERIFY(server.start(0, QHostAddress::LocalHost));
        const quint16 port = server.port();
        QVERIFY(port > 0);

        QNetworkAccessManager nam;

        // 1. GET /api/state
        {
            QNetworkReply *r = nam.get(QNetworkRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/api/state").arg(port))));
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            const auto obj = QJsonDocument::fromJson(r->readAll()).object();
            QCOMPARE(obj.value("connected").toBool(), true);
            QCOMPARE(obj.value("mock_mode").toBool(), true);
            r->deleteLater();
        }

        // 2. POST /api/setting
        {
            QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1/api/setting").arg(port)));
            req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
            QNetworkReply *r = nam.post(req, R"({"type":"iso","value":"1600"})");
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            QCOMPARE(client.state().settings.value("iso"), QStringLiteral("1600"));
            r->deleteLater();
        }

        // 3. GET /api/media
        {
            QNetworkReply *r = nam.get(QNetworkRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/api/media").arg(port))));
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            const auto obj = QJsonDocument::fromJson(r->readAll()).object();
            QVERIFY(obj.value("items").toArray().size() >= 5);
            r->deleteLater();
        }

        // 4. GET / (mobile web UI)
        {
            QNetworkReply *r = nam.get(QNetworkRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(port))));
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            QVERIFY(r->readAll().contains("LumiRelay"));
            r->deleteLater();
        }

        // 5. GET /api/media/proxy for .RW2 forces application/octet-stream (not image/jpeg)
        {
            const QUrl proxyUrl(QStringLiteral("http://127.0.0.1:%1/api/media/proxy?download=1&name=P1040214.RW2&url=mock%3A%2F%2Fmedia%2FP1040214.RW2").arg(port));
            QNetworkReply *r = nam.get(QNetworkRequest(proxyUrl));
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            QCOMPARE(r->header(QNetworkRequest::ContentTypeHeader).toString(), QStringLiteral("application/octet-stream"));
            QVERIFY(r->rawHeader("Content-Disposition").contains("P1040214.RW2"));
            r->deleteLater();
        }

        // 6. GET /api/media/check-raw returns available=true for existing RAW and false for missing
        {
            const QUrl okUrl(QStringLiteral("http://127.0.0.1:%1/api/media/check-raw?url=mock%3A%2F%2Fmedia%2FP1040214.RW2").arg(port));
            QNetworkReply *r = nam.get(QNetworkRequest(okUrl));
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            const auto obj = QJsonDocument::fromJson(r->readAll()).object();
            QCOMPARE(obj.value("available").toBool(), true);
            QVERIFY(obj.value("size").toInt() > 0);
            r->deleteLater();
        }
        {
            const QUrl missingUrl(QStringLiteral("http://127.0.0.1:%1/api/media/check-raw?url=mock%3A%2F%2Fmedia%2FDOES_NOT_EXIST.RW2").arg(port));
            QNetworkReply *r = nam.get(QNetworkRequest(missingUrl));
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            const auto obj = QJsonDocument::fromJson(r->readAll()).object();
            QCOMPARE(obj.value("available").toBool(), false);
            r->deleteLater();
        }

        // 7. POST /api/capture invalidates cached media list so new shot appears
        {
            int beforeCount = 0;
            {
                QNetworkReply *r = nam.get(QNetworkRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/api/media").arg(port))));
                QEventLoop loop;
                connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
                loop.exec();
                beforeCount = QJsonDocument::fromJson(r->readAll()).object().value("items").toArray().size();
                r->deleteLater();
            }
            {
                QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1/api/capture").arg(port)));
                req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
                QNetworkReply *r = nam.post(req, "{}");
                QEventLoop loop;
                connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
                loop.exec();
                QCOMPARE(r->error(), QNetworkReply::NoError);
                r->deleteLater();
            }
            {
                QNetworkReply *r = nam.get(QNetworkRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/api/media").arg(port))));
                QEventLoop loop;
                connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
                loop.exec();
                const int afterCount = QJsonDocument::fromJson(r->readAll()).object().value("items").toArray().size();
                QCOMPARE(afterCount, beforeCount + 1);
                r->deleteLater();
            }
        }

        // 8. Invalid Content-Length returns 400 Bad Request
        for (const QByteArray &badLen : {QByteArray("-5"), QByteArray("999999999"), QByteArray("notanumber")}) {
            QTcpSocket sock;
            QEventLoop loop;
            QByteArray resp;
            connect(&sock, &QTcpSocket::readyRead, &loop, [&]() {
                resp.append(sock.readAll());
                if (resp.contains("\r\n\r\n")) {
                    loop.quit();
                }
            });
            connect(&sock, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
            QTimer::singleShot(2000, &loop, &QEventLoop::quit);
            sock.connectToHost(QHostAddress::LocalHost, port);
            connect(&sock, &QTcpSocket::connected, &loop, [&]() {
                sock.write("POST /api/setting HTTP/1.1\r\nHost: localhost\r\nContent-Length: " + badLen + "\r\n\r\n");
                sock.flush();
            });
            loop.exec();
            QVERIFY2(resp.startsWith("HTTP/1.1 400 "), resp.constData());
        }

        // 9. POST /api/focus/position & /api/zoom/position update simulator lens state
        {
            QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1/api/focus/position").arg(port)));
            req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
            QNetworkReply *r = nam.post(req, R"({"position":896})");
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            QCOMPARE(client.state().focusPos, 896);
            r->deleteLater();
        }
        {
            QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1/api/zoom/position").arg(port)));
            req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
            QNetworkReply *r = nam.post(req, R"({"norm":0.5})");
            QEventLoop loop;
            connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(r->error(), QNetworkReply::NoError);
            QVERIFY(qAbs(client.state().zoomNorm - 0.5) < 1e-3);
            r->deleteLater();
        }
    }

    void testCameraSafetyGuards() {
        CameraState st;
        // Disconnected: fail-safe false
        QVERIFY(!st.isManualFocusAllowed());
        QVERIFY(!st.isPowerZoomAllowed());
        QVERIFY(!st.isTouchAfAllowed());

        // Mock mode: allowed
        st.mockMode = true;
        QVERIFY(st.isManualFocusAllowed());
        QVERIFY(st.isPowerZoomAllowed());
        QVERIFY(st.isTouchAfAllowed());

        // Real camera connected in rec mode before curmenu loads: fail-safe false
        // EVEN when menuOptions is pre-populated with defaultGh4Options()!
        st.mockMode = false;
        st.connected = true;
        st.mode = QStringLiteral("rec");
        st.menuOptions = LumixProtocol::defaultGh4Options();
        st.menuLoaded = false;
        QVERIFY(!st.isManualFocusAllowed());
        QVERIFY(!st.isPowerZoomAllowed());
        QVERIFY(!st.isTouchAfAllowed());

        // Once curmenu loads in AF modes: manual focus blocked, touch AF allowed
        st.menuLoaded = true;
        for (const QString &fm : {QStringLiteral("afs"), QStringLiteral("aff"), QStringLiteral("afc")}) {
            st.settings.insert(QStringLiteral("focusmode"), fm);
            QVERIFY(!st.isManualFocusAllowed());
            QVERIFY(st.isTouchAfAllowed());
        }
        QCOMPARE(st.toJson().value(QStringLiteral("touch_af_allowed")).toBool(), true);

        // MF mode in rec: manual focus allowed, touch AF strictly blocked (avoids MF magnify)
        st.settings.insert(QStringLiteral("focusmode"), QStringLiteral("mf"));
        QVERIFY(st.isManualFocusAllowed());
        QVERIFY(!st.isTouchAfAllowed());
        QCOMPARE(st.toJson().value(QStringLiteral("manual_focus_allowed")).toBool(), true);
        QCOMPARE(st.toJson().value(QStringLiteral("touch_af_allowed")).toBool(), false);

        // MF mode in play (gallery): both blocked
        st.mode = QStringLiteral("play");
        QVERIFY(!st.isManualFocusAllowed());
        QVERIFY(!st.isTouchAfAllowed());

        // Fallback when focusmode omitted: only allowed if afmode is disabled in curmenu
        st.mode = QStringLiteral("rec");
        st.settings.remove(QStringLiteral("focusmode"));
        st.menuOptions.insert(QStringLiteral("afmode"), {QStringLiteral("1area")});
        QVERIFY(!st.isManualFocusAllowed());
        QVERIFY(st.isTouchAfAllowed());
        st.disabledSettings.append(QStringLiteral("afmode"));
        QVERIFY(st.isManualFocusAllowed());
        QVERIFY(!st.isTouchAfAllowed());

        // Power zoom guard
        st.powerZoomSupported = true;
        QVERIFY(st.isPowerZoomAllowed());
        QCOMPARE(st.toJson().value(QStringLiteral("power_zoom_allowed")).toBool(), true);
        st.mode = QStringLiteral("play");
        QVERIFY(!st.isPowerZoomAllowed());
    }

    void testNewestFirstPagedMedia() {
        LumixClient client;
        client.setMockMode(true);
        client.connectToCamera();

        QVector<MediaItem> page0, page1, allItems;
        int total0 = -1, total1 = -1;
        connect(&client, &LumixClient::mediaPageReady, this,
                [&](const QVector<MediaItem> &items, int idx, int, int total) {
                    if (idx == 0) { page0 = items; total0 = total; }
                    if (idx == 1) { page1 = items; total1 = total; }
                });
        connect(&client, &LumixClient::mediaListReady, this,
                [&](const QVector<MediaItem> &items) { allItems = items; });

        client.listMedia(0, 100);
        client.listMediaPage(0, 2);
        client.listMediaPage(1, 2);

        QVERIFY(allItems.size() >= 4);
        QCOMPARE(total0, allItems.size());
        QCOMPARE(total1, allItems.size());
        QCOMPARE(page0.size(), 2);
        QCOMPARE(page1.size(), 2);
        // Newest-first order: page 0 matches first two items of allItems, and newest > oldest
        QCOMPARE(page0[0].id, allItems[0].id);
        QCOMPARE(page0[1].id, allItems[1].id);
        QCOMPARE(page1[0].id, allItems[2].id);
        QCOMPARE(page1[1].id, allItems[3].id);
        QVERIFY(page0[0].title > page1[1].title);

        // Capture a new mock photo and verify it becomes index 0 (newest-first!)
        const QString prevNewestId = page0[0].id;
        client.capturePhoto();
        QVector<MediaItem> afterCapture;
        connect(&client, &LumixClient::mediaPageReady, this,
                [&](const QVector<MediaItem> &items, int idx, int, int) {
                    if (idx == 0) afterCapture = items;
                });
        client.listMediaPage(0, 2);
        QCOMPARE(afterCapture.size(), 2);
        QCOMPARE(afterCapture[0].id, QStringLiteral("mock-%1").arg(allItems.size() + 1));
        QCOMPARE(afterCapture[1].id, prevNewestId);
    }

    void testWebSecurityAndMediaUrlGuards() {
        LumixClient client;
        client.setCameraIp(QStringLiteral("192.168.54.1"));
        QVERIFY(client.isAllowedMediaUrl(QUrl(QStringLiteral("http://192.168.54.1:50001/DO1000001.JPG"))));
        QVERIFY(!client.isAllowedMediaUrl(QUrl(QStringLiteral("http://127.0.0.1:8080/api/state"))));
        QVERIFY(!client.isAllowedMediaUrl(QUrl(QStringLiteral("http://localhost:8080/api/state"))));
        QVERIFY(!client.isAllowedMediaUrl(QUrl(QStringLiteral("file:///etc/passwd"))));
        QVERIFY(!client.isAllowedMediaUrl(QUrl(QStringLiteral("https://192.168.54.1/foo"))));
        QVERIFY(!client.isAllowedMediaUrl(QUrl(QStringLiteral("http://10.0.0.1/foo"))));

        client.setMockMode(true);
        client.connectToCamera();
        WebBridgeServer server(&client);
        QVERIFY(server.start(0, QHostAddress::LocalHost));
        const quint16 port = server.port();

        auto rawPost = [&](const QByteArray &reqBytes) -> QByteArray {
            QTcpSocket sock;
            QEventLoop loop;
            QByteArray resp;
            connect(&sock, &QTcpSocket::readyRead, &loop, [&]() { resp.append(sock.readAll()); });
            connect(&sock, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
            QTimer::singleShot(2000, &loop, &QEventLoop::quit);
            sock.connectToHost(QHostAddress::LocalHost, port);
            connect(&sock, &QTcpSocket::connected, &loop, [&]() {
                sock.write(reqBytes);
                sock.flush();
            });
            loop.exec();
            return resp;
        };

        // 1. Cross-origin POST rejected with 403
        const QByteArray xOrigin = rawPost(
            "POST /api/capture HTTP/1.1\r\n"
            "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n"
            "Origin: https://evil.example\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: 2\r\n\r\n{}");
        QVERIFY2(xOrigin.startsWith("HTTP/1.1 403 "), xOrigin.constData());

        // 2. Simple-form text/plain POST rejected with 415
        const QByteArray textPlain = rawPost(
            "POST /api/setting HTTP/1.1\r\n"
            "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n"
            "Content-Type: text/plain\r\n"
            "Content-Length: 28\r\n\r\n{\"type\":\"iso\",\"value\":\"400\"}");
        QVERIFY2(textPlain.startsWith("HTTP/1.1 415 "), textPlain.constData());

        // 3. Malformed JSON rejected with 400
        const QByteArray badJson = rawPost(
            "POST /api/setting HTTP/1.1\r\n"
            "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: 7\r\n\r\n{broken");
        QVERIFY2(badJson.startsWith("HTTP/1.1 400 "), badJson.constData());
    }
};

QTEST_MAIN(LumixTests)
#include "test_lumix.moc"
