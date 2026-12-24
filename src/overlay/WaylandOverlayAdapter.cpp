#include "WaylandOverlayAdapter.h"
#include "../core/Environment.h"

#include <QColor>
#include <QFile>
#include <QMargins>
#include <QMetaObject>
#include <QObject>
#include <QRegion>
#include <QSurfaceFormat>
#include <QVariant>

#include <cstring>
#include <dlfcn.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace zendrop {

namespace {
using LayerWinGetFn = QObject* (*)(QWindow*);
using LayerSetLayerFn = void (*)(QObject*, int);
using LayerSetAnchorsFn = void (*)(QObject*, int);
using LayerSetExclFn = void (*)(QObject*, int);
using LayerSetMarginsFn = void (*)(QObject*, const QMargins&);
using LayerSetKbdFn = void (*)(QObject*, int);
using LayerSetScopeFn = void (*)(QObject*, const QString&);
using LayerSetScreenFn = void (*)(QObject*, QScreen*);

struct LayerShellApi {
    void* handle = nullptr;
    LayerWinGetFn getWin = nullptr;
    LayerSetLayerFn setLayer = nullptr;
    LayerSetAnchorsFn setAnchors = nullptr;
    LayerSetExclFn setExclusiveZone = nullptr;
    LayerSetMarginsFn setMargins = nullptr;
    LayerSetKbdFn setKeyboardInteractivity = nullptr;
    LayerSetScopeFn setScope = nullptr;
    LayerSetScreenFn setScreen = nullptr;

    bool loaded() const {
        return getWin && setLayer && setAnchors && setExclusiveZone && setKeyboardInteractivity && setScope;
    }
};

const LayerShellApi& loadLayerShellApi() {
    static LayerShellApi api = []() {
        LayerShellApi a;
        a.handle = ::dlopen("libLayerShellQtInterface.so.6", RTLD_LAZY);
        if (!a.handle)
            return a;
        a.getWin = reinterpret_cast<LayerWinGetFn>(::dlsym(a.handle, "_ZN12LayerShellQt6Window3getEP7QWindow"));
        a.setLayer = reinterpret_cast<LayerSetLayerFn>(::dlsym(a.handle, "_ZN12LayerShellQt6Window8setLayerENS0_5LayerE"));
        a.setAnchors = reinterpret_cast<LayerSetAnchorsFn>(::dlsym(a.handle, "_ZN12LayerShellQt6Window10setAnchorsE6QFlagsINS0_6AnchorEE"));
        a.setExclusiveZone = reinterpret_cast<LayerSetExclFn>(::dlsym(a.handle, "_ZN12LayerShellQt6Window16setExclusiveZoneEi"));
        a.setMargins = reinterpret_cast<LayerSetMarginsFn>(::dlsym(a.handle, "_ZN12LayerShellQt6Window10setMarginsERK8QMargins"));
        a.setKeyboardInteractivity = reinterpret_cast<LayerSetKbdFn>(::dlsym(a.handle, "_ZN12LayerShellQt6Window24setKeyboardInteractivityENS0_21KeyboardInteractivityE"));
        a.setScope = reinterpret_cast<LayerSetScopeFn>(::dlsym(a.handle, "_ZN12LayerShellQt6Window8setScopeERK7QString"));
        a.setScreen = reinterpret_cast<LayerSetScreenFn>(::dlsym(a.handle, "_ZN12LayerShellQt6Window9setScreenEP7QScreen"));
        return a;
    }();
    return api;
}

bool sendHyprlandIpcCommand(const QByteArray& cmd, QByteArray* replyOut) {
    const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (sig.isEmpty())
        return false;
    QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR");
    const QString fallbackXdg = QStringLiteral("/run/user/%1").arg(::getuid());
    if (xdg.isEmpty())
        xdg = fallbackXdg;

    QString sockPath = QStringLiteral("%1/hypr/%2/.socket.sock").arg(xdg, sig);
    QByteArray rawPath = QFile::encodeName(sockPath);
    if ((rawPath.isEmpty() || static_cast<size_t>(rawPath.size()) >= sizeof(sockaddr_un::sun_path) || !QFile::exists(sockPath)) &&
        xdg != fallbackXdg) {
        sockPath = QStringLiteral("%1/hypr/%2/.socket.sock").arg(fallbackXdg, sig);
        rawPath = QFile::encodeName(sockPath);
    }
    if (rawPath.isEmpty() || static_cast<size_t>(rawPath.size()) >= sizeof(sockaddr_un::sun_path))
        return false;

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;

    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 80000;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, rawPath.constData(), static_cast<size_t>(rawPath.size()));

    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return false;
    }

    const ssize_t wn = ::send(fd, cmd.constData(), static_cast<size_t>(cmd.size()), MSG_NOSIGNAL);
    if (wn != cmd.size()) {
        ::close(fd);
        return false;
    }

    char buf[512];
    const ssize_t rn = ::recv(fd, buf, sizeof(buf) - 1, 0);
    ::close(fd);
    if (rn <= 0)
        return false;
    if (replyOut)
        *replyOut = QByteArray(buf, rn).trimmed();
    return true;
}

bool g_hyprBlurActive = false;
bool g_hyprRuleAttempted = false;

} // namespace

bool WaylandOverlayAdapter::isAvailable() {
    if (!loadLayerShellApi().loaded())
        return false;
    // Verify the active Wayland compositor actually advertises zwlr_layer_shell_v1 in wl_registry!
    // Prevents calling LayerShellQt on GNOME Mutter or Enlightenment Wayland even when libLayerShellQtInterface.so.6 is installed.
    return EnvironmentDetector::probeWaylandProtocols().layerShellProtocol;
}

bool WaylandOverlayAdapter::ensureHyprlandLayerBlurRule() {
    if (g_hyprRuleAttempted)
        return g_hyprBlurActive;
    g_hyprRuleAttempted = true;

    if (qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").isEmpty())
        return false;

    QByteArray optReply;
    if (sendHyprlandIpcCommand(QByteArrayLiteral("j/getoption decoration:blur:enabled"), &optReply)) {
        if (optReply.contains("\"int\": 0") || optReply.contains("\"int\":0") ||
            optReply.contains("\"bool\": false") || optReply.contains("\"bool\":false")) {
            g_hyprBlurActive = false;
            return false;
        }
    }

    // Register dedicated full-screen water-refraction surface ("zendrop-overlay") with blur = false
    // and no_anim = true: our single-pass precompiled QSB shader renders both the gentle 0-400ms
    // satin frost and the single top-center (0.50, 0.00) refractive water ripple directly from the
    // event-scoped GPU texture, avoiding redundant per-frame compositor blur overhead and maintaining
    // locked 144.00 Hz presentation.
    // Register floating top-center notification surface ("zendrop-card") with genuine compositor
    // dual-Kawase backdrop blur (blur = true) and ignore_alpha = 0.34 so only the 26px continuous
    // rounded glass body (alpha >= 0.53) is blurred while the soft elevation shadow (alpha <= 0.28)
    // and transparent margin remain crisp and unblurred.
    QByteArray r1, r2;
    const QByteArray luaWave = QByteArrayLiteral(
        "eval hl.layer_rule({ match = { namespace = \"zendrop-overlay\" }, blur = false, no_anim = true })");
    const QByteArray luaCard = QByteArrayLiteral(
        "eval hl.layer_rule({ match = { namespace = \"zendrop-card\" }, blur = true, xray = false, ignore_alpha = 0.34, no_anim = true })");
    if (sendHyprlandIpcCommand(luaWave, &r1) && r1.startsWith("ok")) {
        sendHyprlandIpcCommand(luaCard, &r2);
        g_hyprBlurActive = true;
        return true;
    }

    const QByteArray confCmd = QByteArrayLiteral(
        "[[BATCH]]keyword layerrule blur 0, match:namespace zendrop-overlay ; "
        "keyword layerrule no_anim 1, match:namespace zendrop-overlay ; "
        "keyword layerrule blur 1, match:namespace zendrop-card ; "
        "keyword layerrule ignore_alpha 0.34, match:namespace zendrop-card ; "
        "keyword layerrule no_anim 1, match:namespace zendrop-card");
    if (sendHyprlandIpcCommand(confCmd, &r1) && r1.contains("ok")) {
        g_hyprBlurActive = true;
        return true;
    }

    return false;
}

bool WaylandOverlayAdapter::nativeBackdropBlurActive() {
    if (g_hyprBlurActive)
        return true;
    // KDE Plasma KWin Wayland exposes org_kde_kwin_blur_manager natively
    return EnvironmentDetector::probeWaylandProtocols().kdeBlurProtocol;
}

bool WaylandOverlayAdapter::configureFullDisplayWaveSurface(QWindow* window, QScreen* screen, bool interceptClickForSafety) {
    if (!window) return false;
    const auto& api = loadLayerShellApi();
    if (!api.loaded())
        return false;

    ensureHyprlandLayerBlurRule();

    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus;
    if (!interceptClickForSafety)
        flags |= Qt::WindowTransparentForInput;
    window->setFlags(flags);
    QSurfaceFormat fmt = window->format();
    fmt.setAlphaBufferSize(8);
    window->setFormat(fmt);
    window->setProperty("color", QColor(Qt::transparent));
    if (screen) {
        window->setScreen(screen);
        window->setGeometry(screen->geometry());
    }

    QObject* layerWin = api.getWin(window);
    if (!layerWin)
        return false;

    api.setLayer(layerWin, 3); // LayerOverlay
    api.setAnchors(layerWin, 1 | 2 | 4 | 8); // Full display
    api.setExclusiveZone(layerWin, -1);
    api.setKeyboardInteractivity(layerWin, 0); // Preserve user's active keyboard focus
    api.setScope(layerWin, QStringLiteral("zendrop-overlay"));
    if (api.setScreen && screen)
        api.setScreen(layerWin, screen);

    if (!interceptClickForSafety) {
        // 1x1 off-corner empty input mask => 100% click-through when no frozen snapshot is shown
        window->setMask(QRegion(0, 0, 1, 1));
    }
    return true;
}

bool WaylandOverlayAdapter::configureArrivalCardSurface(QWindow* window, QScreen* screen, bool interactive) {
    if (!window) return false;
    const auto& api = loadLayerShellApi();
    if (!api.loaded())
        return false;

    ensureHyprlandLayerBlurRule();

    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint;
    if (!interactive)
        flags |= Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput;
    window->setFlags(flags);
    QSurfaceFormat fmt = window->format();
    fmt.setAlphaBufferSize(8);
    window->setFormat(fmt);
    window->setProperty("color", QColor(Qt::transparent));
    if (screen)
        window->setScreen(screen);

    QObject* layerWin = api.getWin(window);
    if (!layerWin)
        return false;

    api.setLayer(layerWin, 3); // LayerOverlay
    api.setAnchors(layerWin, 1); // AnchorTop (1) ONLY -> horizontally centered at top-center of display!
    api.setExclusiveZone(layerWin, -1);
    if (api.setMargins)
        api.setMargins(layerWin, QMargins(0, 0, 0, 0));
    api.setKeyboardInteractivity(layerWin, interactive ? 2 : 0); // OnDemand only for interactive panel
    api.setScope(layerWin, QStringLiteral("zendrop-card"));
    if (api.setScreen && screen)
        api.setScreen(layerWin, screen);

    if (!interactive)
        window->setMask(QRegion(0, 0, 1, 1));
    return true;
}

} // namespace zendrop
