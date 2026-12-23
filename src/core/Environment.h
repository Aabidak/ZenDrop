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

struct RuntimeEnvironment {
    QString distroId;
    QString distroPretty;
    QString desktopEnvironment; // XFCE | Hyprland | KDE | GNOME | Unknown
    QString displayServer;      // wayland | x11 | headless
    QString compositor;         // Hyprland | xfwm4 | Unknown
    bool x11Composited = false;
    bool waylandLayerShellAvailable = false;
    bool caelestiaDetected = false;
    QString overlayMode;        // wayland-layer-shell | x11-composited | notification-fallback
    QList<MonitorInfo> monitors;
};

class EnvironmentDetector {
public:
    static RuntimeEnvironment detect(bool hasGuiApp = true);
    static QJsonObject toJson(const RuntimeEnvironment& env);

    static bool isX11Composited();
    static bool isWaylandLayerShellLibraryPresent();
    static bool isSessionLocked();
    static bool isFullscreenActive(const QString& displayServer, const QString& desktopEnv);
    static bool isDoNotDisturbActive(const QString& desktopEnv, bool caelestiaDetected);
    static QStringList localLanAddresses(const QString& preferredInterface = {});
    static QString primaryLanAddress(const QString& preferredInterface = {});
};

} // namespace zendrop
