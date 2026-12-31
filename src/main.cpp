#include "cli/CliHandler.h"
#include "core/Config.h"
#include "core/Discovery.h"
#include "core/Environment.h"
#include "core/Identity.h"
#include "core/SingleInstance.h"
#include "core/SoundEngine.h"
#include "core/TransferEngine.h"
#include "overlay/CaelestiaThemeAdapter.h"
#include "overlay/WorkerOverlayHost.h"
#include "ui/AppController.h"
#include "ui/UiPlugin.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <dlfcn.h>
#include <iostream>
#include <malloc.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef ZENDROP_INSTALL_LIBDIR
#define ZENDROP_INSTALL_LIBDIR "lib"
#endif

using namespace zendrop;

namespace {

// Hybrid AMD/Intel + NVIDIA optimization:
// When an integrated Mesa GPU (AMD 0x1002 / Intel 0x8086) drives the connected display(s)
// and no external NVIDIA-connected monitor or explicit offload env var is active, pin GLVND
// to 50_mesa.json so libEGL does not map libnvidia-gpucomp.so / libnvidia-eglcore.so (~12 MiB PSS)
// or probe /dev/nvidiactl on a sleeping discrete GPU.
void configureHybridGpuMesaIfAppropriate() {
    if (!qEnvironmentVariableIsEmpty("__EGL_VENDOR_LIBRARY_FILENAMES") ||
        !qEnvironmentVariableIsEmpty("__NV_PRIME_RENDER_OFFLOAD") ||
        !qEnvironmentVariableIsEmpty("__GLX_VENDOR_LIBRARY_NAME")) {
        return;
    }
    const QString mesaJson = QStringLiteral("/usr/share/glvnd/egl_vendor.d/50_mesa.json");
    if (!QFileInfo::exists(mesaJson))
        return;

    bool hasMesaConnected = false;
    bool hasNvidiaConnected = false;
    QDir drmDir(QStringLiteral("/sys/class/drm"));
    const QStringList entries = drmDir.entryList(QStringList{QStringLiteral("card*-*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& entry : entries) {
        QFile stFile(drmDir.filePath(entry + QStringLiteral("/status")));
        if (!stFile.open(QIODevice::ReadOnly))
            continue;
        const QByteArray st = stFile.readAll().trimmed();
        if (st != "connected")
            continue;
        const QString cardName = entry.section(QLatin1Char('-'), 0, 0);
        QFile vf(drmDir.filePath(cardName + QStringLiteral("/device/vendor")));
        if (!vf.open(QIODevice::ReadOnly))
            continue;
        const QByteArray vendor = vf.readAll().trimmed().toLower();
        if (vendor == "0x1002" || vendor == "0x8086")
            hasMesaConnected = true;
        else if (vendor == "0x10de")
            hasNvidiaConnected = true;
    }

    if (hasMesaConnected && !hasNvidiaConnected) {
        qputenv("__EGL_VENDOR_LIBRARY_FILENAMES", mesaJson.toUtf8());
    }
}

bool g_uiPluginLoaded = false;

const ZendropUiApi* loadUiPlugin(QString* errorOut = nullptr) {
    static const ZendropUiApi* cached = nullptr;
    if (cached)
        return cached;

    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates{
        appDir + QStringLiteral("/libzendrop_ui.so"),
        QDir::cleanPath(appDir + QStringLiteral("/../") + QString::fromUtf8(ZENDROP_INSTALL_LIBDIR) + QStringLiteral("/zendrop/libzendrop_ui.so")),
        QStringLiteral("/usr/lib/x86_64-linux-gnu/zendrop/libzendrop_ui.so"),
        QStringLiteral("/usr/lib/aarch64-linux-gnu/zendrop/libzendrop_ui.so"),
        QStringLiteral("/usr/lib64/zendrop/libzendrop_ui.so"),
        QStringLiteral("/usr/lib/zendrop/libzendrop_ui.so")
    };

    for (const QString& cand : candidates) {
        const QFileInfo fi(cand);
        if (!fi.exists() || !fi.isFile())
            continue;
        const QString canon = fi.canonicalFilePath();
        if (canon.isEmpty())
            continue;
        struct stat st{};
        if (::stat(QFile::encodeName(canon).constData(), &st) != 0)
            continue;
        // Defense-in-depth (CWE-426): reject world-writable plugin binaries or untrusted UIDs
        if ((st.st_mode & 0002) != 0 || (st.st_uid != 0 && st.st_uid != ::getuid()))
            continue;

        void* handle = ::dlopen(QFile::encodeName(canon).constData(), RTLD_NOW | RTLD_LOCAL);
        if (!handle) {
            if (errorOut) *errorOut = QString::fromUtf8(::dlerror());
            continue;
        }
        auto entry = reinterpret_cast<ZendropUiEntryFn>(::dlsym(handle, "zendrop_ui_entry"));
        if (entry) {
            cached = entry();
            if (cached) {
                g_uiPluginLoaded = true;
                return cached;
            }
        }
    }
    if (errorOut && errorOut->isEmpty())
        *errorOut = QStringLiteral("Unable to locate trusted libzendrop_ui.so");
    return nullptr;
}

} // namespace

int main(int argc, char* argv[]) {
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i)
        rawArgs.append(QString::fromLocal8Bit(argv[i]));

    // Route pure CLI subcommands through headless QCoreApplication (zero GUI overhead!)
    if (CliHandler::isCliCommand(rawArgs)) {
        return CliHandler::run(argc, argv);
    }

    bool isOverlayWorker = false;
    QStringList initialPaths;
    bool startInBackground = false;
    bool afterEndOfOptions = false;
    int previewWaveMode = -1;
    int previewFreezeMs = -1;
    int initialTab = -1;
    QString initialRemoteSubmode;
    QString winGeometrySpec;
    QString rawIpcCmd;

    auto normalizeArgPath = [](const QString& p) -> QString {
        if (p.isEmpty())
            return p;
        // Resolve relative filenames against caller's working directory (e.g. Nautilus/Caja scripts or CLI `./file`)
        // WITHOUT canonicalFilePath() so SafeFs/addLocalPaths leaf symlink detection stays 100% intact!
        return QFileInfo(p).isRelative() ? QDir::cleanPath(QDir::current().absoluteFilePath(p)) : p;
    };

    for (int i = 1; i < rawArgs.size(); ++i) {
        const QString& a = rawArgs[i];
        if (afterEndOfOptions) {
            if (!a.isEmpty())
                initialPaths.append(normalizeArgPath(a));
            continue;
        }
        if (a == QLatin1String("--")) {
            afterEndOfOptions = true;
        } else if (a == QLatin1String("--overlay-worker")) {
            isOverlayWorker = true;
        } else if (a == QLatin1String("--ipc-cmd") && i + 1 < rawArgs.size()) {
            rawIpcCmd = rawArgs[++i];
        } else if (a == QLatin1String("--background")) {
            startInBackground = true;
        } else if (a == QLatin1String("--preview-wave") && i + 1 < rawArgs.size()) {
            previewWaveMode = rawArgs[++i].toInt();
        } else if (a == QLatin1String("--preview-at-ms") && i + 1 < rawArgs.size()) {
            previewFreezeMs = rawArgs[++i].toInt();
        } else if (a == QLatin1String("--tab") && i + 1 < rawArgs.size()) {
            initialTab = rawArgs[++i].toInt();
        } else if (a == QLatin1String("--remote-submode") && i + 1 < rawArgs.size()) {
            initialRemoteSubmode = rawArgs[++i].trimmed().toLower();
        } else if (a == QLatin1String("--geometry") && i + 1 < rawArgs.size()) {
            winGeometrySpec = rawArgs[++i].trimmed();
        } else if (a == QLatin1String("send") || a == QLatin1String("--gui")) {
            continue;
        } else if (!a.startsWith(QLatin1Char('-'))) {
            initialPaths.append(normalizeArgPath(a));
        }
    }

    // Direct authenticated local IPC query/command helper (uses QCoreApplication, zero GUI overhead)
    if (!rawIpcCmd.isEmpty()) {
        QCoreApplication ipcApp(argc, argv);
        const QJsonDocument doc = QJsonDocument::fromJson(rawIpcCmd.toUtf8());
        if (!doc.isObject())
            return 2;
        QJsonObject resp;
        if (!SingleInstance::sendCommand(doc.object(), &resp, 1500))
            return 1;
        std::cout << QJsonDocument(resp).toJson(QJsonDocument::Compact).toStdString() << "\n";
        return 0;
    }

    // Single-instance handoff: forward files or activate existing running instance without duplicate listeners!
    if (!isOverlayWorker && previewWaveMode < 0 && initialTab < 0) {
        QJsonObject cmd;
        if (!initialPaths.isEmpty()) {
            QJsonArray arr;
            for (const QString& p : initialPaths) arr.append(p);
            cmd[QStringLiteral("action")] = QStringLiteral("send");
            cmd[QStringLiteral("paths")] = arr;
        } else if (startInBackground) {
            cmd[QStringLiteral("action")] = QStringLiteral("status");
        } else {
            cmd[QStringLiteral("action")] = QStringLiteral("activate");
        }
        if (SingleInstance::sendCommand(cmd, nullptr, 250)) {
            return 0;
        }
    }

    // Section 3 & Headless Safety: When started with --background while disabled or not opted in,
    // exit 0 BEFORE initializing QGuiApplication/Wayland/X11/EGL (zero resident processes, works headless too!)
    if (startInBackground && previewWaveMode < 0) {
        QCoreApplication preApp(argc, argv);
        preApp.setApplicationName(QStringLiteral("ZenDrop"));
        ConfigStore preCfg;
        QString preErr;
        if (preCfg.init({}, &preErr)) {
            const AppSettings ps = preCfg.settings();
            if (!ps.zendropEnabled || !ps.backgroundReceiving) {
                return 0;
            }
        }
    }

    configureHybridGpuMesaIfAppropriate();
    if (qEnvironmentVariableIsEmpty("QSG_TRANSIENT_IMAGES"))
        qputenv("QSG_TRANSIENT_IMAGES", "1");
    if (qEnvironmentVariableIsEmpty("PULSE_PROP_media.role"))
        qputenv("PULSE_PROP_media.role", "event");
    qunsetenv("QT_STYLE_OVERRIDE");
    qunsetenv("QT_QPA_PLATFORMTHEME");

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("ZenDrop"));
    app.setApplicationDisplayName(QStringLiteral("ZenDrop"));
    app.setApplicationVersion(QStringLiteral("1.1.0"));
    app.setDesktopFileName(QStringLiteral("io.github.zendrop.ZenDrop"));

    ConfigStore config;
    QString err;
    if (!config.init({}, &err)) {
        std::cerr << "ZenDrop config error: " << err.toStdString() << "\n";
        return 1;
    }

    const AppSettings cfg = config.settings();

    // Short-lived isolated overlay renderer process spawned on demand by background receiver
    if (isOverlayWorker) {
        const ZendropUiApi* ui = loadUiPlugin(&err);
        if (!ui) {
            std::cerr << "ZenDrop overlay worker error: " << err.toStdString() << "\n";
            return 1;
        }
        const RuntimeEnvironment env = EnvironmentDetector::detect(true);
        CaelestiaThemeAdapter caelestiaTheme;
        return ui->runOverlayWorker(argc, argv, &config, &caelestiaTheme, &env);
    }

    // Section 3: A disabled ZenDrop installation retains ZERO background processes & ZERO RAM
    if (startInBackground && previewWaveMode < 0 && (!cfg.zendropEnabled || !cfg.backgroundReceiving)) {
        return 0;
    }

    Identity identity;
    if (!identity.loadOrGenerate(config.identityDir(), &err)) {
        std::cerr << "ZenDrop identity error: " << err.toStdString() << "\n";
        return 1;
    }

    const RuntimeEnvironment env = EnvironmentDetector::detect(true);

    TransferEngine transferEngine(&identity, &config);
    DiscoveryService discovery;
    CaelestiaThemeAdapter caelestiaTheme;
    WorkerOverlayHost overlayHost(&config, env);
    AppController controller(&identity, &config, &discovery, &transferEngine, &caelestiaTheme, &overlayHost, env);

    auto ensureUiLoaded = [&]() -> QWindow* {
        QString uiErr;
        const ZendropUiApi* ui = loadUiPlugin(&uiErr);
        if (!ui) {
            std::cerr << "Failed to load ZenDrop UI module: " << uiErr.toStdString() << "\n";
            return nullptr;
        }
        const bool startHidden = false;
        return ui->ensureMainWindow(&controller, &config, &caelestiaTheme, &env, &overlayHost, startHidden);
    };
    controller.setUiLoaderCallback(ensureUiLoaded);
    controller.setUiUnloaderCallback([&controller, &overlayHost]() {
        if (g_uiPluginLoaded) {
            if (const ZendropUiApi* ui = loadUiPlugin())
                ui->destroyMainWindow(&controller, &overlayHost);
        }
    });

    controller.setLegacyTrayCallbacks(
        [&controller]() -> bool {
            const ZendropUiApi* ui = loadUiPlugin();
            return ui ? ui->setupLegacyTray(&controller) : false;
        },
        [](bool en, bool vis, bool canVis, const QString& status) {
            if (const ZendropUiApi* ui = loadUiPlugin())
                ui->syncLegacyTray(en, vis, canVis, status);
        });

    // Apply initial network policy (honours zendropEnabled, discoverable, allowIncomingRequests)
    controller.applyRuntimeNetworkPolicy();

    SingleInstance singleInst;
    if (!singleInst.startListening(&err)) {
        QJsonObject retryCmd;
        if (!initialPaths.isEmpty()) {
            QJsonArray arr;
            for (const QString& p : initialPaths) arr.append(p);
            retryCmd[QStringLiteral("action")] = QStringLiteral("send");
            retryCmd[QStringLiteral("paths")] = arr;
        } else if (startInBackground) {
            retryCmd[QStringLiteral("action")] = QStringLiteral("status");
        } else {
            retryCmd[QStringLiteral("action")] = QStringLiteral("activate");
        }
        SingleInstance::sendCommand(retryCmd, nullptr, 300);
        return 0;
    }
    singleInst.setStatusProvider([&controller]() { return controller.liveStatusJson(); });
    singleInst.setCustomCommandHandler([&controller, &config, &overlayHost](const QJsonObject& cmd) {
        const QString act = cmd.value(QStringLiteral("action")).toString();
        QJsonObject r{{QStringLiteral("ok"), true}};
        if (act == QLatin1String("reload_settings")) {
            config.reload();
            controller.applyRuntimeNetworkPolicy();
        } else if (act == QLatin1String("list_transfers")) {
            r[QStringLiteral("transfers")] = controller.liveTransfersJson();
        } else if (act == QLatin1String("pause_transfer")) {
            r[QStringLiteral("ok")] = controller.pauseTransfer(cmd.value(QStringLiteral("transferId")).toString());
        } else if (act == QLatin1String("resume_transfer")) {
            r[QStringLiteral("ok")] = controller.resumeTransfer(cmd.value(QStringLiteral("transferId")).toString());
        } else if (act == QLatin1String("cancel_transfer")) {
            const QString tid = cmd.value(QStringLiteral("transferId")).toString();
            if (tid.isEmpty()) r[QStringLiteral("ok")] = false;
            else controller.cancelTransfer(tid);
        } else if (act == QLatin1String("retry_transfer")) {
            const QString tid = cmd.value(QStringLiteral("transferId")).toString();
            if (tid.isEmpty()) r[QStringLiteral("ok")] = false;
            else controller.retryTransfer(tid);
        } else if (act == QLatin1String("promote_transfer")) {
            r[QStringLiteral("ok")] = controller.promoteQueuedTransfer(cmd.value(QStringLiteral("transferId")).toString());
        } else if (act == QLatin1String("pair_info")) {
            r[QStringLiteral("pairUri")] = controller.pairUri();
            r[QStringLiteral("localAddress")] = controller.localAddress();
            r[QStringLiteral("listenPort")] = controller.listenPort();
        } else if (act == QLatin1String("close_window")) {
            if (!controller.requestCloseMainWindowToBackground()) {
                controller.quitApplication();
            }
        } else if (act == QLatin1String("preview_wave")) {
            const int mode = cmd.value(QStringLiteral("mode")).toInt(0);
            const int freezeMs = cmd.value(QStringLiteral("freezeAtMs")).toInt(-1);
            controller.previewFluidWave(mode, freezeMs);
            if (freezeMs < 0 && (mode == 0 || mode == 3 || mode == 7)) {
                QTimer::singleShot(6300, &overlayHost, [&overlayHost]() {
                    overlayHost.dismissActive(true);
                });
            }
        } else if (act == QLatin1String("nearby_accept")) {
            QString sid = controller.pendingRequestMap().value(QStringLiteral("sessionId")).toString();
            if (sid.isEmpty()) {
                const QString tid = controller.pendingTransferOfferMap().value(QStringLiteral("transferId")).toString();
                if (!tid.isEmpty())
                    sid = QStringLiteral("offer:") + tid;
            }
            controller.acceptIncomingRequest(sid, cmd.value(QStringLiteral("trust")).toBool(false));
        } else if (act == QLatin1String("nearby_decline")) {
            QString sid = controller.pendingRequestMap().value(QStringLiteral("sessionId")).toString();
            if (sid.isEmpty()) {
                const QString tid = controller.pendingTransferOfferMap().value(QStringLiteral("transferId")).toString();
                if (!tid.isEmpty())
                    sid = QStringLiteral("offer:") + tid;
            }
            controller.declineIncomingRequest(sid);
        } else if (act == QLatin1String("remote_invite")) {
            QStringList paths;
            for (const QJsonValue& v : cmd.value(QStringLiteral("paths")).toArray())
                if (!v.toString().isEmpty()) paths.append(v.toString());
            if (!paths.isEmpty()) controller.addLocalPaths(paths);
            controller.createRemoteInvitation();
        } else if (act == QLatin1String("remote_join")) {
            controller.joinRemoteCode(cmd.value(QStringLiteral("code")).toString());
        } else if (act == QLatin1String("remote_accept")) {
            const QString sid = controller.remoteStateMap().value(QStringLiteral("sessionId")).toString();
            controller.acceptIncomingRequest(sid, false);
        } else if (act == QLatin1String("remote_decline")) {
            const QString sid = controller.remoteStateMap().value(QStringLiteral("sessionId")).toString();
            controller.declineIncomingRequest(sid);
        } else if (act == QLatin1String("remote_cancel")) {
            controller.cancelRemoteSession();
        } else if (act == QLatin1String("overlay_metrics")) {
            const OverlayMetrics m = overlayHost.lastMetrics();
            r[QStringLiteral("frames")] = m.frameCount;
            r[QStringLiteral("droppedFrames")] = m.droppedFrames;
            r[QStringLiteral("avgFps")] = m.avgFps;
            r[QStringLiteral("medianFrameMs")] = m.medianFrameMs;
            r[QStringLiteral("adapter")] = m.adapterUsed;
            r[QStringLiteral("blurMode")] = m.blurMode;
            r[QStringLiteral("suppressed")] = m.suppressed;
        } else {
            r[QStringLiteral("ok")] = false;
        }
        return r;
    });
    QObject::connect(&singleInst, &SingleInstance::sendFilesRequested, &controller, &AppController::preloadSharedPaths);
    QObject::connect(&singleInst, &SingleInstance::activateRequested, &controller, &AppController::showMainWindow);

    app.setQuitOnLastWindowClosed(!cfg.backgroundReceiving && previewWaveMode < 0);
    QObject::connect(&controller, &AppController::settingsChanged, &app, [&]() {
        app.setQuitOnLastWindowClosed(!config.settings().backgroundReceiving && previewWaveMode < 0);
    });

    // Setup native D-Bus StatusNotifierItem tray (zero Qt6::Widgets / QML overhead!)
    controller.setupTray(nullptr);

    const bool deferQmlForBackground = (startInBackground && cfg.backgroundReceiving &&
                                        initialPaths.isEmpty() && previewWaveMode < 0 && initialTab < 0) ||
                                       (previewWaveMode >= 0 && initialPaths.isEmpty() && initialTab < 0);

    QWindow* mainWindow = nullptr;
    if (!deferQmlForBackground) {
        mainWindow = ensureUiLoaded();
        if (!mainWindow) {
            std::cerr << "Failed to load ZenDrop UI.\n";
            return 1;
        }
        if (config.settings().zendropEnabled && config.settings().onboardingCompleted && !discovery.isBrowsing()) {
            discovery.startBrowsing();
        }
    }
    ::malloc_trim(0);

    if (!initialPaths.isEmpty())
        controller.preloadSharedPaths(initialPaths);

    if (mainWindow && !winGeometrySpec.isEmpty()) {
        const QStringList gp = winGeometrySpec.split(QLatin1Char(','));
        if (gp.size() == 4)
            mainWindow->setGeometry(gp[0].toInt(), gp[1].toInt(), gp[2].toInt(), gp[3].toInt());
    }

    if (initialTab >= 0) {
        QTimer::singleShot(150, &controller, [&controller, mainWindow, initialTab, initialRemoteSubmode]() {
            if (mainWindow && !initialRemoteSubmode.isEmpty())
                mainWindow->setProperty("initialRemoteSubmode", initialRemoteSubmode);
            emit controller.navigateToTab(initialTab);
        });
    }

    if (previewWaveMode >= 0) {
        // Run preview directly via in-process OverlayController so --preview-wave / --preview-at-ms
        // renders synchronously in the current process for deterministic visual QA & frame benchmarks
        const ZendropUiApi* ui = loadUiPlugin(&err);
        if (!ui) {
            std::cerr << "Failed to load UI module for preview: " << err.toStdString() << "\n";
            return 1;
        }
        ui->attachStandaloneOverlay(&config, &caelestiaTheme, &env, &overlayHost);
        QObject::connect(&overlayHost, &IOverlayHost::overlayFinished, &app, [&app, previewFreezeMs](const OverlayMetrics& m) {
            std::cout << "{\"overlayMetrics\":{\"adapter\":\"" << m.adapterUsed.toStdString()
                      << "\",\"blurMode\":\"" << m.blurMode.toStdString()
                      << "\",\"preset\":\"" << m.presetUsed.toStdString()
                      << "\",\"refreshHz\":" << m.displayRefreshHz
                      << ",\"captureMs\":" << m.captureMs
                      << ",\"firstFrameLatencyMs\":" << m.firstFrameLatencyMs
                      << ",\"frames\":" << m.frameCount
                      << ",\"droppedFrames\":" << m.droppedFrames
                      << ",\"droppedFramePct\":" << m.droppedFramePct
                      << ",\"avgFps\":" << m.avgFps
                      << ",\"medianFrameMs\":" << m.medianFrameMs
                      << ",\"p95FrameMs\":" << m.p95FrameMs
                      << ",\"p99FrameMs\":" << m.p99FrameMs
                      << ",\"maxFrameMs\":" << m.maxFrameMs
                      << ",\"cpuSyncMedianMs\":" << m.cpuSyncMedianMs
                      << ",\"gpuRenderMedianMs\":" << m.gpuRenderMedianMs
                      << ",\"waveDurationMs\":" << m.waveDurationMs
                      << ",\"durationMs\":" << m.durationMs
                      << ",\"coalesced\":" << m.coalescedEvents
                      << ",\"suppressed\":" << (m.suppressed ? "true" : "false")
                      << "}}\n" << std::flush;
            if (previewFreezeMs < 0) {
                QTimer::singleShot(20, &app, &QCoreApplication::quit);
            }
        });
        QTimer::singleShot(180, &controller, [&controller, &overlayHost, previewWaveMode, previewFreezeMs]() {
            controller.previewFluidWave(previewWaveMode, previewFreezeMs);
            if (previewFreezeMs < 0 && (previewWaveMode == 0 || previewWaveMode == 3 || previewWaveMode == 7)) {
                QTimer::singleShot(2850, &overlayHost, [&overlayHost]() {
                    overlayHost.dismissActive(true);
                });
            }
        });
    }

    const int exitCode = app.exec();
    overlayHost.dismissActive(false);
    SoundEngine::instance().shutdown();
    if (g_uiPluginLoaded) {
        if (const ZendropUiApi* ui = loadUiPlugin()) {
            ui->destroyMainWindow(&controller, &overlayHost);
        }
    }
    return exitCode;
}
