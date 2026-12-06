#include "MainWindow.h"
#include "PhoneAccessDialog.h"

#include <QApplication>
#include <QCloseEvent>
#include <QIcon>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>

namespace lumix {

MainWindow::MainWindow(LumixClient *client, WebBridgeServer *webServer, QWidget *parent)
    : QMainWindow(parent), m_client(client), m_webServer(webServer) {
    setWindowTitle(tr("LumiRelay"));
    QIcon brandIcon;
    brandIcon.addFile(QStringLiteral(":/icons/lumirelay-64.png"), QSize(64, 64));
    brandIcon.addFile(QStringLiteral(":/icons/lumirelay-256.png"), QSize(256, 256));
    setWindowIcon(brandIcon);
    resize(1220, 780);

    // Central Tabs: Live View & Gallery
    m_tabs = new QTabWidget(this);
    m_viewfinder = new ViewfinderWidget(m_tabs);
    m_gallery = new GalleryWidget(m_client, m_tabs);

    m_tabs->addTab(m_viewfinder, QIcon::fromTheme(QStringLiteral("camera-video")), tr("Live Monitor"));
    m_tabs->addTab(m_gallery, QIcon::fromTheme(QStringLiteral("folder-pictures")), tr("Gallery && Transfer"));
    setCentralWidget(m_tabs);

    // Right Dock: Camera Controls
    m_controls = new ControlPanelWidget(m_client, this);
    m_controlsDock = new QDockWidget(tr("Camera Controls"), this);
    m_controlsDock->setObjectName(QStringLiteral("CameraControlsDock"));
    m_controlsDock->setWidget(m_controls);
    m_controlsDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    addDockWidget(Qt::RightDockWidgetArea, m_controlsDock);

    // Bottom Dock: Diagnostics (hidden by default)
    m_diagnostics = new DiagnosticsWidget(m_client, this);
    m_diagDock = new QDockWidget(tr("Diagnostics (cam.cgi)"), this);
    m_diagDock->setObjectName(QStringLiteral("DiagnosticsDock"));
    m_diagDock->setWidget(m_diagnostics);
    addDockWidget(Qt::BottomDockWidgetArea, m_diagDock);
    m_diagDock->hide();

    setupMenusAndToolbar();
    setupTrayIcon();

    // Status bar
    m_connStatusLabel = new QLabel(tr("Disconnected"), this);
    m_webStatusLabel = new QLabel(tr("Phone Server: Off"), this);
    statusBar()->addPermanentWidget(m_webStatusLabel);
    statusBar()->addPermanentWidget(m_connStatusLabel);

    // Wire signals
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::onTabChanged);
    connect(m_controls, &ControlPanelWidget::touchShutterToggled,
            m_viewfinder, &ViewfinderWidget::setTouchShutter);
    connect(m_viewfinder, &ViewfinderWidget::touchAfRequested, this,
            [this](double x, double y, bool shoot) {
                if (!m_client) return;
                m_client->touchAf(x, y);
                if (shoot) {
                    m_client->capturePhoto();
                }
            });

    if (m_client) {
        connect(m_client, &LumixClient::stateChanged, this, &MainWindow::onStateChanged);
        connect(m_client, &LumixClient::frameReady, this, [this](const QByteArray &, const QImage &img) {
            m_viewfinder->setFrame(img);
        });
        connect(m_client, &LumixClient::statusMessage, this, [this](const QString &msg) {
            statusBar()->showMessage(msg, 4000);
        });
        connect(m_client, &LumixClient::errorOccurred, this, [this](const QString &err) {
            statusBar()->showMessage(tr("Error: %1").arg(err), 7000);
        });
        onStateChanged(m_client->state());
    }

    if (m_webServer) {
        connect(m_webServer, &WebBridgeServer::runningChanged, this, &MainWindow::updateWebStatus);
        connect(m_webServer, &WebBridgeServer::clientCountChanged, this, &MainWindow::updateWebStatus);
        updateWebStatus();
    }

    m_discovery = new CameraDiscovery(this);
    connect(m_discovery, &CameraDiscovery::statusChanged, this, [this](const QString &msg) {
        statusBar()->showMessage(msg, 5000);
    });
    connect(m_discovery, &CameraDiscovery::finished, this, &MainWindow::onDiscoveryFinished);

    restoreWindowSettings();
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (m_discovery) {
        m_discovery->cancel();
    }
    saveWindowSettings();
    if (m_trayIcon) {
        m_trayIcon->hide();
    }
    if (m_webServer && m_webServer->isRunning()) {
        m_webServer->stop();
    }
    if (m_client) {
        m_client->disconnectFromCamera(true);
    }
    QMainWindow::closeEvent(event);
    qApp->quit();
}

void MainWindow::saveWindowSettings() {
    // Ensure controls dock visibility reflects Live Monitor preference when quitting from Gallery tab
    if (m_tabs && m_tabs->currentIndex() == 1 && m_controlsDock) {
        m_controlsDock->setVisible(m_controlsVisibleInLive);
    }
    QSettings s;
    s.beginGroup(QStringLiteral("MainWindow"));
    s.setValue(QStringLiteral("geometry"), saveGeometry());
    s.setValue(QStringLiteral("windowState"), saveState());
    if (m_ipCombo && !m_ipCombo->currentText().trimmed().isEmpty()) {
        const QString curIp = m_ipCombo->currentText().trimmed();
        m_recentIps = CameraDiscovery::updateRecentIpsList(m_recentIps, curIp, 5);
        s.setValue(QStringLiteral("cameraIp"), curIp);
    }
    s.setValue(QStringLiteral("recentCameraIps"), m_recentIps);
    if (m_hudAction) s.setValue(QStringLiteral("showHud"), m_hudAction->isChecked());
    if (m_gridAction) s.setValue(QStringLiteral("showGrid"), m_gridAction->isChecked());
    if (m_histAction) s.setValue(QStringLiteral("showHistogram"), m_histAction->isChecked());
    if (m_peakAction) s.setValue(QStringLiteral("focusPeaking"), m_peakAction->isChecked());
    s.endGroup();

    if (m_gallery) {
        m_gallery->saveSettings();
    }
}

void MainWindow::restoreWindowSettings() {
    QSettings s;
    s.beginGroup(QStringLiteral("MainWindow"));
    if (s.contains(QStringLiteral("geometry"))) {
        restoreGeometry(s.value(QStringLiteral("geometry")).toByteArray());
    }
    if (s.contains(QStringLiteral("windowState"))) {
        restoreState(s.value(QStringLiteral("windowState")).toByteArray());
    }
    if (m_controlsDock) {
        m_controlsVisibleInLive = m_controlsDock->isVisible();
    }

    QStringList savedRecent = s.value(QStringLiteral("recentCameraIps")).toStringList();
    const QString savedIp = s.value(QStringLiteral("cameraIp")).toString().trimmed();
    if (!savedIp.isEmpty() && !savedRecent.contains(savedIp)) {
        savedRecent = CameraDiscovery::updateRecentIpsList(savedRecent, savedIp, 5);
    }
    const QString cliIp = m_client ? m_client->cameraIp().trimmed() : QString();
    if (!cliIp.isEmpty() && cliIp != QLatin1String("192.168.54.1")) {
        savedRecent = CameraDiscovery::updateRecentIpsList(savedRecent, cliIp, 5);
    }
    if (savedRecent.isEmpty()) {
        savedRecent.append(QStringLiteral("192.168.54.1"));
    }
    m_recentIps = savedRecent.mid(0, 5);
    syncIpComboItems();

    if (m_hudAction) m_hudAction->setChecked(s.value(QStringLiteral("showHud"), true).toBool());
    if (m_gridAction) m_gridAction->setChecked(s.value(QStringLiteral("showGrid"), true).toBool());
    if (m_histAction) m_histAction->setChecked(s.value(QStringLiteral("showHistogram"), true).toBool());
    if (m_peakAction) m_peakAction->setChecked(s.value(QStringLiteral("focusPeaking"), false).toBool());
    s.endGroup();
}

void MainWindow::recordRecentIp(const QString &ip) {
    const QString cleaned = ip.trimmed();
    if (cleaned.isEmpty()) {
        return;
    }
    m_recentIps = CameraDiscovery::updateRecentIpsList(m_recentIps, cleaned, 5);
    syncIpComboItems();

    QSettings s;
    s.beginGroup(QStringLiteral("MainWindow"));
    s.setValue(QStringLiteral("cameraIp"), cleaned);
    s.setValue(QStringLiteral("recentCameraIps"), m_recentIps);
    s.endGroup();
}

void MainWindow::syncIpComboItems() {
    if (!m_ipCombo) {
        return;
    }
    m_ipCombo->blockSignals(true);
    m_ipCombo->clear();
    m_ipCombo->addItems(m_recentIps);
    if (!m_recentIps.isEmpty()) {
        m_ipCombo->setCurrentIndex(0);
        m_ipCombo->setEditText(m_recentIps.first());
    }
    m_ipCombo->blockSignals(false);
}

void MainWindow::setupMenusAndToolbar() {
    auto *tb = addToolBar(tr("Main Toolbar"));
    tb->setObjectName(QStringLiteral("MainToolBar"));
    tb->setMovable(false);
    tb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    tb->addWidget(new QLabel(tr(" Camera IP: "), tb));
    m_ipCombo = new QComboBox(tb);
    m_ipCombo->setEditable(true);
    m_ipCombo->setInsertPolicy(QComboBox::NoInsert);
    m_ipCombo->setMinimumWidth(145);
    m_ipCombo->setMaximumWidth(175);
    m_ipCombo->setToolTip(tr("Enter a camera IP address or pick from the last 5 used IPs"));
    if (m_ipCombo->lineEdit()) {
        m_ipCombo->lineEdit()->setPlaceholderText(QStringLiteral("192.168.54.1"));
        connect(m_ipCombo->lineEdit(), &QLineEdit::returnPressed, this, &MainWindow::onConnectClicked);
    }
    tb->addWidget(m_ipCombo);

    m_discoverAction = tb->addAction(QIcon::fromTheme(QStringLiteral("edit-find")), tr("Discover"));
    m_discoverAction->setToolTip(tr("Search for Lumix cameras on the camera Wi-Fi AP, local network (UPnP), or recent subnets"));
    connect(m_discoverAction, &QAction::triggered, this, &MainWindow::onDiscoverClicked);

    m_connectAction = tb->addAction(QIcon::fromTheme(QStringLiteral("network-connect")), tr("Connect"));
    connect(m_connectAction, &QAction::triggered, this, &MainWindow::onConnectClicked);

    m_streamAction = tb->addAction(QIcon::fromTheme(QStringLiteral("media-playback-start")), tr("Live View"));
    m_streamAction->setCheckable(true);
    connect(m_streamAction, &QAction::triggered, this, [this](bool checked) {
        if (!m_client) return;
        if (checked) {
            m_client->startLiveView();
        } else {
            m_client->stopLiveView();
        }
    });

    tb->addSeparator();

    m_phoneAction = tb->addAction(QIcon::fromTheme(QStringLiteral("network-server")), tr("Phone Web UI"));
    connect(m_phoneAction, &QAction::triggered, this, &MainWindow::onOpenPhoneDialog);

    // Simulator action lives under the Camera menu (not on the top toolbar)
    m_mockAction = new QAction(QIcon::fromTheme(QStringLiteral("applications-engineering")), tr("Simulator"), this);
    m_mockAction->setCheckable(true);
    m_mockAction->setChecked(m_client && m_client->isMockMode());
    connect(m_mockAction, &QAction::toggled, this, [this](bool checked) {
        if (!m_client) return;
        m_client->setMockMode(checked);
        if (checked) {
            m_client->connectToCamera();
        }
    });

    // Menus (standard KDE structure)
    auto *cameraMenu = menuBar()->addMenu(tr("&Camera"));
    cameraMenu->addAction(m_discoverAction);
    cameraMenu->addAction(m_connectAction);
    cameraMenu->addAction(m_streamAction);
    cameraMenu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), tr("Refresh Menu && State"), this, [this]() {
        if (m_client) {
            m_client->refreshState();
            m_client->refreshMenu();
        }
    });
    cameraMenu->addSeparator();
    cameraMenu->addAction(m_mockAction);
    cameraMenu->addSeparator();
    cameraMenu->addAction(QIcon::fromTheme(QStringLiteral("application-exit")), tr("&Quit"), this, &QWidget::close, QKeySequence::Quit);

    auto *viewMenu = menuBar()->addMenu(tr("&View"));
    m_hudAction = viewMenu->addAction(tr("Show Viewfinder HUD"));
    m_hudAction->setCheckable(true);
    m_hudAction->setChecked(true);
    connect(m_hudAction, &QAction::toggled, m_viewfinder, &ViewfinderWidget::setShowHud);

    m_gridAction = viewMenu->addAction(tr("Rule-of-Thirds Grid"));
    m_gridAction->setCheckable(true);
    m_gridAction->setChecked(true);
    connect(m_gridAction, &QAction::toggled, m_viewfinder, &ViewfinderWidget::setShowGrid);

    m_histAction = viewMenu->addAction(tr("Live Histogram"));
    m_histAction->setCheckable(true);
    m_histAction->setChecked(true);
    connect(m_histAction, &QAction::toggled, m_viewfinder, &ViewfinderWidget::setShowHistogram);

    m_peakAction = viewMenu->addAction(tr("Focus Peaking"));
    m_peakAction->setCheckable(true);
    m_peakAction->setChecked(false);
    connect(m_peakAction, &QAction::toggled, m_viewfinder, &ViewfinderWidget::setFocusPeaking);

    viewMenu->addSeparator();
    viewMenu->addAction(m_controlsDock->toggleViewAction());
    viewMenu->addAction(m_diagDock->toggleViewAction());

    auto *phoneMenu = menuBar()->addMenu(tr("&Phone"));
    phoneMenu->addAction(m_phoneAction);
}

void MainWindow::setupTrayIcon() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }
    m_trayIcon = new QSystemTrayIcon(windowIcon(), this);
    m_trayIcon->setToolTip(tr("LumiRelay — Lumix Remote Control"));

    auto *trayMenu = new QMenu(this);
    trayMenu->addAction(windowIcon(), tr("Show / Hide LumiRelay"), this, [this]() {
        if (isVisible() && !isMinimized()) {
            hide();
        } else {
            showNormal();
            raise();
        }
    });
    trayMenu->addSeparator();
    trayMenu->addAction(m_connectAction);
    trayMenu->addAction(m_phoneAction);
    trayMenu->addSeparator();
    trayMenu->addAction(QIcon::fromTheme(QStringLiteral("application-exit")), tr("Quit"), this, &QWidget::close);

    m_trayIcon->setContextMenu(trayMenu);
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            if (isVisible() && !isMinimized()) {
                hide();
            } else {
                showNormal();
                raise();
            }
        }
    });
    m_trayIcon->show();
}

void MainWindow::onConnectClicked() {
    if (!m_client) {
        return;
    }
    if (m_client->state().connected) {
        m_client->disconnectFromCamera();
    } else {
        const QString ip = m_ipCombo ? m_ipCombo->currentText().trimmed() : QStringLiteral("192.168.54.1");
        if (!ip.isEmpty()) {
            recordRecentIp(ip);
        }
        m_client->connectToCamera(ip);
    }
}

void MainWindow::onDiscoverClicked() {
    if (!m_discovery) {
        return;
    }
    if (m_discovery->isRunning()) {
        m_discovery->cancel();
        m_discoverAction->setText(tr("Discover"));
        statusBar()->showMessage(tr("Camera discovery cancelled."), 3000);
        return;
    }
    m_discoverAction->setText(tr("Searching..."));
    QStringList probeList = m_recentIps;
    if (m_ipCombo && !m_ipCombo->currentText().trimmed().isEmpty()) {
        probeList = CameraDiscovery::updateRecentIpsList(probeList, m_ipCombo->currentText().trimmed(), 6);
    }
    m_discovery->startDiscovery(probeList);
}

void MainWindow::onDiscoveryFinished(const QVector<DiscoveredCamera> &cameras) {
    if (m_discoverAction) {
        m_discoverAction->setText(tr("Discover"));
    }
    if (cameras.isEmpty()) {
        statusBar()->showMessage(tr("No Lumix cameras found. Make sure the camera's Wi-Fi is enabled."), 6000);
        return;
    }
    if (cameras.size() == 1) {
        const DiscoveredCamera &cam = cameras.first();
        recordRecentIp(cam.ip);
        statusBar()->showMessage(tr("Found %1 at %2 (%3)").arg(cam.name, cam.ip, cam.source), 6000);
        return;
    }

    QStringList labels;
    for (const DiscoveredCamera &cam : cameras) {
        labels.append(QStringLiteral("%1 — %2 (%3)").arg(cam.name, cam.ip, cam.source));
    }
    bool ok = false;
    const QString picked = QInputDialog::getItem(
        this, tr("Select Lumix Camera"), tr("Multiple Lumix cameras were discovered:"), labels, 0, false, &ok);
    if (ok) {
        const int idx = labels.indexOf(picked);
        if (idx >= 0 && idx < cameras.size()) {
            const DiscoveredCamera &cam = cameras[idx];
            recordRecentIp(cam.ip);
            statusBar()->showMessage(tr("Selected %1 at %2").arg(cam.name, cam.ip), 5000);
        }
    }
}

void MainWindow::onStateChanged(const CameraState &state) {
    m_viewfinder->setCameraState(state);
    m_controls->updateFromState(state);

    m_connectAction->setText(state.connected ? tr("Disconnect") : tr("Connect"));
    m_connectAction->setIcon(QIcon::fromTheme(state.connected ? QStringLiteral("network-disconnect")
                                                              : QStringLiteral("network-connect")));
    m_streamAction->setChecked(state.streaming);
    m_mockAction->blockSignals(true);
    m_mockAction->setChecked(state.mockMode);
    m_mockAction->blockSignals(false);

    if (state.connected) {
        m_connStatusLabel->setText(tr("%1 (%2)")
                                       .arg(state.mockMode ? tr("Camera Simulator") : tr("Camera Connected"),
                                            state.cameraIp));
    } else {
        m_connStatusLabel->setText(tr("Disconnected"));
    }
}

void MainWindow::onTabChanged(int index) {
    if (m_controlsDock) {
        if (index == 1) {
            m_controlsVisibleInLive = m_controlsDock->isVisible();
            m_controlsDock->hide();
        } else {
            m_controlsDock->setVisible(m_controlsVisibleInLive);
        }
    }

    if (!m_client || !m_client->state().connected) {
        return;
    }
    if (index == 1) {
        m_gallery->refreshGallery();
    } else if (index == 0) {
        m_client->startLiveView();
    }
}

void MainWindow::onOpenPhoneDialog() {
    PhoneAccessDialog dlg(m_webServer, this);
    dlg.exec();
}

void MainWindow::updateWebStatus() {
    if (!m_webServer || !m_webServer->isRunning()) {
        m_webStatusLabel->setText(tr("Phone Server: Off"));
        return;
    }
    const QStringList urls = m_webServer->localUrls();
    m_webStatusLabel->setText(tr("Phone Server: %1").arg(urls.isEmpty() ? tr("Running") : urls.first()));
}

} // namespace lumix
