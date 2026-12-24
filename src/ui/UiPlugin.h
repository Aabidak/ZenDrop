#pragma once

#include "../core/Config.h"
#include "../core/Environment.h"
#include "../overlay/CaelestiaThemeAdapter.h"
#include "../overlay/WorkerOverlayHost.h"
#include "AppController.h"

#include <QWindow>

namespace zendrop {

struct ZendropUiApi {
    QWindow* (*ensureMainWindow)(AppController* controller,
                                 ConfigStore* config,
                                 CaelestiaThemeAdapter* caelestia,
                                 const RuntimeEnvironment* env,
                                 WorkerOverlayHost* overlayProxy,
                                 bool startHidden);

    void (*attachStandaloneOverlay)(ConfigStore* config,
                                    CaelestiaThemeAdapter* caelestia,
                                    const RuntimeEnvironment* env,
                                    WorkerOverlayHost* overlayProxy);

    void (*destroyMainWindow)(AppController* controller,
                              WorkerOverlayHost* overlayProxy);

    int (*runOverlayWorker)(int argc,
                            char** argv,
                            ConfigStore* config,
                            CaelestiaThemeAdapter* caelestia,
                            const RuntimeEnvironment* env);

    bool (*setupLegacyTray)(AppController* controller);
    void (*syncLegacyTray)(bool zendropEnabled,
                           bool nearbyVisible,
                           bool canToggleVisible,
                           const QString& statusLine);
};

using ZendropUiEntryFn = const ZendropUiApi* (*)();

} // namespace zendrop
