#pragma once

#include <QRect>
#include <QScreen>
#include <QWindow>

namespace zendrop {

class X11OverlayAdapter {
public:
    static bool isComposited();
    static bool supportsNativeBackdropBlur();
    static bool configureFullDisplayWaveWindow(QWindow* window, QScreen* screen, bool interceptClickForSafety = false);
    static bool configureArrivalCardWindow(QWindow* window, QScreen* screen, bool interactive);
    static void applyNativeBlurHintIfSupported(QWindow* window);
    static void makeFullClickThrough(QWindow* window);
};

} // namespace zendrop
