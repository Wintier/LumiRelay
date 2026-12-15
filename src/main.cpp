#include "core/CameraTypes.h"
#include "core/LumixClient.h"
#include "ui/MainWindow.h"
#include "web/WebBridgeServer.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QStyleFactory>
#include <iostream>

static void initAppResources() {
    Q_INIT_RESOURCE(resources);
}

namespace {
QtMessageHandler g_prevHandler = nullptr;

void filteredMessageHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg) {
    if (type == QtWarningMsg && msg.contains(QLatin1String("Wayland does not support QWindow::requestActivate"))) {
        return;
    }
    if (g_prevHandler) {
        g_prevHandler(type, ctx, msg);
    } else {
        std::cerr << msg.toStdString() << std::endl;
    }
}
} // namespace

int main(int argc, char *argv[]) {
    g_prevHandler = qInstallMessageHandler(filteredMessageHandler);

    // Inside an AppImage, KDEPlasmaPlatformTheme's native KFileDialog looks for
    // unbundled KIO worker plugins ("Unknown protocol 'file'"). Use Qt's built-in
    // Breeze-styled file dialog instead; keep native dialogs on normal installs.
    if (!qEnvironmentVariableIsEmpty("APPIMAGE")) {
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    }

    QApplication app(argc, argv);
    initAppResources();
    app.setApplicationName(QStringLiteral("lumirelay"));
    app.setApplicationDisplayName(QStringLiteral("LumiRelay"));
#ifdef LUMIRELAY_VERSION
    app.setApplicationVersion(QStringLiteral(LUMIRELAY_VERSION));
#else
    app.setApplicationVersion(QStringLiteral("0.1.1"));
#endif
    app.setOrganizationName(QStringLiteral("LumiRelay"));
    QGuiApplication::setDesktopFileName(QStringLiteral("lumirelay"));

    QIcon appIcon;
    appIcon.addFile(QStringLiteral(":/icons/lumirelay-64.png"), QSize(64, 64));
    appIcon.addFile(QStringLiteral(":/icons/lumirelay-256.png"), QSize(256, 256));
    app.setWindowIcon(appIcon);

    qRegisterMetaType<lumix::MediaItem>("lumix::MediaItem");
    qRegisterMetaType<lumix::CameraState>("lumix::CameraState");

    // Prefer KDE Breeze style when installed and no explicit style override was given
    if (qEnvironmentVariableIsEmpty("QT_STYLE_OVERRIDE")) {
        const QStringList styles = QStyleFactory::keys();
        if (styles.contains(QStringLiteral("Breeze"), Qt::CaseInsensitive)) {
            app.setStyle(QStringLiteral("Breeze"));
        }
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Native KDE/Qt remote control & image transfer for Panasonic Lumix GH4"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption ipOpt({QStringLiteral("c"), QStringLiteral("camera-ip")},
                             QStringLiteral("GH4 IP address (default: 192.168.54.1)"),
                             QStringLiteral("ip"), QStringLiteral("192.168.54.1"));
    QCommandLineOption udpOpt({QStringLiteral("u"), QStringLiteral("udp-port")},
                              QStringLiteral("Local UDP port for live view (default: 49152)"),
                              QStringLiteral("port"), QStringLiteral("49152"));
    QCommandLineOption webPortOpt({QStringLiteral("p"), QStringLiteral("web-port")},
                                  QStringLiteral("Port for embedded phone web server (default: 8080)"),
                                  QStringLiteral("port"), QStringLiteral("8080"));
    QCommandLineOption webStartOpt(QStringLiteral("web-autostart"),
                                   QStringLiteral("Automatically start the local phone web server on launch"));
    QCommandLineOption mockOpt(QStringLiteral("mock"),
                               QStringLiteral("Run in offline GH4 simulator mode for testing"));
    parser.addOption(ipOpt);
    parser.addOption(udpOpt);
    parser.addOption(webPortOpt);
    parser.addOption(webStartOpt);
    parser.addOption(mockOpt);
    parser.process(app);

    lumix::LumixClient client;
    client.setCameraIp(parser.value(ipOpt));
    bool okUdp = false;
    const quint16 udpPort = parser.value(udpOpt).toUShort(&okUdp);
    if (!okUdp || udpPort == 0) {
        std::cerr << "Invalid --udp-port (must be 1..65535); using default 49152" << std::endl;
    } else {
        client.setUdpPort(udpPort);
    }

    lumix::WebBridgeServer webServer(&client);
    if (parser.isSet(webStartOpt)) {
        bool okWeb = false;
        const quint16 wport = parser.value(webPortOpt).toUShort(&okWeb);
        if (!okWeb || wport == 0) {
            std::cerr << "Invalid --web-port (must be 1..65535)" << std::endl;
        } else if (webServer.start(wport)) {
            std::cout << "Phone Web UI listening on: "
                      << webServer.localUrls().join(QStringLiteral(", ")).toStdString()
                      << std::endl;
        } else {
            std::cerr << "Failed to start Phone Web UI on port " << wport << ": "
                      << webServer.lastError().toStdString() << std::endl;
        }
    }

    lumix::MainWindow window(&client, &webServer);
    if (parser.isSet(mockOpt)) {
        client.setMockMode(true);
        client.connectToCamera();
    }
    window.show();
    return app.exec();
}
