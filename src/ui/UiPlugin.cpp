#include "UiPlugin.h"
#include "../core/SoundEngine.h"
#include "../overlay/OverlayController.h"

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSocketNotifier>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QTimer>
#include <iostream>
#include <malloc.h>
#include <memory>
#include <unistd.h>

// Ensure Qt static resource initializer inside MODULE shared object is registered when dlopened!
static void initZendropQrcOnce() {
    static bool initialized = false;
    if (!initialized) {
        initialized = true;
        Q_INIT_RESOURCE(zendrop);
    }
}

namespace zendrop {
namespace {

struct UiState {
    bool styleInitialized = false;
    std::unique_ptr<QQmlApplicationEngine> qmlEngine;
    std::unique_ptr<OverlayController> inProcOverlay;
    QPointer<QQuickWindow> mainWindow;

    // Optional XEmbed fallback tray (only created if D-Bus StatusNotifierWatcher is absent AND QApplication is active)
    QPointer<QSystemTrayIcon> legacyTray;
    QPointer<QMenu> legacyMenu;
    QPointer<QAction> legacyEnabledAct;
    QPointer<QAction> legacyVisibleAct;
    QPointer<QAction> legacyStatusAct;
};

UiState& state() {
    static UiState s;
    return s;
}

void ensureStyleOnce() {
    initZendropQrcOnce();
    UiState& st = state();
    if (!st.styleInitialized) {
        st.styleInitialized = true;
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        if (auto* gapp = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
            gapp->setWindowIcon(QIcon(QStringLiteral(":/icons/zendrop.svg")));
        }
    }
}

void apiDestroyMainWindow(AppController* controller, WorkerOverlayHost* overlayProxy) {
    UiState& st = state();
    if (overlayProxy && overlayProxy->inProcessDelegate() == st.inProcOverlay.get()) {
        overlayProxy->setInProcessDelegate(nullptr);
    }
    if (controller) {
        controller->attachMainWindow(nullptr);
    }
    if (st.inProcOverlay) {
        st.inProcOverlay->dismissActive(false);
        st.inProcOverlay->attachQmlEngine(nullptr);
        st.inProcOverlay.reset();
    }
    if (st.mainWindow) {
        st.mainWindow->hide();
        st.mainWindow = nullptr;
    }
    if (st.qmlEngine) {
        st.qmlEngine->collectGarbage();
        st.qmlEngine->trimComponentCache();
        st.qmlEngine->clearComponentCache();
        st.qmlEngine.reset();
    }
    ::malloc_trim(0);
}

void apiAttachStandaloneOverlay(ConfigStore* config,
                                CaelestiaThemeAdapter* caelestia,
                                const RuntimeEnvironment* env,
                                WorkerOverlayHost* overlayProxy) {
    ensureStyleOnce();
    UiState& st = state();
    if (!st.qmlEngine)
        st.qmlEngine = std::make_unique<QQmlApplicationEngine>();
    if (!st.inProcOverlay)
        st.inProcOverlay = std::make_unique<OverlayController>(st.qmlEngine.get(), config, caelestia, *env);
    if (overlayProxy)
        overlayProxy->setInProcessDelegate(st.inProcOverlay.get());
}

QWindow* apiEnsureMainWindow(AppController* controller,
                             ConfigStore* /*config*/,
                             CaelestiaThemeAdapter* /*caelestia*/,
                             const RuntimeEnvironment* /*env*/,
                             WorkerOverlayHost* /*overlayProxy*/,
                             bool startHidden) {
    // Main.qml and all 6 application views are pure 2D controls/vectors (zero ShaderEffect/MultiEffect).
    // Using Qt Quick's native 2D renderer for the main window keeps Application-Open PSS ~70 MiB (< 100 MiB target),
    // avoids pinning 42 MiB of Mesa libLLVM.so into the resident process, and lets closing to tray return to ~26 MiB,
    // while all animations & frosted-glass notifications render on GPU RHI/QSB at 144 Hz via --overlay-worker!
    if (qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND") && qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND") &&
        qEnvironmentVariableIntValue("ZENDROP_MAIN_RHI") != 1) {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }
    ensureStyleOnce();
    UiState& st = state();
    if (st.qmlEngine && st.mainWindow)
        return st.mainWindow;

    st.qmlEngine = std::make_unique<QQmlApplicationEngine>();
    st.qmlEngine->rootContext()->setContextProperty(QStringLiteral("App"), controller);
    st.qmlEngine->rootContext()->setContextProperty(QStringLiteral("StartHidden"), startHidden);
    st.qmlEngine->load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (!st.qmlEngine->rootObjects().isEmpty()) {
        st.mainWindow = qobject_cast<QQuickWindow*>(st.qmlEngine->rootObjects().first());
        if (st.mainWindow) {
            controller->attachMainWindow(st.mainWindow);
        }
    }
    return st.mainWindow;
}

int apiRunOverlayWorker(int /*argc*/,
                        char** /*argv*/,
                        ConfigStore* config,
                        CaelestiaThemeAdapter* caelestia,
                        const RuntimeEnvironment* env) {
    ensureStyleOnce();
    auto* app = QCoreApplication::instance();
    if (!app)
        return 1;

    QQmlEngine engine;
    OverlayController overlay(&engine, config, caelestia, *env);

    auto writeJson = [](const QJsonObject& obj) {
        const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
        std::cout << bytes.constData() << "\n" << std::flush;
    };

    QTimer idleExitTimer;
    idleExitTimer.setSingleShot(true);
    idleExitTimer.setInterval(90);
    QObject::connect(&idleExitTimer, &QTimer::timeout, app, [&overlay, app]() {
        if (!overlay.isActive()) {
            app->quit();
        }
    });

    QObject::connect(&overlay, &OverlayController::requestAccepted, app,
                     [&writeJson](const QString& sid, bool trust) {
        writeJson(QJsonObject{
            {QStringLiteral("ev"), QStringLiteral("accepted")},
            {QStringLiteral("sessionId"), sid},
            {QStringLiteral("trustPeer"), trust}
        });
    });
    QObject::connect(&overlay, &OverlayController::requestDeclined, app,
                     [&writeJson](const QString& sid) {
        writeJson(QJsonObject{
            {QStringLiteral("ev"), QStringLiteral("declined")},
            {QStringLiteral("sessionId"), sid}
        });
    });
    QObject::connect(&overlay, &OverlayController::pendingRequestCancelled, app,
                     [&writeJson](const QString& sid) {
        writeJson(QJsonObject{
            {QStringLiteral("ev"), QStringLiteral("cancelled")},
            {QStringLiteral("sessionId"), sid}
        });
    });
    QObject::connect(&overlay, &OverlayController::fallbackNoticeNeeded, app,
                     [&writeJson](const QString& title, const QString& body) {
        writeJson(QJsonObject{
            {QStringLiteral("ev"), QStringLiteral("fallbackNotice")},
            {QStringLiteral("title"), title},
            {QStringLiteral("body"), body}
        });
    });
    QObject::connect(&overlay, &OverlayController::overlayFinished, app,
                     [&writeJson, &idleExitTimer, &overlay](const OverlayMetrics& m) {
        writeJson(QJsonObject{
            {QStringLiteral("ev"), QStringLiteral("finished")},
            {QStringLiteral("adapter"), m.adapterUsed},
            {QStringLiteral("blurMode"), m.blurMode},
            {QStringLiteral("preset"), m.presetUsed},
            {QStringLiteral("refreshHz"), m.displayRefreshHz},
            {QStringLiteral("captureMs"), m.captureMs},
            {QStringLiteral("firstFrameLatencyMs"), m.firstFrameLatencyMs},
            {QStringLiteral("frames"), m.frameCount},
            {QStringLiteral("droppedFrames"), m.droppedFrames},
            {QStringLiteral("droppedFramePct"), m.droppedFramePct},
            {QStringLiteral("avgFps"), m.avgFps},
            {QStringLiteral("medianFrameMs"), m.medianFrameMs},
            {QStringLiteral("p95FrameMs"), m.p95FrameMs},
            {QStringLiteral("p99FrameMs"), m.p99FrameMs},
            {QStringLiteral("maxFrameMs"), m.maxFrameMs},
            {QStringLiteral("cpuSyncMedianMs"), m.cpuSyncMedianMs},
            {QStringLiteral("gpuRenderMedianMs"), m.gpuRenderMedianMs},
            {QStringLiteral("waveDurationMs"), m.waveDurationMs},
            {QStringLiteral("durationMs"), m.durationMs},
            {QStringLiteral("coalesced"), m.coalescedEvents},
            {QStringLiteral("suppressed"), m.suppressed},
            {QStringLiteral("suppressReason"), m.suppressReason}
        });
        if (!overlay.isActive()) {
            idleExitTimer.start();
        }
    });

    auto stdinBuf = std::make_shared<QByteArray>();
    auto* notifier = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, app);
    QObject::connect(notifier, &QSocketNotifier::activated, app,
                     [notifier, stdinBuf, config, &overlay, &idleExitTimer, &writeJson, app]() {
        char chunk[4096];
        const ssize_t n = ::read(STDIN_FILENO, chunk, sizeof(chunk));
        if (n <= 0) {
            notifier->setEnabled(false);
            overlay.dismissActive(false);
            app->quit();
            return;
        }
        if (stdinBuf->size() + n > 65536) {
            notifier->setEnabled(false);
            app->quit();
            return;
        }
        stdinBuf->append(chunk, static_cast<qsizetype>(n));
        while (true) {
            const int nl = stdinBuf->indexOf('\n');
            if (nl < 0)
                break;
            const QByteArray raw = stdinBuf->left(nl).trimmed();
            stdinBuf->remove(0, nl + 1);
            if (raw.isEmpty())
                continue;
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            if (!doc.isObject())
                continue;
            idleExitTimer.stop();
            config->reload();
            const QJsonObject o = doc.object();
            const QString cmd = o.value(QStringLiteral("cmd")).toString();

            auto toStrList = [](const QJsonArray& arr) {
                QStringList out;
                for (const QJsonValue& v : arr)
                    out.append(v.toString());
                return out;
            };

            bool ok = false;
            QString fbTitle, fbBody;
            if (cmd == QLatin1String("incoming")) {
                fbTitle = QStringLiteral("ZenDrop request from ") + o.value(QStringLiteral("senderName")).toString();
                fbBody = o.value(QStringLiteral("description")).toString();
                ok = overlay.showIncomingRequest(
                    o.value(QStringLiteral("sessionId")).toString(),
                    o.value(QStringLiteral("senderName")).toString(),
                    o.value(QStringLiteral("shortFingerprint")).toString(),
                    o.value(QStringLiteral("authStatusText")).toString(),
                    o.value(QStringLiteral("sasCode")).toString(),
                    o.value(QStringLiteral("verified")).toBool(),
                    o.value(QStringLiteral("fileCount")).toInt(),
                    o.value(QStringLiteral("totalSizeText")).toString(),
                    toStrList(o.value(QStringLiteral("filePreviewNames")).toArray()),
                    o.value(QStringLiteral("description")).toString(),
                    o.value(QStringLiteral("allowTrustPin")).toBool(true),
                    o.value(QStringLiteral("isRemote")).toBool(false));
            } else if (cmd == QLatin1String("sender_pending")) {
                fbTitle = QStringLiteral("Waiting for ") + o.value(QStringLiteral("peerName")).toString();
                fbBody = o.value(QStringLiteral("description")).toString();
                ok = overlay.showSenderPendingApproval(
                    o.value(QStringLiteral("sessionId")).toString(),
                    o.value(QStringLiteral("peerName")).toString(),
                    o.value(QStringLiteral("authStatusText")).toString(),
                    o.value(QStringLiteral("verifierCode")).toString(),
                    o.value(QStringLiteral("fileCount")).toInt(),
                    o.value(QStringLiteral("totalSizeText")).toString(),
                    toStrList(o.value(QStringLiteral("filePreviewNames")).toArray()),
                    o.value(QStringLiteral("description")).toString(),
                    o.value(QStringLiteral("withWave")).toBool(true));
            } else if (cmd == QLatin1String("confirmed")) {
                fbTitle = QStringLiteral("Connected to ") + o.value(QStringLiteral("peerName")).toString();
                fbBody = o.value(QStringLiteral("channelSubtitle")).toString();
                ok = overlay.showConnectionConfirmed(
                    o.value(QStringLiteral("peerName")).toString(),
                    o.value(QStringLiteral("channelSubtitle")).toString());
            } else if (cmd == QLatin1String("completed")) {
                fbTitle = QStringLiteral("ZenDrop transfer complete");
                fbBody = o.value(QStringLiteral("summary")).toString();
                ok = overlay.showTransferComplete(
                    o.value(QStringLiteral("summary")).toString(),
                    o.value(QStringLiteral("withWave")).toBool(true));
            } else if (cmd == QLatin1String("toast")) {
                fbTitle = o.value(QStringLiteral("title")).toString();
                fbBody = o.value(QStringLiteral("subtitle")).toString();
                ok = overlay.showStatusToast(
                    o.value(QStringLiteral("stateKind")).toString(),
                    o.value(QStringLiteral("title")).toString(),
                    o.value(QStringLiteral("subtitle")).toString());
            } else if (cmd == QLatin1String("preview")) {
                const int mode = o.value(QStringLiteral("mode")).toInt(0);
                const int freezeMs = o.value(QStringLiteral("freezeAtMs")).toInt(-1);
                ok = overlay.showPreviewWave(mode, freezeMs);
                if (ok && freezeMs < 0 && (mode == 0 || mode == 3 || mode == 7)) {
                    QTimer::singleShot(6300, &overlay, [&overlay]() {
                        overlay.dismissActive(true);
                    });
                }
            } else if (cmd == QLatin1String("dismiss")) {
                overlay.dismissActive(o.value(QStringLiteral("graceful")).toBool(true));
                ok = overlay.isActive();
            }
            if (!ok && !fbTitle.isEmpty()) {
                writeJson(QJsonObject{
                    {QStringLiteral("ev"), QStringLiteral("fallbackNotice")},
                    {QStringLiteral("title"), fbTitle},
                    {QStringLiteral("body"), fbBody}
                });
            }
            if (!ok && !overlay.isActive()) {
                idleExitTimer.start();
            }
        }
    });

    const int rc = app->exec();
    overlay.dismissActive(false);
    overlay.attachQmlEngine(nullptr);
    SoundEngine::instance().shutdown();
    return rc;
}

bool apiSetupLegacyTray(AppController* controller) {
    initZendropQrcOnce();
    if (!qobject_cast<QApplication*>(QCoreApplication::instance()))
        return false;
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return false;
    UiState& st = state();
    if (st.legacyTray)
        return true;

    const bool sysDark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    const QString iconRes = sysDark
        ? QStringLiteral(":/icons/zendrop-tray-dark.svg")
        : QStringLiteral(":/icons/zendrop-tray-light.svg");

    st.legacyTray = new QSystemTrayIcon(QIcon(iconRes), controller);
    st.legacyMenu = new QMenu();
    QAction* openAct = st.legacyMenu->addAction(QStringLiteral("Open ZenDrop"));
    st.legacyMenu->addSeparator();
    st.legacyEnabledAct = st.legacyMenu->addAction(QStringLiteral("ZenDrop Enabled"));
    st.legacyEnabledAct->setCheckable(true);
    st.legacyVisibleAct = st.legacyMenu->addAction(QStringLiteral("Visible to Nearby Devices"));
    st.legacyVisibleAct->setCheckable(true);
    st.legacyStatusAct = st.legacyMenu->addAction(QStringLiteral("Status: Ready"));
    st.legacyStatusAct->setEnabled(false);
    st.legacyMenu->addSeparator();
    QAction* recvAct = st.legacyMenu->addAction(QStringLiteral("Open Received Folder"));
    QAction* quitAct = st.legacyMenu->addAction(QStringLiteral("Quit ZenDrop"));

    QObject::connect(openAct, &QAction::triggered, controller, &AppController::showMainWindow);
    QObject::connect(st.legacyEnabledAct, &QAction::triggered, controller, [controller](bool checked) {
        controller->setSetting(QStringLiteral("zendropEnabled"), checked);
    });
    QObject::connect(st.legacyVisibleAct, &QAction::triggered, controller, [controller](bool checked) {
        if (checked)
            controller->setSetting(QStringLiteral("hiddenTrustedOnly"), false);
        controller->setSetting(QStringLiteral("discoverable"), checked);
    });
    QObject::connect(recvAct, &QAction::triggered, controller, &AppController::openReceivedFolder);
    QObject::connect(quitAct, &QAction::triggered, controller, &AppController::quitApplication);
    QObject::connect(st.legacyTray, &QSystemTrayIcon::activated, controller,
                     [controller](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger)
            controller->showMainWindow();
    });

    st.legacyTray->setContextMenu(st.legacyMenu);
    st.legacyTray->show();
    return true;
}

void apiSyncLegacyTray(bool zendropEnabled,
                       bool nearbyVisible,
                       bool canToggleVisible,
                       const QString& statusLine) {
    UiState& st = state();
    if (!st.legacyTray)
        return;
    if (st.legacyEnabledAct)
        st.legacyEnabledAct->setChecked(zendropEnabled);
    if (st.legacyVisibleAct) {
        st.legacyVisibleAct->setEnabled(canToggleVisible);
        st.legacyVisibleAct->setChecked(nearbyVisible);
    }
    if (st.legacyStatusAct)
        st.legacyStatusAct->setText(statusLine);
    st.legacyTray->setToolTip(QStringLiteral("ZenDrop — ") + statusLine);
}

const ZendropUiApi kUiApi{
    &apiEnsureMainWindow,
    &apiAttachStandaloneOverlay,
    &apiDestroyMainWindow,
    &apiRunOverlayWorker,
    &apiSetupLegacyTray,
    &apiSyncLegacyTray
};

} // namespace
} // namespace zendrop

extern "C" Q_DECL_EXPORT const zendrop::ZendropUiApi* zendrop_ui_entry() {
    return &zendrop::kUiApi;
}
