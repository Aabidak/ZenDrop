#include "Environment.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAddressEntry>
#include <QNetworkInterface>
#include <QProcess>
#include <QScreen>
#include <QLocalSocket>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <dlfcn.h>

namespace zendrop {

bool EnvironmentDetector::isX11Composited() {
    const QByteArray dispEnv = qgetenv("DISPLAY");
    if (dispEnv.isEmpty())
        return false;
    Display* dpy = XOpenDisplay(dispEnv.constData());
    if (!dpy)
        return false;
    const int screen = DefaultScreen(dpy);
    const QByteArray atomName = QStringLiteral("_NET_WM_CM_S%1").arg(screen).toLatin1();
    Atom cmAtom = XInternAtom(dpy, atomName.constData(), False);
    Window owner = XGetSelectionOwner(dpy, cmAtom);
    XCloseDisplay(dpy);
    return owner != None;
}

bool EnvironmentDetector::isWaylandLayerShellLibraryPresent() {
    void* handle = ::dlopen("libLayerShellQtInterface.so.6", RTLD_LAZY | RTLD_NOLOAD);
    if (handle) {
        ::dlclose(handle);
        return true;
    }
    handle = ::dlopen("libLayerShellQtInterface.so.6", RTLD_LAZY);
    if (handle) {
        ::dlclose(handle);
        return true;
    }
    return false;
}

RuntimeEnvironment EnvironmentDetector::detect(bool hasGuiApp) {
    RuntimeEnvironment env;

    // 1. Distribution info from /etc/os-release (informational only; never brittle gating)
    QFile osRel(QStringLiteral("/etc/os-release"));
    if (osRel.open(QIODevice::ReadOnly | QIODevice::Text)) {
        while (!osRel.atEnd()) {
            const QString line = QString::fromUtf8(osRel.readLine()).trimmed();
            if (line.startsWith(QLatin1String("ID=")))
                env.distroId = line.mid(3).remove(QLatin1Char('"'));
            else if (line.startsWith(QLatin1String("PRETTY_NAME=")))
                env.distroPretty = line.mid(12).remove(QLatin1Char('"'));
        }
    }
    if (env.distroId.isEmpty()) env.distroId = QStringLiteral("linux");
    if (env.distroPretty.isEmpty()) env.distroPretty = QStringLiteral("Linux");

    // 2. Display server detection
    const QString xdgSessionType = qEnvironmentVariable("XDG_SESSION_TYPE").toLower();
    const bool hasWayland = !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty();
    const bool hasX11 = !qEnvironmentVariable("DISPLAY").isEmpty();
    const QString qtPlat = hasGuiApp ? QGuiApplication::platformName().toLower() : QString();

    if (qtPlat.contains(QLatin1String("wayland")) || (hasWayland && xdgSessionType != QLatin1String("x11"))) {
        env.displayServer = QStringLiteral("wayland");
    } else if (qtPlat.contains(QLatin1String("xcb")) || hasX11) {
        env.displayServer = QStringLiteral("x11");
    } else {
        env.displayServer = QStringLiteral("headless");
    }

    // 3. Desktop environment & compositor detection
    const QString xdgDe = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    const QString hyprSig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (!hyprSig.isEmpty() || xdgDe.contains(QLatin1String("Hyprland"), Qt::CaseInsensitive)) {
        env.desktopEnvironment = QStringLiteral("Hyprland");
        env.compositor = QStringLiteral("Hyprland");
    } else if (xdgDe.contains(QLatin1String("XFCE"), Qt::CaseInsensitive)) {
        env.desktopEnvironment = QStringLiteral("XFCE");
        env.compositor = QStringLiteral("xfwm4");
    } else if (!xdgDe.isEmpty()) {
        env.desktopEnvironment = xdgDe;
        env.compositor = xdgDe;
    } else {
        env.desktopEnvironment = QStringLiteral("Unknown");
        env.compositor = QStringLiteral("Unknown");
    }

    // 4. Caelestia theme/shell presence (optional integration)
    const QString caelestiaScheme = QDir::homePath() + QStringLiteral("/.local/state/caelestia/scheme.json");
    env.caelestiaDetected = QFileInfo::exists(caelestiaScheme);

    // 5. Overlay capabilities
    if (env.displayServer == QLatin1String("wayland")) {
        env.waylandLayerShellAvailable = isWaylandLayerShellLibraryPresent();
        env.overlayMode = env.waylandLayerShellAvailable
            ? QStringLiteral("wayland-layer-shell")
            : QStringLiteral("wayland-toplevel-fallback");
    } else if (env.displayServer == QLatin1String("x11")) {
        env.x11Composited = isX11Composited();
        env.overlayMode = env.x11Composited
            ? QStringLiteral("x11-composited")
            : QStringLiteral("notification-fallback");
    } else {
        env.overlayMode = QStringLiteral("headless");
    }

    // 6. Monitors
    if (hasGuiApp && qApp) {
        QScreen* prim = QGuiApplication::primaryScreen();
        for (QScreen* s : QGuiApplication::screens()) {
            MonitorInfo m;
            m.name = s->name();
            m.geometry = s->geometry();
            m.refreshRate = s->refreshRate();
            m.scale = s->devicePixelRatio();
            m.primary = (s == prim);
            env.monitors.append(m);
        }
    }
    return env;
}

QJsonObject EnvironmentDetector::toJson(const RuntimeEnvironment& env) {
    QJsonObject o;
    o[QStringLiteral("distroId")] = env.distroId;
    o[QStringLiteral("distroPretty")] = env.distroPretty;
    o[QStringLiteral("desktopEnvironment")] = env.desktopEnvironment;
    o[QStringLiteral("displayServer")] = env.displayServer;
    o[QStringLiteral("compositor")] = env.compositor;
    o[QStringLiteral("x11Composited")] = env.x11Composited;
    o[QStringLiteral("waylandLayerShellAvailable")] = env.waylandLayerShellAvailable;
    o[QStringLiteral("caelestiaDetected")] = env.caelestiaDetected;
    o[QStringLiteral("overlayMode")] = env.overlayMode;
    QJsonArray mons;
    for (const auto& m : env.monitors) {
        QJsonObject mo;
        mo[QStringLiteral("name")] = m.name;
        mo[QStringLiteral("width")] = m.geometry.width();
        mo[QStringLiteral("height")] = m.geometry.height();
        mo[QStringLiteral("x")] = m.geometry.x();
        mo[QStringLiteral("y")] = m.geometry.y();
        mo[QStringLiteral("refreshRate")] = m.refreshRate;
        mo[QStringLiteral("scale")] = m.scale;
        mo[QStringLiteral("primary")] = m.primary;
        mons.append(mo);
    }
    o[QStringLiteral("monitors")] = mons;
    return o;
}

bool EnvironmentDetector::isSessionLocked() {
    const QString sid = qEnvironmentVariable("XDG_SESSION_ID");
    if (!sid.isEmpty()) {
        QDBusInterface mgr(QStringLiteral("org.freedesktop.login1"),
                           QStringLiteral("/org/freedesktop/login1"),
                           QStringLiteral("org.freedesktop.login1.Manager"),
                           QDBusConnection::systemBus());
        if (mgr.isValid()) {
            QDBusReply<QDBusObjectPath> reply = mgr.call(QStringLiteral("GetSession"), sid);
            if (reply.isValid()) {
                QDBusInterface sess(QStringLiteral("org.freedesktop.login1"),
                                    reply.value().path(),
                                    QStringLiteral("org.freedesktop.login1.Session"),
                                    QDBusConnection::systemBus());
                if (sess.isValid() && sess.property("LockedHint").toBool())
                    return true;
            }
        }
    }
    return false;
}

bool EnvironmentDetector::isFullscreenActive(const QString& displayServer, const QString& desktopEnv) {
    if (desktopEnv == QLatin1String("Hyprland")) {
        const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
        const QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR");
        if (!sig.isEmpty() && !rt.isEmpty()) {
            QLocalSocket sock;
            sock.connectToServer(rt + QStringLiteral("/hypr/") + sig + QStringLiteral("/.socket.sock"));
            if (sock.waitForConnected(80)) {
                sock.write("j/activewindow");
                sock.flush();
                if (sock.waitForReadyRead(100)) {
                    const QJsonDocument doc = QJsonDocument::fromJson(sock.readAll());
                    if (doc.isObject()) {
                        const int fs = doc.object().value(QStringLiteral("fullscreen")).toInt(0);
                        return fs > 0;
                    }
                }
            }
        }
        return false;
    }

    if (displayServer == QLatin1String("x11")) {
        const QByteArray dispEnv = qgetenv("DISPLAY");
        if (dispEnv.isEmpty()) return false;
        Display* dpy = XOpenDisplay(dispEnv.constData());
        if (!dpy) return false;
        bool isFs = false;
        Atom activeAtom = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", True);
        Atom stateAtom = XInternAtom(dpy, "_NET_WM_STATE", True);
        Atom fsAtom = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", True);
        if (activeAtom != None && stateAtom != None && fsAtom != None) {
            Atom type{};
            int fmt = 0;
            unsigned long nitems = 0, after = 0;
            unsigned char* data = nullptr;
            if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), activeAtom, 0, 1, False,
                                   XA_WINDOW, &type, &fmt, &nitems, &after, &data) == Success && data && nitems >= 1) {
                Window activeWin = *reinterpret_cast<Window*>(data);
                XFree(data);
                data = nullptr;
                if (activeWin != None &&
                    XGetWindowProperty(dpy, activeWin, stateAtom, 0, 32, False,
                                       XA_ATOM, &type, &fmt, &nitems, &after, &data) == Success && data) {
                    const Atom* atoms = reinterpret_cast<Atom*>(data);
                    for (unsigned long i = 0; i < nitems; ++i) {
                        if (atoms[i] == fsAtom) {
                            isFs = true;
                            break;
                        }
                    }
                    XFree(data);
                }
            }
        }
        XCloseDisplay(dpy);
        return isFs;
    }
    return false;
}

bool EnvironmentDetector::isDoNotDisturbActive(const QString& desktopEnv, bool caelestiaDetected) {
    if (caelestiaDetected) {
        QFile f(QDir::homePath() + QStringLiteral("/.config/caelestia/notifs-behavior.json"));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            if (doc.isObject() && doc.object().value(QStringLiteral("dnd")).toBool(false))
                return true;
        }
    }
    if (desktopEnv == QLatin1String("XFCE")) {
        QDBusInterface xfconf(QStringLiteral("org.xfce.Xfconf"),
                              QStringLiteral("/org/xfce/Xfconf"),
                              QStringLiteral("org.xfce.Xfconf"),
                              QDBusConnection::sessionBus());
        if (xfconf.isValid()) {
            QDBusReply<QDBusVariant> rep = xfconf.call(QStringLiteral("GetProperty"),
                                                       QStringLiteral("xfce4-notifyd"),
                                                       QStringLiteral("/do-not-disturb"));
            if (rep.isValid() && rep.value().variant().toBool())
                return true;
        }
    }
    return false;
}

QStringList EnvironmentDetector::localLanAddresses(const QString& preferredInterface) {
    QStringList ipv4;
    QStringList ipv6;
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) ||
            !flags.testFlag(QNetworkInterface::IsRunning) ||
            flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        if (!preferredInterface.isEmpty() && iface.name() != preferredInterface)
            continue;
        // Skip virtual container bridges by default unless specifically chosen
        const QString n = iface.name();
        if (preferredInterface.isEmpty() &&
            (n.startsWith(QLatin1String("docker")) || n.startsWith(QLatin1String("br-")) || n.startsWith(QLatin1String("veth")))) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            const QHostAddress addr = entry.ip();
            if (addr.isLoopback() || addr.isMulticast() || addr.isNull())
                continue;
            if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
                ipv4.append(addr.toString());
            } else if (addr.protocol() == QAbstractSocket::IPv6Protocol && !addr.isLinkLocal()) {
                ipv6.append(addr.toString());
            }
        }
    }
    return ipv4 + ipv6;
}

QString EnvironmentDetector::primaryLanAddress(const QString& preferredInterface) {
    const QStringList list = localLanAddresses(preferredInterface);
    return list.isEmpty() ? QStringLiteral("127.0.0.1") : list.first();
}

} // namespace zendrop
