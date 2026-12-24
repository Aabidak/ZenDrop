#include "cli/CliHandler.h"
#include "core/Config.h"
#include "core/Discovery.h"
#include "core/Environment.h"
#include "core/Identity.h"
#include "core/SingleInstance.h"
#include "core/TransferEngine.h"
#include "overlay/CaelestiaThemeAdapter.h"
#include "overlay/OverlayController.h"
#include "ui/AppController.h"

#include <QApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonObject>
#include <QPixmapCache>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <iostream>
#include <malloc.h>
#include <memory>

using namespace zendrop;

int main(int argc, char* argv[]) {
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i)
        rawArgs.append(QString::fromLocal8Bit(argv[i]));

    // Route pure CLI subcommands through headless QCoreApplication (zero GUI overhead!)
    if (CliHandler::isCliCommand(rawArgs)) {
        return CliHandler::run(argc, argv);
    }

    // Collect any files/folders passed via Thunar (`zendrop send -- %F`), `.desktop` (`zendrop -- %F`), or CLI
    QStringList initialPaths;
    bool startInBackground = false;
    bool afterEndOfOptions = false;
    int previewWaveMode = -1;
    int previewFreezeMs = -1;
    int initialTab = -1;
    QString initialRemoteSubmode;
    QString winGeometrySpec;
    for (int i = 1; i < rawArgs.size(); ++i) {
        const QString& a = rawArgs[i];
        if (afterEndOfOptions) {
            if (!a.isEmpty())
                initialPaths.append(a);
            continue;
        }
        if (a == QLatin1String("--")) {
            afterEndOfOptions = true;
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
            initialPaths.append(a);
        }
    }

    // Single-instance handoff: forward files or activate existing running instance without duplicate listeners!
    if (previewWaveMode < 0 && initialTab < 0) {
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

    // Minimize retained CPU image copies & avoid loading external Kvantum widget SVG themes just for tray QMenu
    if (qEnvironmentVariableIsEmpty("QSG_TRANSIENT_IMAGES"))
        qputenv("QSG_TRANSIENT_IMAGES", "1");
    qunsetenv("QT_STYLE_OVERRIDE");

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QApplication::setStyle(QStringLiteral("Fusion"));
    QApplication app(argc, argv);
    QPixmapCache::setCacheLimit(2048);
    app.setApplicationName(QStringLiteral("ZenDrop"));
    app.setApplicationDisplayName(QStringLiteral("ZenDrop"));
    app.setApplicationVersion(QStringLiteral("1.0.0"));
    app.setDesktopFileName(QStringLiteral("io.github.zendrop.ZenDrop"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/zendrop.svg")));

    ConfigStore config;
    QString err;
    if (!config.init({}, &err)) {
        std::cerr << "ZenDrop config error: " << err.toStdString() << "\n";
        return 1;
    }

    const AppSettings cfg = config.settings();
    // Section 5.D: A fully disabled ZenDrop installation should not retain unnecessary background processes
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
    OverlayController overlayController(nullptr, &config, &caelestiaTheme, env);
    AppController controller(&identity, &config, &discovery, &transferEngine, &caelestiaTheme, &overlayController, env);

    // Apply initial network policy (honours zendropEnabled, discoverable, allowIncomingRequests)
    controller.applyRuntimeNetworkPolicy();

    std::unique_ptr<QQmlApplicationEngine> qmlEngine;
    QQuickWindow* mainWindow = nullptr;

    auto ensureUiLoaded = [&]() -> QWindow* {
        if (qmlEngine)
            return mainWindow;
        qmlEngine = std::make_unique<QQmlApplicationEngine>();
        overlayController.attachQmlEngine(qmlEngine.get());
        qmlEngine->rootContext()->setContextProperty(QStringLiteral("App"), &controller);
        qmlEngine->rootContext()->setContextProperty(QStringLiteral("StartHidden"), startInBackground && config.settings().backgroundReceiving);
        qmlEngine->load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
        if (!qmlEngine->rootObjects().isEmpty()) {
            mainWindow = qobject_cast<QQuickWindow*>(qmlEngine->rootObjects().first());
            controller.attachMainWindow(mainWindow);
        }
        return mainWindow;
    };
    controller.setUiLoaderCallback(ensureUiLoaded);

    SingleInstance singleInst;
    singleInst.startListening();
    singleInst.setStatusProvider([&controller]() { return controller.liveStatusJson(); });
    singleInst.setCustomCommandHandler([&controller, &overlayController](const QJsonObject& cmd) {
        const QString act = cmd.value(QStringLiteral("action")).toString();
        QJsonObject r{{QStringLiteral("ok"), true}};
        if (act == QLatin1String("remote_invite")) {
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
            const OverlayMetrics m = overlayController.lastMetrics();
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

    app.setQuitOnLastWindowClosed(!cfg.backgroundReceiving);
    QObject::connect(&controller, &AppController::settingsChanged, &app, [&]() {
        app.setQuitOnLastWindowClosed(!config.settings().backgroundReceiving);
    });

    // Setup lightweight system tray (works both before and after lazy QML initialization!)
    controller.setupTray(nullptr);

    const bool deferQmlForBackground = startInBackground && cfg.backgroundReceiving &&
                                       initialPaths.isEmpty() && previewWaveMode < 0 && initialTab < 0;

    if (!deferQmlForBackground) {
        if (!ensureUiLoaded()) {
            std::cerr << "Failed to load ZenDrop UI.\n";
            return 1;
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
        QTimer::singleShot(150, &controller, [&controller, &mainWindow, initialTab, initialRemoteSubmode]() {
            if (mainWindow && !initialRemoteSubmode.isEmpty())
                mainWindow->setProperty("initialRemoteSubmode", initialRemoteSubmode);
            emit controller.navigateToTab(initialTab);
        });
    }

    if (previewWaveMode >= 0) {
        QObject::connect(&overlayController, &OverlayController::overlayFinished, &app, [&app, previewFreezeMs](const OverlayMetrics& m) {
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
        QTimer::singleShot(250, &controller, [&controller, &overlayController, previewWaveMode, previewFreezeMs]() {
            controller.previewFluidWave(previewWaveMode, previewFreezeMs);
            if (previewFreezeMs < 0 && (previewWaveMode == 0 || previewWaveMode == 3 || previewWaveMode == 7)) {
                QTimer::singleShot(2850, &overlayController, [&overlayController]() {
                    overlayController.dismissActive(true);
                });
            }
        });
    }

    const int exitCode = app.exec();
    overlayController.dismissActive(false);
    overlayController.attachQmlEngine(nullptr);
    qmlEngine.reset();
    return exitCode;
}
