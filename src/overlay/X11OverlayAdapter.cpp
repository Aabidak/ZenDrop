#include "X11OverlayAdapter.h"
#include "../core/Environment.h"

#include <QColor>
#include <QSurfaceFormat>
#include <QVariant>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shapeconst.h>

namespace zendrop {

bool X11OverlayAdapter::isComposited() {
    return EnvironmentDetector::isX11Composited();
}

bool X11OverlayAdapter::supportsNativeBackdropBlur() {
    if (!isComposited())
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

bool X11OverlayAdapter::configureFullDisplayWaveWindow(QWindow* window, QScreen* screen, bool interceptClickForSafety) {
    if (!window || !isComposited())
        return false;

    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                          | Qt::BypassWindowManagerHint | Qt::WindowDoesNotAcceptFocus;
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
    return true;
}

bool X11OverlayAdapter::configureArrivalCardWindow(QWindow* window, QScreen* screen, bool interactive) {
    if (!window || !isComposited())
        return false;

    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::BypassWindowManagerHint;
    if (!interactive)
        flags |= Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput;
    window->setFlags(flags);
    QSurfaceFormat fmt = window->format();
    fmt.setAlphaBufferSize(8);
    window->setFormat(fmt);
    window->setProperty("color", QColor(Qt::transparent));

    if (screen) {
        window->setScreen(screen);
        const auto recenter = [window, screen, interactive]() {
            const QRect sg = screen->geometry();
            const int w = window->width() > 50 ? window->width() : (interactive ? 494 : 474);
            window->setPosition(sg.left() + (sg.width() - w) / 2, sg.top());
        };
        recenter();
        QObject::connect(window, &QWindow::widthChanged, window, [recenter](int) { recenter(); });
    }
    return true;
}

void X11OverlayAdapter::applyNativeBlurHintIfSupported(QWindow* window) {
    if (!window || !supportsNativeBackdropBlur())
        return;
    const QByteArray dispEnv = qgetenv("DISPLAY");
    if (dispEnv.isEmpty()) return;
    Display* dpy = XOpenDisplay(dispEnv.constData());
    if (!dpy) return;
    const Window wid = static_cast<Window>(window->winId());
    const Atom blurAtom = XInternAtom(dpy, "_KDE_NET_WM_BLUR_BEHIND_REGION", False);
    if (wid != 0 && blurAtom != None) {
        unsigned long value = 0;
        XChangeProperty(dpy, wid, blurAtom, XA_CARDINAL, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(&value), 1);
        XFlush(dpy);
    }
    XCloseDisplay(dpy);
}

void X11OverlayAdapter::makeFullClickThrough(QWindow* window) {
    if (!window) return;
    const QByteArray dispEnv = qgetenv("DISPLAY");
    if (dispEnv.isEmpty()) return;
    Display* dpy = XOpenDisplay(dispEnv.constData());
    if (!dpy) return;

    const Window wid = static_cast<Window>(window->winId());
    if (wid != 0) {
        XserverRegion emptyRegion = XFixesCreateRegion(dpy, nullptr, 0);
        XFixesSetWindowShapeRegion(dpy, wid, ShapeInput, 0, 0, emptyRegion);
        XFixesDestroyRegion(dpy, emptyRegion);
        XFlush(dpy);
    }
    XCloseDisplay(dpy);
}

} // namespace zendrop
