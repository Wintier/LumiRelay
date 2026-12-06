#pragma once

#include "../core/CameraDiscovery.h"
#include "../core/LumixClient.h"
#include "../web/WebBridgeServer.h"
#include "ControlPanelWidget.h"
#include "DiagnosticsWidget.h"
#include "GalleryWidget.h"
#include "ViewfinderWidget.h"

#include <QAction>
#include <QComboBox>
#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QStringList>
#include <QSystemTrayIcon>
#include <QTabWidget>

namespace lumix {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(
        LumixClient *client,
        WebBridgeServer *webServer,
        QWidget *parent = nullptr);

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onConnectClicked();
    void onDiscoverClicked();
    void onDiscoveryFinished(const QVector<lumix::DiscoveredCamera> &cameras);
    void onStateChanged(const lumix::CameraState &state);
    void onTabChanged(int index);
    void onOpenPhoneDialog();
    void updateWebStatus();

private:
    void setupMenusAndToolbar();
    void setupTrayIcon();
    void saveWindowSettings();
    void restoreWindowSettings();
    void recordRecentIp(const QString &ip);
    void syncIpComboItems();

    LumixClient *m_client = nullptr;
    WebBridgeServer *m_webServer = nullptr;
    CameraDiscovery *m_discovery = nullptr;

    QTabWidget *m_tabs = nullptr;
    ViewfinderWidget *m_viewfinder = nullptr;
    ControlPanelWidget *m_controls = nullptr;
    GalleryWidget *m_gallery = nullptr;
    DiagnosticsWidget *m_diagnostics = nullptr;

    QDockWidget *m_controlsDock = nullptr;
    QDockWidget *m_diagDock = nullptr;

    QComboBox *m_ipCombo = nullptr;
    QStringList m_recentIps;
    QAction *m_discoverAction = nullptr;
    QAction *m_connectAction = nullptr;
    QAction *m_streamAction = nullptr;
    QAction *m_mockAction = nullptr;
    QAction *m_phoneAction = nullptr;
    QAction *m_hudAction = nullptr;
    QAction *m_gridAction = nullptr;
    QAction *m_histAction = nullptr;
    QAction *m_peakAction = nullptr;

    QLabel *m_connStatusLabel = nullptr;
    QLabel *m_webStatusLabel = nullptr;
    QSystemTrayIcon *m_trayIcon = nullptr;
    bool m_controlsVisibleInLive = true;
};

} // namespace lumix
