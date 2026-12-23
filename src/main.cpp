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
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <iostream>

using namespace zendrop;

int main(int argc, char* argv[]) {
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i)
        rawArgs.append(QString::fromLocal8Bit(argv[i]));

    // Route pure CLI subcommands through headless QCoreApplication (zero GUI overhead!)
    if (CliHandler::isCliCommand(rawArgs)) {
        return CliHandler::run(argc, argv);
    }

    // Collect any files/folders passed via Thunar (`zendrop %F`) or `zendrop send <paths>`
    QStringList initialPaths;
    bool startInBackground = false;
    int previewWaveMode = -1;
    int previewFreezeMs = -1;
    int initialTab = -1;
    for (int i = 1; i < rawArgs.size(); ++i) {
        const QString& a = rawArgs[i];
        if (a == QLatin1String("--background")) {
            startInBackground = true;
        } else if (a == QLatin1String("--preview-wave") && i + 1 < rawArgs.size()) {
            previewWaveMode = rawArgs[++i].toInt();
        } else if (a == QLatin1String("--preview-at-ms") && i + 1 < rawArgs.size()) {
            previewFreezeMs = rawArgs[++i].toInt();
        } else if (a == QLatin1String("--tab") && i + 1 < rawArgs.size()) {
            initialTab = rawArgs[++i].toInt();
        } else if (a == QLatin1String("send") || a == QLatin1String("--gui")) {
            continue;
        } else if (!a.startsWith(QLatin1Char('-'))) {
            initialPaths.append(a);
        }
    }

    // Single-instance handoff: forward files or activate existing running window without duplicate listeners!
    if (previewWaveMode < 0 && initialTab < 0) {
        QJsonObject cmd;
        if (!initialPaths.isEmpty()) {
            QJsonArray arr;
            for (const QString& p : initialPaths) arr.append(p);
            cmd[QStringLiteral("action")] = QStringLiteral("send");
            cmd[QStringLiteral("paths")] = arr;
        } else {
            cmd[QStringLiteral("action")] = QStringLiteral("activate");
        }
        if (SingleInstance::sendCommand(cmd, nullptr, 250)) {
            return 0;
        }
    }

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QApplication app(argc, argv);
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

    Identity identity;
    if (!identity.loadOrGenerate(config.identityDir(), &err)) {
        std::cerr << "ZenDrop identity error: " << err.toStdString() << "\n";
        return 1;
    }

    const RuntimeEnvironment env = EnvironmentDetector::detect(true);

    TransferEngine transferEngine(&identity, &config);
    if (!transferEngine.startListening(config.settings().listenPort, &err)) {
        std::cerr << "ZenDrop listen warning: " << err.toStdString() << "\n";
    }

    DiscoveryService discovery;
    const AppSettings cfg = config.settings();
    discovery.configure(identity.deviceId(), cfg.deviceName, cfg.avatarId, transferEngine.listenPort(), cfg.preferredInterface);
    discovery.startBrowsing();
    if (cfg.onboardingCompleted && cfg.discoverable && !cfg.hiddenTrustedOnly)
        discovery.setDiscoverable(true);

    CaelestiaThemeAdapter caelestiaTheme;
    QQmlApplicationEngine qmlEngine;
    OverlayController overlayController(&qmlEngine, &config, &caelestiaTheme, env);
    AppController controller(&identity, &config, &discovery, &transferEngine, &caelestiaTheme, &overlayController, env);

    SingleInstance singleInst;
    singleInst.startListening();
    singleInst.setStatusProvider([&controller]() { return controller.liveStatusJson(); });
    QObject::connect(&singleInst, &SingleInstance::sendFilesRequested, &controller, &AppController::preloadSharedPaths);

    if (!initialPaths.isEmpty())
        controller.preloadSharedPaths(initialPaths);

    app.setQuitOnLastWindowClosed(!cfg.backgroundReceiving);
    QObject::connect(&controller, &AppController::settingsChanged, &app, [&]() {
        app.setQuitOnLastWindowClosed(!config.settings().backgroundReceiving);
    });

    qmlEngine.rootContext()->setContextProperty(QStringLiteral("App"), &controller);
    qmlEngine.rootContext()->setContextProperty(QStringLiteral("StartHidden"), startInBackground && cfg.backgroundReceiving);
    qmlEngine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (qmlEngine.rootObjects().isEmpty()) {
        std::cerr << "Failed to load ZenDrop UI.\n";
        return 1;
    }

    auto* mainWindow = qobject_cast<QQuickWindow*>(qmlEngine.rootObjects().first());
    if (mainWindow) {
        controller.setupTray(mainWindow);
        if (startInBackground && cfg.backgroundReceiving) {
            mainWindow->hide();
        }
        QObject::connect(&singleInst, &SingleInstance::activateRequested, mainWindow, [mainWindow]() {
            mainWindow->show();
            mainWindow->raise();
            mainWindow->requestActivate();
        });
    }

    if (initialTab >= 0) {
        QTimer::singleShot(150, &controller, [&controller, initialTab]() {
            emit controller.navigateToTab(initialTab);
        });
    }

    if (previewWaveMode >= 0) {
        QObject::connect(&overlayController, &OverlayController::overlayFinished, &app, [](const OverlayMetrics& m) {
            std::cout << "{\"overlayMetrics\":{\"adapter\":\"" << m.adapterUsed.toStdString()
                      << "\",\"blurMode\":\"" << m.blurMode.toStdString()
                      << "\",\"preset\":\"" << m.presetUsed.toStdString()
                      << "\",\"refreshHz\":" << m.displayRefreshHz
                      << ",\"captureMs\":" << m.captureMs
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
        });
        QTimer::singleShot(250, &controller, [&controller, previewWaveMode, previewFreezeMs]() {
            controller.previewFluidWave(previewWaveMode, previewFreezeMs);
        });
    }

    return app.exec();
}
