#pragma once

#include <QRect>
#include <QScreen>
#include <QWindow>

namespace zendrop {

class WaylandOverlayAdapter {
public:
    static bool isAvailable();
    static bool ensureHyprlandLayerBlurRule();
    static bool nativeBackdropBlurActive();
    static bool configureFullDisplayWaveSurface(QWindow* window, QScreen* screen, bool interceptClickForSafety = false);
    static bool configureArrivalCardSurface(QWindow* window, QScreen* screen, bool interactive);
};

} // namespace zendrop
