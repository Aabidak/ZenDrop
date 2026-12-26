#include "Environment.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QNetworkAddressEntry>
#include <QNetworkInterface>
#include <QScreen>
#include <QSet>
#include <QtEndian>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <cstring>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>

namespace zendrop {

namespace {

void wlProbeGlobal(void* data, wl_registry*, uint32_t, const char* iface, uint32_t) {
    if (!data || !iface)
        return;
    auto* caps = static_cast<WaylandProtocolCaps*>(data);
    if (std::strcmp(iface, "zwlr_layer_shell_v1") == 0) {
        caps->layerShellProtocol = true;
    } else if (std::strcmp(iface, "zwlr_screencopy_manager_v1") == 0) {
        caps->screencopyProtocol = true;
    } else if (std::strcmp(iface, "org_kde_kwin_blur_manager") == 0) {
        caps->kdeBlurProtocol = true;
    } else if (std::strcmp(iface, "zcosmic_screencopy_manager_v1") == 0 ||
               std::strcmp(iface, "ext_image_copy_capture_manager_v1") == 0) {
        caps->cosmicScreencopy = true;
    }
}

void wlProbeGlobalRemove(void*, wl_registry*, uint32_t) {}

const wl_registry_listener kWlProbeListener = {wlProbeGlobal, wlProbeGlobalRemove};

QString readX11StringProp(Display* dpy, Window win, Atom prop) {
    if (!dpy || win == None || prop == None)
        return {};
    Atom utf8 = XInternAtom(dpy, "UTF8_STRING", False);
    Atom actualType = None;
    int actualFormat = 0;
    unsigned long nItems = 0, bytesAfter = 0;
    unsigned char* data = nullptr;

    if (XGetWindowProperty(dpy, win, prop, 0, 256, False, utf8,
                           &actualType, &actualFormat, &nItems, &bytesAfter, &data) == Success &&
        data && nItems > 0) {
        const QString out = QString::fromUtf8(reinterpret_cast<const char*>(data), static_cast<qsizetype>(nItems)).trimmed();
        XFree(data);
        return out;
    }
    if (data) {
        XFree(data);
        data = nullptr;
    }
    if (XGetWindowProperty(dpy, win, prop, 0, 256, False, XA_STRING,
                           &actualType, &actualFormat, &nItems, &bytesAfter, &data) == Success &&
        data && nItems > 0) {
        const QString out = QString::fromLatin1(reinterpret_cast<const char*>(data), static_cast<qsizetype>(nItems)).trimmed();
        XFree(data);
        return out;
    }
    if (data)
        XFree(data);
    return {};
}

bool swayHasFocusedFullscreen(const QJsonObject& node) {
    const bool focused = node.value(QStringLiteral("focused")).toBool(false);
    const int fsMode = node.value(QStringLiteral("fullscreen_mode")).toInt(0);
    if (focused && fsMode > 0)
        return true;
    for (const QString& key : {QStringLiteral("nodes"), QStringLiteral("floating_nodes")}) {
        const QJsonArray arr = node.value(key).toArray();
        for (const QJsonValue& v : arr) {
            if (v.isObject() && swayHasFocusedFullscreen(v.toObject()))
                return true;
        }
    }
    return false;
}

bool querySwayFullscreen() {
    const QString sockPath = qEnvironmentVariable("SWAYSOCK");
    if (sockPath.isEmpty() || !QFileInfo::exists(sockPath))
        return false;
    QLocalSocket sock;
    sock.connectToServer(sockPath);
    if (!sock.waitForConnected(80))
        return false;
    // i3-ipc binary framing: "i3-ipc" (6B) + uint32_le(0) + uint32_le(4 = GET_TREE)
    QByteArray hdr("i3-ipc", 6);
    quint32 lenLe = qToLittleEndian<quint32>(0);
    quint32 typeLe = qToLittleEndian<quint32>(4);
    hdr.append(reinterpret_cast<const char*>(&lenLe), 4);
    hdr.append(reinterpret_cast<const char*>(&typeLe), 4);
    sock.write(hdr);
    sock.flush();

    QByteArray buf;
    while (buf.size() < 14 && sock.waitForReadyRead(80))
        buf.append(sock.readAll());
    if (buf.size() < 14 || !buf.startsWith("i3-ipc"))
        return false;
    const quint32 payloadLen = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(buf.constData() + 6));
    if (payloadLen == 0 || payloadLen > 2 * 1024 * 1024)
        return false;
    while (static_cast<quint32>(buf.size()) < 14U + payloadLen && sock.waitForReadyRead(80))
        buf.append(sock.readAll());
    if (static_cast<quint32>(buf.size()) < 14U + payloadLen)
        return false;

    const QJsonDocument doc = QJsonDocument::fromJson(buf.mid(14, static_cast<qsizetype>(payloadLen)));
    return doc.isObject() && swayHasFocusedFullscreen(doc.object());
}

void classifyDesktopAndCompositor(RuntimeEnvironment* env) {
    const QString xdgDe = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    const QString sessDe = qEnvironmentVariable("DESKTOP_SESSION");
    const QString gdmsess = qEnvironmentVariable("GDMSESSION");
    const QString combined = (xdgDe + QLatin1Char(' ') + sessDe + QLatin1Char(' ') + gdmsess).toLower();

    QString x11Wm;
    if (env->displayServer == QLatin1String("x11"))
        x11Wm = EnvironmentDetector::detectX11WindowManagerName();
    const QString wmLower = x11Wm.toLower();

    if (env->displayServer == QLatin1String("headless")) {
        env->desktopId = QStringLiteral("headless");
        env->desktopEnvironment = QStringLiteral("Headless CLI");
        env->compositor = QStringLiteral("none");
        return;
    }

    if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE") || combined.contains(QLatin1String("hyprland"))) {
        env->desktopId = QStringLiteral("hyprland");
        env->desktopEnvironment = QStringLiteral("Hyprland");
        env->compositor = QStringLiteral("Hyprland");
    } else if (!qEnvironmentVariableIsEmpty("SWAYSOCK") || combined.contains(QLatin1String("sway"))) {
        env->desktopId = QStringLiteral("sway");
        env->desktopEnvironment = QStringLiteral("Sway");
        env->compositor = QStringLiteral("Sway");
    } else if (!qEnvironmentVariableIsEmpty("COSMIC_SESSION_SOCK") || combined.contains(QLatin1String("cosmic"))) {
        env->desktopId = QStringLiteral("cosmic");
        env->desktopEnvironment = QStringLiteral("COSMIC");
        env->compositor = QStringLiteral("cosmic-comp");
    } else if (combined.contains(QLatin1String("kde")) || combined.contains(QLatin1String("plasma")) ||
               !qEnvironmentVariableIsEmpty("KDE_FULL_SESSION") || wmLower.contains(QLatin1String("kwin"))) {
        env->desktopId = QStringLiteral("kde");
        env->desktopEnvironment = QStringLiteral("KDE Plasma");
        env->compositor = !x11Wm.isEmpty() ? x11Wm : QStringLiteral("KWin");
    } else if (combined.contains(QLatin1String("cinnamon")) || wmLower.contains(QLatin1String("muffin"))) {
        env->desktopId = QStringLiteral("cinnamon");
        env->desktopEnvironment = QStringLiteral("Cinnamon");
        env->compositor = !x11Wm.isEmpty() ? x11Wm : QStringLiteral("Muffin");
    } else if (combined.contains(QLatin1String("mate")) || !qEnvironmentVariableIsEmpty("MATE_DESKTOP_SESSION_ID") ||
               wmLower.contains(QLatin1String("marco"))) {
        env->desktopId = QStringLiteral("mate");
        env->desktopEnvironment = QStringLiteral("MATE");
        env->compositor = !x11Wm.isEmpty() ? x11Wm : QStringLiteral("Marco");
    } else if (combined.contains(QLatin1String("xfce")) || wmLower.contains(QLatin1String("xfwm4"))) {
        env->desktopId = QStringLiteral("xfce");
        env->desktopEnvironment = QStringLiteral("XFCE");
        env->compositor = !x11Wm.isEmpty() ? x11Wm : QStringLiteral("xfwm4");
    } else if (combined.contains(QLatin1String("lxqt")) || !qEnvironmentVariableIsEmpty("LXQT_SESSION_CONFIG")) {
        env->desktopId = QStringLiteral("lxqt");
        env->desktopEnvironment = QStringLiteral("LXQt");
        env->compositor = !x11Wm.isEmpty() ? x11Wm : QStringLiteral("LXQt WM");
    } else if (combined.contains(QLatin1String("lxde"))) {
        env->desktopId = QStringLiteral("lxde");
        env->desktopEnvironment = QStringLiteral("LXDE");
        env->compositor = !x11Wm.isEmpty() ? x11Wm : QStringLiteral("Openbox");
    } else if (!qEnvironmentVariableIsEmpty("I3SOCK") || combined.contains(QLatin1String("i3")) ||
               wmLower == QLatin1String("i3")) {
        env->desktopId = QStringLiteral("i3");
        env->desktopEnvironment = QStringLiteral("i3");
        env->compositor = env->x11Composited ? QStringLiteral("i3 + X11 compositor") : QStringLiteral("i3");
    } else if (!qEnvironmentVariableIsEmpty("E_START") || !qEnvironmentVariableIsEmpty("ENLIGHTENMENT_BIN") ||
               combined.contains(QLatin1String("enlightenment")) || wmLower.contains(QLatin1String("enlightenment"))) {
        env->desktopId = QStringLiteral("enlightenment");
        env->desktopEnvironment = QStringLiteral("Enlightenment");
        env->compositor = QStringLiteral("Enlightenment");
    } else if (combined.contains(QLatin1String("gnome")) || !qEnvironmentVariableIsEmpty("GNOME_DESKTOP_SESSION_ID") ||
               wmLower.contains(QLatin1String("gnome shell")) || wmLower.contains(QLatin1String("mutter"))) {
        env->desktopId = QStringLiteral("gnome");
        env->desktopEnvironment = QStringLiteral("GNOME");
        env->compositor = !x11Wm.isEmpty() ? x11Wm : QStringLiteral("Mutter");
    } else if (wmLower.contains(QLatin1String("openbox"))) {
        // Bare Openbox without LXQt env defaults to LXDE/Openbox profile
        env->desktopId = QStringLiteral("lxde");
        env->desktopEnvironment = QStringLiteral("LXDE / Openbox");
        env->compositor = x11Wm;
    } else {
        env->desktopId = QStringLiteral("generic");
        env->desktopEnvironment = !xdgDe.isEmpty() ? xdgDe : (!x11Wm.isEmpty() ? x11Wm : QStringLiteral("Generic Linux Desktop"));
        env->compositor = !x11Wm.isEmpty() ? x11Wm : (env->displayServer == QLatin1String("wayland")
            ? QStringLiteral("Wayland Compositor")
            : QStringLiteral("X11 Window Manager"));
    }
}

void probeNotificationAndSniBus(RuntimeEnvironment* env) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    QDBusConnectionInterface* busIf = bus.interface();
    if (!busIf)
        return;

    // IMPORTANT: Always check `isServiceRegistered()` (`NameHasOwner`, <0.2ms, zero auto-start!)
    // before querying properties/methods so minimal WMs (i3, Sway, Openbox) never suffer 25s D-Bus
    // auto-activation timeouts when another DE's `.service` file exists in /usr/share/dbus-1/services!
    if (busIf->isServiceRegistered(QStringLiteral("org.kde.StatusNotifierWatcher"))) {
        QDBusMessage propCall = QDBusMessage::createMethodCall(
            QStringLiteral("org.kde.StatusNotifierWatcher"),
            QStringLiteral("/StatusNotifierWatcher"),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("Get"));
        propCall.setAutoStartService(false);
        propCall << QStringLiteral("org.kde.StatusNotifierWatcher")
                 << QStringLiteral("IsStatusNotifierHostRegistered");
        const QDBusMessage rep = bus.call(propCall, QDBus::Block, 200);
        if (rep.type() == QDBusMessage::ReplyMessage && !rep.arguments().isEmpty()) {
            QVariant v = rep.arguments().first();
            if (v.canConvert<QDBusVariant>())
                v = v.value<QDBusVariant>().variant();
            env->sniTrayAvailable = v.toBool();
        }
    }

    if (busIf->isServiceRegistered(QStringLiteral("org.freedesktop.Notifications"))) {
        env->notificationsAvailable = true;
        QDBusMessage capCall = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("/org/freedesktop/Notifications"),
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("GetCapabilities"));
        capCall.setAutoStartService(false);
        const QDBusReply<QStringList> caps = bus.call(capCall, QDBus::Block, 250);
        if (caps.isValid())
            env->notificationActionsSupported = caps.value().contains(QStringLiteral("actions"));
    } else {
        const QDBusReply<QStringList> act = busIf->activatableServiceNames();
        if (act.isValid() && act.value().contains(QStringLiteral("org.freedesktop.Notifications")))
            env->notificationsAvailable = true;
    }
}

} // namespace

WaylandProtocolCaps EnvironmentDetector::probeWaylandProtocols() {
    WaylandProtocolCaps caps;
    caps.layerShellLibrary = isWaylandLayerShellLibraryPresent();
    const QByteArray wlEnv = qgetenv("WAYLAND_DISPLAY");
    if (wlEnv.isEmpty())
        return caps;

    static QByteArray s_cachedDisplay;
    static WaylandProtocolCaps s_cachedCaps;
    static bool s_hasCached = false;
    if (s_hasCached && s_cachedDisplay == wlEnv)
        return s_cachedCaps;

    wl_display* dpy = wl_display_connect(nullptr);
    if (!dpy)
        return caps;

    caps.connected = true;
    wl_registry* reg = wl_display_get_registry(dpy);
    if (reg) {
        wl_registry_add_listener(reg, &kWlProbeListener, &caps);
        wl_display_roundtrip(dpy);
        wl_registry_destroy(reg);
    }
    wl_display_disconnect(dpy);

    s_cachedDisplay = wlEnv;
    s_cachedCaps = caps;
    s_hasCached = true;
    return caps;
}

QString EnvironmentDetector::detectX11WindowManagerName() {
    const QByteArray dispEnv = qgetenv("DISPLAY");
    if (dispEnv.isEmpty())
        return {};
    Display* dpy = XOpenDisplay(dispEnv.constData());
    if (!dpy)
        return {};

    QString wmName;
    const Atom checkAtom = XInternAtom(dpy, "_NET_SUPPORTING_WM_CHECK", True);
    const Atom nameAtom = XInternAtom(dpy, "_NET_WM_NAME", True);
    if (checkAtom != None) {
        Atom actualType = None;
        int actualFormat = 0;
        unsigned long nItems = 0, bytesAfter = 0;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), checkAtom, 0, 1, False,
                               XA_WINDOW, &actualType, &actualFormat, &nItems, &bytesAfter, &data) == Success &&
            data && nItems >= 1) {
            const Window wmWin = *reinterpret_cast<Window*>(data);
            XFree(data);
            if (wmWin != None) {
                wmName = readX11StringProp(dpy, wmWin, nameAtom);
                if (wmName.isEmpty())
                    wmName = readX11StringProp(dpy, wmWin, XA_WM_NAME);
            }
        } else if (data) {
            XFree(data);
        }
    }
    XCloseDisplay(dpy);
    return wmName;
}

bool EnvironmentDetector::isX11Composited() {
    const QByteArray dispEnv = qgetenv("DISPLAY");
    if (dispEnv.isEmpty())
        return false;
    Display* dpy = XOpenDisplay(dispEnv.constData());
    if (!dpy)
        return false;
    const int screen = DefaultScreen(dpy);
    const QByteArray atomName = QStringLiteral("_NET_WM_CM_S%1").arg(screen).toLatin1();
    const Atom cmAtom = XInternAtom(dpy, atomName.constData(), False);
    const Window owner = XGetSelectionOwner(dpy, cmAtom);
    XCloseDisplay(dpy);
    return owner != None;
}

bool EnvironmentDetector::isX11SystemTrayAvailable() {
    const QByteArray dispEnv = qgetenv("DISPLAY");
    if (dispEnv.isEmpty())
        return false;
    Display* dpy = XOpenDisplay(dispEnv.constData());
    if (!dpy)
        return false;
    const int screen = DefaultScreen(dpy);
    const QByteArray atomName = QStringLiteral("_NET_SYSTEM_TRAY_S%1").arg(screen).toLatin1();
    const Atom trayAtom = XInternAtom(dpy, atomName.constData(), False);
    const Window owner = XGetSelectionOwner(dpy, trayAtom);
    XCloseDisplay(dpy);
    return owner != None;
}

bool EnvironmentDetector::isX11NativeBlurSupported() {
    if (!isX11Composited())
        return false;
    const QByteArray dispEnv = qgetenv("DISPLAY");
    if (dispEnv.isEmpty())
        return false;
    Display* dpy = XOpenDisplay(dispEnv.constData());
    if (!dpy)
        return false;

    const Atom netSupported = XInternAtom(dpy, "_NET_SUPPORTED", True);
    const Atom blurAtom = XInternAtom(dpy, "_KDE_NET_WM_BLUR_BEHIND_REGION", True);
    bool supported = false;
    if (netSupported != None && blurAtom != None) {
        Atom actualType = None;
        int actualFormat = 0;
        unsigned long nItems = 0, bytesAfter = 0;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), netSupported, 0, 1024, False,
                               XA_ATOM, &actualType, &actualFormat, &nItems, &bytesAfter, &data) == Success && data) {
            const Atom* atoms = reinterpret_cast<const Atom*>(data);
            for (unsigned long i = 0; i < nItems; ++i) {
                if (atoms[i] == blurAtom) {
                    supported = true;
                    break;
                }
            }
            XFree(data);
        }
    }
    XCloseDisplay(dpy);
    return supported;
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

    // 1. Distribution info from /etc/os-release (informational only; zero distro locks!)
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
    const QString qtPlat = (hasGuiApp && qApp) ? QGuiApplication::platformName().toLower() : QString();

    if (qtPlat.contains(QLatin1String("wayland")) || (qtPlat.isEmpty() && hasWayland && xdgSessionType != QLatin1String("x11"))) {
        env.displayServer = QStringLiteral("wayland");
    } else if (qtPlat.contains(QLatin1String("xcb")) || hasX11) {
        env.displayServer = QStringLiteral("x11");
    } else {
        env.displayServer = QStringLiteral("headless");
    }

    // 3. Probe actual runtime protocol & compositor capabilities BEFORE naming overlay tier!
    if (env.displayServer == QLatin1String("wayland")) {
        const WaylandProtocolCaps wc = probeWaylandProtocols();
        env.waylandLayerShellAvailable = wc.connected && wc.layerShellProtocol && wc.layerShellLibrary;
        env.waylandScreencopyAvailable = wc.connected && wc.screencopyProtocol;
        env.waylandNativeBlurAvailable = wc.kdeBlurProtocol || !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    } else if (env.displayServer == QLatin1String("x11")) {
        env.x11Composited = isX11Composited();
        env.x11NativeBlur = env.x11Composited && isX11NativeBlurSupported();
        env.x11SystemTrayAvailable = isX11SystemTrayAvailable();
    }

    // 4. Desktop environment & compositor classification across all 12 DEs + Headless CLI
    classifyDesktopAndCompositor(&env);

    // 5. Optional Caelestia palette presence (never required!)
    const QString home = qEnvironmentVariable("ZENDROP_HOME").isEmpty()
        ? QDir::homePath()
        : qEnvironmentVariable("ZENDROP_HOME");
    const QString caelestiaScheme = home + QStringLiteral("/.local/state/caelestia/scheme.json");
    env.caelestiaDetected = QFileInfo::exists(caelestiaScheme);

    // 6. Probe D-Bus notification & StatusNotifierWatcher availability
    if (env.displayServer != QLatin1String("headless")) {
        probeNotificationAndSniBus(&env);
        env.trayAvailable = env.sniTrayAvailable || env.x11SystemTrayAvailable;
    }

    // 7. Assign honest capability-based Visual Presentation Tier (TIER_A | TIER_B | TIER_C | HEADLESS)
    if (env.displayServer == QLatin1String("wayland")) {
        if (env.waylandLayerShellAvailable && env.waylandScreencopyAvailable) {
            env.overlayMode = QStringLiteral("wayland-layer-shell");
            env.visualTier = QStringLiteral("TIER_A");
            env.visualTierReason = QStringLiteral("zwlr_layer_shell_v1 + zwlr_screencopy_manager_v1 supported");
        } else if (env.waylandLayerShellAvailable) {
            env.overlayMode = QStringLiteral("wayland-layer-shell-card");
            env.visualTier = QStringLiteral("TIER_B");
            env.visualTierReason = QStringLiteral("zwlr_layer_shell_v1 floating glass supported; unprivileged screencopy unavailable");
        } else {
            env.overlayMode = QStringLiteral("notification-fallback");
            env.visualTier = QStringLiteral("TIER_C");
            env.visualTierReason = QStringLiteral("Compositor does not expose zwlr_layer_shell_v1; using native notifications + accessible dialog");
        }
    } else if (env.displayServer == QLatin1String("x11")) {
        if (env.x11Composited) {
            env.overlayMode = QStringLiteral("x11-composited");
            env.visualTier = QStringLiteral("TIER_A");
            env.visualTierReason = QStringLiteral("X11 ARGB compositing (_NET_WM_CM_Sn) + event-scoped X11 snapshot supported");
        } else {
            env.overlayMode = QStringLiteral("notification-fallback");
            env.visualTier = QStringLiteral("TIER_C");
            env.visualTierReason = QStringLiteral("Uncomposited X11 session; using native notifications + accessible dialog");
        }
    } else {
        env.overlayMode = QStringLiteral("headless");
        env.visualTier = QStringLiteral("HEADLESS");
        env.visualTierReason = QStringLiteral("Headless terminal session (zero GUI/GPU allocations)");
    }

    // 8. Monitor geometry, scaling & refresh rate
    if (hasGuiApp && qApp && env.displayServer != QLatin1String("headless")) {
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
    o[QStringLiteral("desktopId")] = env.desktopId;
    o[QStringLiteral("desktopEnvironment")] = env.desktopEnvironment;
    o[QStringLiteral("displayServer")] = env.displayServer;
    o[QStringLiteral("compositor")] = env.compositor;
    o[QStringLiteral("x11Composited")] = env.x11Composited;
    o[QStringLiteral("x11NativeBlur")] = env.x11NativeBlur;
    o[QStringLiteral("x11SystemTrayAvailable")] = env.x11SystemTrayAvailable;
    o[QStringLiteral("sniTrayAvailable")] = env.sniTrayAvailable;
    o[QStringLiteral("trayAvailable")] = env.trayAvailable;
    o[QStringLiteral("notificationsAvailable")] = env.notificationsAvailable;
    o[QStringLiteral("notificationActionsSupported")] = env.notificationActionsSupported;
    o[QStringLiteral("waylandLayerShellAvailable")] = env.waylandLayerShellAvailable;
    o[QStringLiteral("waylandScreencopyAvailable")] = env.waylandScreencopyAvailable;
    o[QStringLiteral("waylandNativeBlurAvailable")] = env.waylandNativeBlurAvailable;
    o[QStringLiteral("caelestiaDetected")] = env.caelestiaDetected;
    o[QStringLiteral("overlayMode")] = env.overlayMode;
    o[QStringLiteral("visualTier")] = env.visualTier;
    o[QStringLiteral("visualTierReason")] = env.visualTierReason;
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

bool EnvironmentDetector::isSessionLocked(bool* reliableOut) {
    bool anyAuthoritativeSource = false;

    // 0. Explicit test override for isolated defensive lock-privacy verification
    if (!qEnvironmentVariableIsEmpty("ZENDROP_TEST_LOCK_STATE")) {
        const QString v = qEnvironmentVariable("ZENDROP_TEST_LOCK_STATE").trimmed().toLower();
        if (v == QLatin1String("unknown")) {
            if (reliableOut) *reliableOut = false;
            return false;
        }
        if (reliableOut) *reliableOut = true;
        return (v == QLatin1String("1") || v == QLatin1String("locked") || v == QLatin1String("true"));
    }

    // 1. systemd-logind (org.freedesktop.login1): XDG_SESSION_ID or GetSessionByPID(getpid())
    // Guarded by isServiceRegistered + setAutoStartService(false) + 200ms timeout so non-systemd distros/containers never stall!
    {
        QDBusConnection sysBus = QDBusConnection::systemBus();
        QDBusConnectionInterface* sysIf = sysBus.isConnected() ? sysBus.interface() : nullptr;
        if (sysIf && sysIf->isServiceRegistered(QStringLiteral("org.freedesktop.login1"))) {
            QString sessPath;
            const QString sid = qEnvironmentVariable("XDG_SESSION_ID");
            if (!sid.isEmpty()) {
                QDBusMessage getSess = QDBusMessage::createMethodCall(
                    QStringLiteral("org.freedesktop.login1"),
                    QStringLiteral("/org/freedesktop/login1"),
                    QStringLiteral("org.freedesktop.login1.Manager"),
                    QStringLiteral("GetSession"));
                getSess.setAutoStartService(false);
                getSess << sid;
                const QDBusReply<QDBusObjectPath> rep = sysBus.call(getSess, QDBus::Block, 200);
                if (rep.isValid())
                    sessPath = rep.value().path();
            }
            if (sessPath.isEmpty()) {
                QDBusMessage getByPid = QDBusMessage::createMethodCall(
                    QStringLiteral("org.freedesktop.login1"),
                    QStringLiteral("/org/freedesktop/login1"),
                    QStringLiteral("org.freedesktop.login1.Manager"),
                    QStringLiteral("GetSessionByPID"));
                getByPid.setAutoStartService(false);
                getByPid << static_cast<uint>(::getpid());
                const QDBusReply<QDBusObjectPath> repPid = sysBus.call(getByPid, QDBus::Block, 200);
                if (repPid.isValid())
                    sessPath = repPid.value().path();
            }
            // Fallback for systemd --user background services (e.g. zendrop.service running inside
            // user@UID.service outside session-N.scope, where XDG_SESSION_ID is unset and GetSessionByPID
            // returns NoSessionForPID): query org.freedesktop.login1.User.Display for ::getuid()!
            if (sessPath.isEmpty()) {
                QDBusMessage getUser = QDBusMessage::createMethodCall(
                    QStringLiteral("org.freedesktop.login1"),
                    QStringLiteral("/org/freedesktop/login1"),
                    QStringLiteral("org.freedesktop.login1.Manager"),
                    QStringLiteral("GetUser"));
                getUser.setAutoStartService(false);
                getUser << static_cast<uint>(::getuid());
                const QDBusReply<QDBusObjectPath> userRep = sysBus.call(getUser, QDBus::Block, 200);
                if (userRep.isValid() && !userRep.value().path().isEmpty()) {
                    QDBusMessage getDisp = QDBusMessage::createMethodCall(
                        QStringLiteral("org.freedesktop.login1"),
                        userRep.value().path(),
                        QStringLiteral("org.freedesktop.DBus.Properties"),
                        QStringLiteral("Get"));
                    getDisp.setAutoStartService(false);
                    getDisp << QStringLiteral("org.freedesktop.login1.User") << QStringLiteral("Display");
                    const QDBusMessage dispRep = sysBus.call(getDisp, QDBus::Block, 200);
                    if (dispRep.type() == QDBusMessage::ReplyMessage && !dispRep.arguments().isEmpty()) {
                        QVariant dv = dispRep.arguments().first();
                        if (dv.canConvert<QDBusVariant>())
                            dv = dv.value<QDBusVariant>().variant();
                        if (dv.canConvert<QDBusArgument>()) {
                            const QDBusArgument arg = dv.value<QDBusArgument>();
                            if (arg.currentType() == QDBusArgument::StructureType) {
                                QString dispSid;
                                QDBusObjectPath dispObj;
                                arg.beginStructure();
                                arg >> dispSid >> dispObj;
                                arg.endStructure();
                                if (!dispObj.path().isEmpty() && dispObj.path() != QLatin1String("/"))
                                    sessPath = dispObj.path();
                            }
                        }
                    }
                }
            }
            if (!sessPath.isEmpty()) {
                QDBusMessage getProp = QDBusMessage::createMethodCall(
                    QStringLiteral("org.freedesktop.login1"),
                    sessPath,
                    QStringLiteral("org.freedesktop.DBus.Properties"),
                    QStringLiteral("Get"));
                getProp.setAutoStartService(false);
                getProp << QStringLiteral("org.freedesktop.login1.Session") << QStringLiteral("LockedHint");
                const QDBusMessage propRep = sysBus.call(getProp, QDBus::Block, 200);
                if (propRep.type() == QDBusMessage::ReplyMessage && !propRep.arguments().isEmpty()) {
                    QVariant lh = propRep.arguments().first();
                    if (lh.canConvert<QDBusVariant>())
                        lh = lh.value<QDBusVariant>().variant();
                    if (lh.isValid()) {
                        anyAuthoritativeSource = true;
                        if (lh.toBool()) {
                            if (reliableOut) *reliableOut = true;
                            return true;
                        }
                    }
                }
            }
        }
    }

    // 2. Session D-Bus ScreenSaver interfaces (KDE, GNOME, Cinnamon, MATE, Xfce, LXQt)
    {
        QDBusConnection sessBus = QDBusConnection::sessionBus();
        QDBusConnectionInterface* sessIf = sessBus.isConnected() ? sessBus.interface() : nullptr;
        if (sessIf) {
            struct SaverEndpoint {
                const char* service;
                const char* path;
                const char* iface;
            };
            static const SaverEndpoint endpoints[] = {
                {"org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver"},
                {"org.freedesktop.ScreenSaver", "/ScreenSaver", "org.freedesktop.ScreenSaver"},
                {"org.gnome.ScreenSaver", "/org/gnome/ScreenSaver", "org.gnome.ScreenSaver"},
                {"org.cinnamon.ScreenSaver", "/org/cinnamon/ScreenSaver", "org.cinnamon.ScreenSaver"},
                {"org.mate.ScreenSaver", "/org/mate/ScreenSaver", "org.mate.ScreenSaver"},
                {"org.xfce.ScreenSaver", "/org/xfce/ScreenSaver", "org.xfce.ScreenSaver"},
            };
            for (const auto& ep : endpoints) {
                const QString svc = QLatin1String(ep.service);
                if (!sessIf->isServiceRegistered(svc))
                    continue;
                QDBusMessage call = QDBusMessage::createMethodCall(
                    svc, QLatin1String(ep.path), QLatin1String(ep.iface), QStringLiteral("GetActive"));
                call.setAutoStartService(false);
                const QDBusReply<bool> active = sessBus.call(call, QDBus::Block, 200);
                if (active.isValid()) {
                    anyAuthoritativeSource = true;
                    if (active.value()) {
                        if (reliableOut) *reliableOut = true;
                        return true;
                    }
                }
            }
        }
    }

    // 3. Same-UID active screen-locker binary scan in /proc (catches hyprlock, swaylock, i3lock, gtklock, slock, xsecurelock, xlock, xtrlock, physlock!)
    // NOTE: Finding an active locker authoritatively proves `locked = true`, whereas finding none does NOT certify `unlocked`
    // if neither login1 nor any D-Bus ScreenSaver endpoint answered (e.g. hidepid=2 or compositor-internal desklock).
    {
        static const QSet<QByteArray> lockerNames{
            QByteArrayLiteral("hyprlock"),
            QByteArrayLiteral("swaylock"),
            QByteArrayLiteral("gtklock"),
            QByteArrayLiteral("waylock"),
            QByteArrayLiteral("i3lock"),
            QByteArrayLiteral("slock"),
            QByteArrayLiteral("xsecurelock"),
            QByteArrayLiteral("kscreenlocker_g"),
            QByteArrayLiteral("xlock"),
            QByteArrayLiteral("xtrlock"),
            QByteArrayLiteral("physlock")
        };
        const uid_t myUid = ::getuid();
        QDir procDir(QStringLiteral("/proc"));
        if (procDir.exists()) {
            const QStringList pids = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QString& pidStr : pids) {
                if (pidStr.isEmpty() || !pidStr[0].isDigit())
                    continue;
                const QString commPath = QStringLiteral("/proc/%1/comm").arg(pidStr);
                struct stat st{};
                if (::stat(QFile::encodeName(commPath).constData(), &st) != 0 || st.st_uid != myUid)
                    continue;
                QFile cf(commPath);
                if (cf.open(QIODevice::ReadOnly)) {
                    const QByteArray comm = cf.readLine().trimmed();
                    if (lockerNames.contains(comm)) {
                        if (reliableOut) *reliableOut = true;
                        return true;
                    }
                }
            }
        }
    }

    if (reliableOut)
        *reliableOut = anyAuthoritativeSource;
    return false;
}

bool EnvironmentDetector::isSessionLockedOrUnknown() {
    bool reliable = false;
    const bool locked = isSessionLocked(&reliable);
    return locked || !reliable;
}

bool EnvironmentDetector::isSnapshotAllowedByLockPolicy() {
    bool reliable = false;
    const bool locked = isSessionLocked(&reliable);
    // Section 9: Never capture desktop content while locked, AND disable snapshot effects if lock state cannot be established reliably.
    return !locked && reliable;
}

bool EnvironmentDetector::isFullscreenActive(const QString& displayServer, const QString& desktopId) {
    if (desktopId == QLatin1String("hyprland") || desktopId == QLatin1String("Hyprland")) {
        const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
        QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR");
        const QString fallbackRt = QStringLiteral("/run/user/%1").arg(::getuid());
        if (rt.isEmpty()) rt = fallbackRt;
        if (!sig.isEmpty()) {
            QString sockPath = rt + QStringLiteral("/hypr/") + sig + QStringLiteral("/.socket.sock");
            if (!QFileInfo::exists(sockPath) && rt != fallbackRt)
                sockPath = fallbackRt + QStringLiteral("/hypr/") + sig + QStringLiteral("/.socket.sock");
            QLocalSocket sock;
            sock.connectToServer(sockPath);
            if (sock.waitForConnected(80)) {
                sock.write("j/activewindow");
                sock.flush();
                if (sock.waitForReadyRead(100)) {
                    const QJsonDocument doc = QJsonDocument::fromJson(sock.readAll());
                    if (doc.isObject())
                        return doc.object().value(QStringLiteral("fullscreen")).toInt(0) > 0;
                }
            }
        }
        return false;
    }

    if (desktopId == QLatin1String("sway") || desktopId == QLatin1String("Sway") ||
        !qEnvironmentVariableIsEmpty("SWAYSOCK")) {
        return querySwayFullscreen();
    }

    if (displayServer == QLatin1String("x11")) {
        const QByteArray dispEnv = qgetenv("DISPLAY");
        if (dispEnv.isEmpty()) return false;
        Display* dpy = XOpenDisplay(dispEnv.constData());
        if (!dpy) return false;
        bool isFs = false;
        const Atom activeAtom = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", True);
        const Atom stateAtom = XInternAtom(dpy, "_NET_WM_STATE", True);
        const Atom fsAtom = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", True);
        if (activeAtom != None && stateAtom != None && fsAtom != None) {
            Atom type{};
            int fmt = 0;
            unsigned long nitems = 0, after = 0;
            unsigned char* data = nullptr;
            if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), activeAtom, 0, 1, False,
                                   XA_WINDOW, &type, &fmt, &nitems, &after, &data) == Success && data && nitems >= 1) {
                const Window activeWin = *reinterpret_cast<Window*>(data);
                XFree(data);
                data = nullptr;
                if (activeWin != None &&
                    XGetWindowProperty(dpy, activeWin, stateAtom, 0, 32, False,
                                       XA_ATOM, &type, &fmt, &nitems, &after, &data) == Success && data) {
                    const Atom* atoms = reinterpret_cast<const Atom*>(data);
                    for (unsigned long i = 0; i < nitems; ++i) {
                        if (atoms[i] == fsAtom) {
                            isFs = true;
                            break;
                        }
                    }
                    XFree(data);
                }
            } else if (data) {
                XFree(data);
            }
        }
        XCloseDisplay(dpy);
        return isFs;
    }
    return false;
}

bool EnvironmentDetector::isDoNotDisturbActive(const QString& desktopId, bool caelestiaDetected) {
    if (!qEnvironmentVariableIsEmpty("ZENDROP_TEST_DND")) {
        return qEnvironmentVariableIntValue("ZENDROP_TEST_DND") == 1;
    }

    if (caelestiaDetected) {
        QFile f(QDir::homePath() + QStringLiteral("/.config/caelestia/notifs-behavior.json"));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            if (doc.isObject() && doc.object().value(QStringLiteral("dnd")).toBool(false))
                return true;
        }
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    QDBusConnectionInterface* busIf = bus.isConnected() ? bus.interface() : nullptr;
    if (!busIf)
        return false;

    const bool notifLive = busIf->isServiceRegistered(QStringLiteral("org.freedesktop.Notifications"));

    // Standard freedesktop / KDE Plasma / Dunst / Mako `Inhibited` property on org.freedesktop.Notifications
    if (notifLive) {
        QDBusMessage call = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("/org/freedesktop/Notifications"),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("Get"));
        call.setAutoStartService(false);
        call << QStringLiteral("org.freedesktop.Notifications") << QStringLiteral("Inhibited");
        const QDBusMessage rep = bus.call(call, QDBus::Block, 200);
        if (rep.type() == QDBusMessage::ReplyMessage && !rep.arguments().isEmpty()) {
            QVariant v = rep.arguments().first();
            if (v.canConvert<QDBusVariant>()) v = v.value<QDBusVariant>().variant();
            if (v.toBool()) return true;
        }
    }

    // Xfce xfce4-notifyd DND property
    const QString id = desktopId.toLower();
    if (id == QLatin1String("xfce") && busIf->isServiceRegistered(QStringLiteral("org.xfce.Xfconf"))) {
        QDBusMessage call = QDBusMessage::createMethodCall(
            QStringLiteral("org.xfce.Xfconf"),
            QStringLiteral("/org/xfce/Xfconf"),
            QStringLiteral("org.xfce.Xfconf"),
            QStringLiteral("GetProperty"));
        call.setAutoStartService(false);
        call << QStringLiteral("xfce4-notifyd") << QStringLiteral("/do-not-disturb");
        const QDBusReply<QDBusVariant> rep = bus.call(call, QDBus::Block, 200);
        if (rep.isValid() && rep.value().variant().toBool())
            return true;
    }

    // Dunst explicit paused property (common on i3 / Sway / LXDE / LXQt)
    if (notifLive) {
        QDBusMessage call = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("/org/freedesktop/Notifications"),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("Get"));
        call.setAutoStartService(false);
        call << QStringLiteral("org.dunstproject.cmd0") << QStringLiteral("paused");
        const QDBusMessage rep = bus.call(call, QDBus::Block, 200);
        if (rep.type() == QDBusMessage::ReplyMessage && !rep.arguments().isEmpty()) {
            QVariant v = rep.arguments().first();
            if (v.canConvert<QDBusVariant>()) v = v.value<QDBusVariant>().variant();
            if (v.toBool()) return true;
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
