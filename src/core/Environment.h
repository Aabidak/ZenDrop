#pragma once

#include <QJsonObject>
#include <QList>
#include <QRect>
#include <QString>
#include <QStringList>

namespace zendrop {

struct MonitorInfo {
    QString name;
    QRect geometry;
    double refreshRate = 60.0;
    double scale = 1.0;
    bool primary = false;
};

struct WaylandProtocolCaps {
    bool connected = false;
    bool layerShellProtocol = false;    // zwlr_layer_shell_v1 advertised by compositor
    bool layerShellLibrary = false;     // libLayerShellQtInterface.so.6 loadable
    bool screencopyProtocol = false;    // zwlr_screencopy_manager_v1 advertised by compositor
    bool kdeBlurProtocol = false;       // org_kde_kwin_blur_manager advertised by compositor
    bool cosmicScreencopy = false;      // zcosmic_screencopy_manager_v1 / ext_image_copy_capture_manager_v1
};

struct RuntimeEnvironment {
    QString distroId;
    QString distroPretty;
    QString desktopId;          // xfce | hyprland | kde | gnome | i3 | sway | mate | lxde | lxqt | cinnamon | enlightenment | cosmic | headless | generic
    QString desktopEnvironment; // XFCE | Hyprland | KDE Plasma | GNOME | i3 | Sway | MATE | LXDE | LXQt | Cinnamon | Enlightenment | COSMIC | Headless CLI | Generic X11/Wayland
    QString displayServer;      // wayland | x11 | headless
    QString compositor;         // Hyprland | xfwm4 | KWin | Mutter | i3 | Sway | Marco | Openbox | Muffin | Enlightenment | cosmic-comp | ...
    bool x11Composited = false;
    bool x11NativeBlur = false;
    bool x11SystemTrayAvailable = false;
    bool sniTrayAvailable = false;
    bool trayAvailable = false;
    bool notificationsAvailable = false;
    bool notificationActionsSupported = false;
    bool waylandLayerShellAvailable = false;
    bool waylandScreencopyAvailable = false;
    bool waylandNativeBlurAvailable = false;
    bool caelestiaDetected = false;
    QString overlayMode;        // wayland-layer-shell | x11-composited | notification-fallback | headless
    QString visualTier;         // TIER_A | TIER_B | TIER_C | HEADLESS
    QString visualTierReason;
    QList<MonitorInfo> monitors;
};

class EnvironmentDetector {
public:
    static RuntimeEnvironment detect(bool hasGuiApp = true);
    static QJsonObject toJson(const RuntimeEnvironment& env);

    static WaylandProtocolCaps probeWaylandProtocols();
    static QString detectX11WindowManagerName();
    static bool isX11Composited();
    static bool isX11SystemTrayAvailable();
    static bool isX11NativeBlurSupported();
    static bool isWaylandLayerShellLibraryPresent();

    // Screen-lock privacy check: sets *reliableOut = true when lock state was authoritatively determined.
    static bool isSessionLocked(bool* reliableOut = nullptr);
    static bool isSessionLockedOrUnknown();
    static bool isSnapshotAllowedByLockPolicy();
    static bool isFullscreenActive(const QString& displayServer, const QString& desktopId);
    static bool isDoNotDisturbActive(const QString& desktopId, bool caelestiaDetected);
    static QStringList localLanAddresses(const QString& preferredInterface = {});
    static QString primaryLanAddress(const QString& preferredInterface = {});
};

} // namespace zendrop
