#include "OverlayController.h"
#include "WaylandOverlayAdapter.h"
#include "X11OverlayAdapter.h"

#include <QCursor>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QScreen>
#include <QStyleHints>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <unistd.h>

namespace zendrop {

OverlayController::OverlayController(QQmlEngine* engine,
                                     ConfigStore* config,
                                     CaelestiaThemeAdapter* caelestia,
                                     const RuntimeEnvironment& env,
                                     QObject* parent)
    : QObject(parent), m_config(config), m_caelestia(caelestia), m_env(env) {
    attachQmlEngine(engine);

    if (auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::screenAdded, this, [this](QScreen*) {
            if (!m_waveWindows.isEmpty())
                destroyWaveWindowsNow();
        });
        connect(app, &QGuiApplication::screenRemoved, this, [this](QScreen*) {
            if (!m_waveWindows.isEmpty())
                destroyWaveWindowsNow();
        });
    }
}

OverlayController::~OverlayController() {
    m_queuedSpec.valid = false;
    destroyAllWindowsNow();
}

void OverlayController::attachQmlEngine(QQmlEngine* engine) {
    if (!engine || m_engine == engine)
        return;
    m_engine = engine;
    m_snapshotProvider = new ScreenSnapshotProvider();
    m_engine->addImageProvider(QStringLiteral("zendrop-backdrop"), m_snapshotProvider);
}

bool OverlayController::checkGateAllowsOverlay(bool isIncomingRequest, QString* reasonOut) {
    const AppSettings cfg = m_config->settings();

    if (!cfg.zendropEnabled) {
        if (reasonOut) *reasonOut = QStringLiteral("ZenDrop disabled");
        return false;
    }
    if (!cfg.animationsEnabled) {
        if (reasonOut) *reasonOut = QStringLiteral("Animations disabled in settings");
        return false;
    }
    if (EnvironmentDetector::isSessionLocked()) {
        if (reasonOut) *reasonOut = QStringLiteral("Session locked — overlay suppressed for privacy");
        return false;
    }
    if (cfg.respectDnd && EnvironmentDetector::isDoNotDisturbActive(m_env.desktopEnvironment, m_env.caelestiaDetected)) {
        if (reasonOut) *reasonOut = QStringLiteral("Do Not Disturb active");
        return false;
    }
    if (cfg.respectFullscreen && EnvironmentDetector::isFullscreenActive(m_env.displayServer, m_env.desktopEnvironment)) {
        if (reasonOut) *reasonOut = QStringLiteral("Fullscreen application active");
        return false;
    }
    if (isIncomingRequest && m_hasShownOnce && m_rateClock.elapsed() < 2500) {
        if (reasonOut) *reasonOut = QStringLiteral("Incoming overlay rate-limited");
        return false;
    }
    return true;
}

QList<QScreen*> OverlayController::targetScreens() const {
    QList<QScreen*> all = QGuiApplication::screens();
    if (all.isEmpty()) return {};
    if (m_config->settings().multiMonitorAnimation)
        return all;
    QScreen* active = QGuiApplication::screenAt(QCursor::pos());
    if (!active) active = QGuiApplication::primaryScreen();
    return {active};
}

void OverlayController::startWindowChangeSafetyWatch() {
    stopWindowChangeSafetyWatch();
    const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (sig.isEmpty())
        return;
    QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (xdg.isEmpty())
        xdg = QStringLiteral("/run/user/%1").arg(::getuid());
    const QString sockPath = QStringLiteral("%1/hypr/%2/.socket2.sock").arg(xdg, sig);

    m_hyprEventBuf.clear();
    m_hyprEventSocket = new QLocalSocket(this);
    connect(m_hyprEventSocket, &QLocalSocket::readyRead, this, [this]() {
        if (!m_hyprEventSocket || m_waveWindows.isEmpty())
            return;
        m_hyprEventBuf.append(m_hyprEventSocket->readAll());
        while (true) {
            const int nl = m_hyprEventBuf.indexOf('\n');
            if (nl < 0)
                break;
            const QByteArray line = m_hyprEventBuf.left(nl).trimmed();
            m_hyprEventBuf.remove(0, nl + 1);
            if (line.startsWith("workspace>>") ||
                line.startsWith("openwindow>>") ||
                line.startsWith("closewindow>>") ||
                line.startsWith("movewindow>>") ||
                line.startsWith("fullscreen>>") ||
                line.startsWith("monitoradded>>") ||
                line.startsWith("monitorremoved>>")) {
                // Underlying desktop layout changed during frozen snapshot -> immediately dismiss frozen wave!
                destroyWaveWindowsNow();
                return;
            }
        }
    });
    m_hyprEventSocket->connectToServer(sockPath, QIODevice::ReadOnly);
}

void OverlayController::stopWindowChangeSafetyWatch() {
    if (m_hyprEventSocket) {
        m_hyprEventSocket->disconnect(this);
        m_hyprEventSocket->abort();
        m_hyprEventSocket->deleteLater();
        m_hyprEventSocket = nullptr;
    }
    m_hyprEventBuf.clear();
}

bool OverlayController::showIncomingRequest(const QString& sessionId,
                                            const QString& senderName,
                                            const QString& shortFingerprint,
                                            const QString& authStatusText,
                                            const QString& sasCode,
                                            bool verified,
                                            int fileCount,
                                            const QString& totalSizeText,
                                            const QStringList& filePreviewNames,
                                            const QString& description,
                                            bool allowTrustPin) {
    QString suppress;
    if (!checkGateAllowsOverlay(true, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        emit fallbackNoticeNeeded(QStringLiteral("ZenDrop request from ") + senderName, description);
        return false;
    }
    m_rateClock.start();
    m_hasShownOnce = true;

    QueuedWaveSpec spec;
    spec.valid = true;
    spec.mode = 0;
    spec.sessionId = sessionId;
    spec.title = senderName;
    spec.subtitle = description;
    spec.shortFingerprint = shortFingerprint;
    spec.authStatusText = authStatusText;
    spec.sasCode = sasCode;
    spec.verified = verified;
    spec.fileCount = fileCount;
    spec.totalSizeText = totalSizeText;
    spec.filePreviewNames = filePreviewNames;
    spec.interactive = true;
    spec.senderPending = false;
    spec.allowTrustPin = allowTrustPin;
    return enqueueOrLaunchWave(spec);
}

bool OverlayController::showSenderPendingApproval(const QString& sessionId,
                                                  const QString& peerName,
                                                  const QString& authStatusText,
                                                  const QString& verifierCode,
                                                  int fileCount,
                                                  const QString& totalSizeText,
                                                  const QStringList& filePreviewNames,
                                                  const QString& description) {
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        return false;
    }
    QueuedWaveSpec spec;
    spec.valid = true;
    spec.mode = 3;
    spec.sessionId = sessionId;
    spec.title = peerName.isEmpty() ? QStringLiteral("Remote Peer") : peerName;
    spec.subtitle = description;
    spec.authStatusText = authStatusText.isEmpty() ? QStringLiteral("Awaiting Approval") : authStatusText;
    spec.sasCode = verifierCode;
    spec.verified = true;
    spec.fileCount = fileCount;
    spec.totalSizeText = totalSizeText;
    spec.filePreviewNames = filePreviewNames;
    spec.interactive = true;
    spec.senderPending = true;
    spec.allowTrustPin = false;
    return enqueueOrLaunchWave(spec);
}

bool OverlayController::showConnectionConfirmed(const QString& peerName, const QString& channelSubtitle) {
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        return false;
    }
    QueuedWaveSpec spec;
    spec.valid = true;
    spec.mode = 1;
    spec.title = QStringLiteral("Connected to ") + peerName;
    spec.subtitle = channelSubtitle.isEmpty()
        ? QStringLiteral("Mutually authenticated TLS 1.3 session established")
        : channelSubtitle;
    spec.authStatusText = QStringLiteral("Confirmed");
    spec.verified = true;
    spec.interactive = false;
    spec.senderPending = false;
    return enqueueOrLaunchWave(spec);
}

bool OverlayController::showTransferComplete(const QString& summary) {
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        return false;
    }
    QueuedWaveSpec spec;
    spec.valid = true;
    spec.mode = 2;
    spec.title = QStringLiteral("Transfer Verified");
    spec.subtitle = summary;
    spec.authStatusText = QStringLiteral("SHA-256");
    spec.verified = true;
    spec.interactive = false;
    return enqueueOrLaunchWave(spec);
}

bool OverlayController::showPreviewWave(int mode, int freezeAtMs) {
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        emit overlayFinished(m_lastMetrics);
        return false;
    }
    QueuedWaveSpec spec;
    spec.valid = true;
    spec.mode = qBound(0, mode, 3);
    spec.freezeAtMs = freezeAtMs;
    if (spec.mode == 0) {
        spec.sessionId = QStringLiteral("preview");
        spec.title = QStringLiteral("Studio-Workstation");
        spec.subtitle = QStringLiteral("Incoming encrypted transfer");
        spec.shortFingerprint = QStringLiteral("A84F-9C21-7E03-D51B");
        spec.authStatusText = QStringLiteral("Authenticated");
        spec.sasCode = QStringLiteral("482 915");
        spec.verified = true;
        spec.fileCount = 3;
        spec.totalSizeText = QStringLiteral("18.4 MiB");
        spec.filePreviewNames = QStringList{
            QStringLiteral("architecture-diagram.svg"),
            QStringLiteral("telemetry-benchmark.csv"),
            QStringLiteral("release-notes-v1.1.md")
        };
        spec.interactive = true;
        spec.allowTrustPin = true;
    } else if (spec.mode == 1) {
        spec.title = QStringLiteral("Connected to Studio-Workstation");
        spec.subtitle = QStringLiteral("Authenticated encrypted transfer channel established");
        spec.authStatusText = QStringLiteral("Confirmed");
        spec.verified = true;
        spec.interactive = false;
    } else if (spec.mode == 3) {
        spec.sessionId = QStringLiteral("preview-pending");
        spec.title = QStringLiteral("Studio-Workstation");
        spec.subtitle = QStringLiteral("Waiting for recipient approval");
        spec.authStatusText = QStringLiteral("Pending Approval");
        spec.sasCode = QStringLiteral("482 915");
        spec.verified = true;
        spec.fileCount = 2;
        spec.totalSizeText = QStringLiteral("6.2 MiB");
        spec.filePreviewNames = QStringList{
            QStringLiteral("design-spec.pdf"),
            QStringLiteral("vector-icons.zip")
        };
        spec.interactive = true;
        spec.senderPending = true;
        spec.allowTrustPin = false;
    } else {
        spec.title = QStringLiteral("Transfer Verified");
        spec.subtitle = QStringLiteral("3 files (18.4 MiB) — SHA-256 integrity confirmed");
        spec.authStatusText = QStringLiteral("SHA-256");
        spec.verified = true;
        spec.interactive = false;
    }
    return launchWaveOverlayNow(spec);
}

bool OverlayController::enqueueOrLaunchWave(const QueuedWaveSpec& spec) {
    if (!isActive())
        return launchWaveOverlayNow(spec);

    if (m_activeMode == spec.mode || (m_queuedSpec.valid && m_queuedSpec.mode == spec.mode)) {
        ++m_coalescedCount;
        return true;
    }
    if (m_activeMode == 0 && spec.mode == 2) {
        ++m_coalescedCount;
        return false;
    }

    m_queuedSpec = spec;
    for (QQuickWindow* w : std::as_const(m_waveWindows)) {
        if (w) QMetaObject::invokeMethod(w, "dismiss");
    }
    if (m_cardWindow)
        QMetaObject::invokeMethod(m_cardWindow, "dismiss");
    return true;
}

bool OverlayController::launchWaveOverlayNow(const QueuedWaveSpec& spec) {
    destroyAllWindowsNow();
    if (!m_engine) {
        emit fallbackNoticeNeeded(spec.title, spec.subtitle);
        return false;
    }

    const AppSettings cfg = m_config->settings();
    const bool useCaelestia = m_caelestia && m_caelestia->available() &&
                              (cfg.themeMode == QLatin1String("caelestia") || cfg.themeMode == QLatin1String("system"));
    const bool sysDark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    const bool isDark = useCaelestia ? m_caelestia->isDark()
                                     : (cfg.themeMode == QLatin1String("light") ? false
                                        : (cfg.themeMode == QLatin1String("dark") ? true : sysDark));

    const QColor primaryCol = useCaelestia ? m_caelestia->primary() : QColor(cfg.accentColor);
    const QColor secondaryCol = useCaelestia ? m_caelestia->tertiary()
                                             : (isDark ? primaryCol.lighter(132) : primaryCol.darker(118));
    const QColor cardBg = useCaelestia ? m_caelestia->surfaceContainer()
                                       : (isDark ? QColor(QStringLiteral("#101923")) : QColor(QStringLiteral("#ffffff")));
    const QColor cardText = useCaelestia ? m_caelestia->onSurface()
                                         : (isDark ? QColor(QStringLiteral("#eef5fa")) : QColor(QStringLiteral("#0d1824")));

    QQmlComponent waveComp(m_engine, QUrl(QStringLiteral("qrc:/qml/FluidOverlay.qml")));
    QQmlComponent cardComp(m_engine, QUrl(QStringLiteral("qrc:/qml/OverlayCard.qml")));
    if (waveComp.status() != QQmlComponent::Ready || cardComp.status() != QQmlComponent::Ready) {
        emit fallbackNoticeNeeded(spec.title, spec.subtitle);
        return false;
    }

    const QList<QScreen*> screens = targetScreens();
    if (screens.isEmpty()) return false;

    const QString preset = cfg.animationPreset.trimmed().toLower();
    double basePresetMs = 2050.0; // User-approved Signature default (2.05s)
    QString presetName = QStringLiteral("signature");
    if (preset == QLatin1String("elegant")) {
        basePresetMs = 1600.0;
        presetName = QStringLiteral("elegant");
    } else if (preset == QLatin1String("cinematic")) {
        basePresetMs = 2400.0;
        presetName = QStringLiteral("cinematic");
    }

    const double totalWaveMs = (spec.mode == 2) ? std::round(basePresetMs * 0.78) : basePresetMs;
    const double totalWaveSec = totalWaveMs / 1000.0;
    const double cardRevealDelayMs = cfg.reducedMotion ? 0.0 : (totalWaveMs * 0.80);

    QString adapterName = QStringLiteral("fallback");
    QString blurMode = QStringLiteral("meniscus-fallback");
    m_activeMode = spec.mode;
    m_activePresetName = presetName;
    m_activeCaptureMs = 0.0;
    m_activeFirstFrameMs = 0.0;
    m_firstFrameRecorded = false;
    m_activeRefreshHz = screens.first()->refreshRate() > 10.0 ? screens.first()->refreshRate() : 60.0;
    m_wavePhaseActive = !cfg.reducedMotion && (spec.freezeAtMs < 0);
    m_recordedWaveMs = 0.0;
    m_frameTimes.clear();
    m_cpuSyncTimes.clear();
    m_gpuRenderTimes.clear();
    m_frameClock.invalidate();
    m_cpuSyncClock.invalidate();
    m_gpuRenderClock.invalidate();
    m_totalClock.start();
    const bool profileRhi = qEnvironmentVariableIntValue("ZENDROP_PROFILE_RHI") == 1;

    const bool spawnWave = !cfg.reducedMotion && (spec.freezeAtMs < 0 || spec.freezeAtMs < static_cast<int>(totalWaveMs));
    if (spawnWave)
        ++m_snapshotEpoch;

    const QList<QScreen*> allScreens = QGuiApplication::screens();
    bool anyFrozenSnapshot = false;

    for (int i = 0; i < screens.size(); ++i) {
        QScreen* scr = screens[i];
        const bool isPrimary = (i == 0);

        if (spawnWave) {
            // Event-scoped single-frame desktop snapshot BEFORE mapping the overlay surface!
            // Hardware cursor is excluded (overlay_cursor = 0), zero subprocesses, zero disk writes.
            const int outputIdx = qMax(0, allScreens.indexOf(scr));
            ScreenSnapshotResult snap;
            if (m_snapshotProvider) {
                snap = ScreenSnapshotProvider::captureOnce(m_env.displayServer, scr, outputIdx);
                if (snap.ok) {
                    m_snapshotProvider->storeForScreen(i, snap.image);
                    snap.image = QImage();
                    anyFrozenSnapshot = true;
                }
                if (isPrimary)
                    m_activeCaptureMs = snap.captureMs;
            }

            auto* waveWin = qobject_cast<QQuickWindow*>(waveComp.create());
            if (!waveWin) continue;

            const bool interceptForSafety = snap.ok && (spec.freezeAtMs < 0);

            bool configured = false;
            if (m_env.displayServer == QLatin1String("wayland") && WaylandOverlayAdapter::isAvailable()) {
                configured = WaylandOverlayAdapter::configureFullDisplayWaveSurface(waveWin, scr, interceptForSafety);
                if (configured) {
                    adapterName = QStringLiteral("wayland-layer-shell");
                    blurMode = snap.ok
                        ? QStringLiteral("wayland-zwlr-screencopy-v1-refraction")
                        : QStringLiteral("meniscus-fallback");
                }
            } else if (m_env.displayServer == QLatin1String("x11") && X11OverlayAdapter::isComposited()) {
                configured = X11OverlayAdapter::configureFullDisplayWaveWindow(waveWin, scr, interceptForSafety);
                if (configured) {
                    adapterName = QStringLiteral("x11-composited");
                    blurMode = snap.ok
                        ? QStringLiteral("x11-root-grab-refraction")
                        : QStringLiteral("meniscus-fallback");
                }
            }

            if (!configured) {
                waveWin->deleteLater();
                if (m_snapshotProvider) m_snapshotProvider->clearAndWipeAll();
                emit fallbackNoticeNeeded(spec.title, spec.subtitle);
                m_lastMetrics = OverlayMetrics{};
                m_lastMetrics.adapterUsed = QStringLiteral("notification-fallback");
                m_lastMetrics.blurMode = QStringLiteral("none");
                emit overlayFinished(m_lastMetrics);
                return false;
            }

            connect(scr, &QScreen::geometryChanged, waveWin, [this](const QRect&) {
                if (!m_waveWindows.isEmpty())
                    destroyWaveWindowsNow();
            });

            waveWin->setProperty("waveMode", spec.mode);
            waveWin->setProperty("screenIndex", i);
            waveWin->setProperty("hasSnapshot", snap.ok);
            waveWin->setProperty("snapshotEpoch", m_snapshotEpoch);
            waveWin->setProperty("reducedMotion", cfg.reducedMotion);
            waveWin->setProperty("intensity", cfg.animationIntensity);
            waveWin->setProperty("totalDurationSec", totalWaveSec);
            waveWin->setProperty("freezeAtSec", spec.freezeAtMs >= 0 ? (static_cast<double>(spec.freezeAtMs) / 1000.0) : -1.0);
            waveWin->setProperty("glassAccent", primaryCol);

            if (isPrimary) {
                if (profileRhi) {
                    connect(waveWin, &QQuickWindow::beforeSynchronizing, this, [this]() {
                        if (m_wavePhaseActive) m_cpuSyncClock.start();
                    }, Qt::DirectConnection);
                    connect(waveWin, &QQuickWindow::beforeRendering, this, [this]() {
                        if (!m_wavePhaseActive) return;
                        if (m_cpuSyncClock.isValid())
                            m_cpuSyncTimes.append(static_cast<double>(m_cpuSyncClock.nsecsElapsed()) / 1e6);
                        m_gpuRenderClock.start();
                    }, Qt::DirectConnection);
                    connect(waveWin, &QQuickWindow::afterRendering, this, [this]() {
                        if (m_wavePhaseActive && m_gpuRenderClock.isValid())
                            m_gpuRenderTimes.append(static_cast<double>(m_gpuRenderClock.nsecsElapsed()) / 1e6);
                    }, Qt::DirectConnection);
                }
                connect(waveWin, &QQuickWindow::frameSwapped, this, [this]() {
                    if (!m_firstFrameRecorded) {
                        m_firstFrameRecorded = true;
                        m_activeFirstFrameMs = static_cast<double>(m_totalClock.nsecsElapsed()) / 1e6;
                    }
                    if (!m_wavePhaseActive) return;
                    if (m_frameClock.isValid())
                        m_frameTimes.append(static_cast<double>(m_frameClock.nsecsElapsed()) / 1e6);
                    m_frameClock.start();
                });
                connect(waveWin, SIGNAL(waveCompleted()), this, SLOT(onOverlayWaveCompleted()));
            }

            m_waveWindows.append(waveWin);
            waveWin->show();

            if (adapterName == QLatin1String("x11-composited") && !interceptForSafety) {
                X11OverlayAdapter::makeFullClickThrough(waveWin);
            }
        }
    }

    if (anyFrozenSnapshot && spec.freezeAtMs < 0)
        startWindowChangeSafetyWatch();

    // 2. Spawn compact top-right undistorted arrival card window on primary target screen
    QScreen* primaryScr = screens.first();
    m_cardWindow = qobject_cast<QQuickWindow*>(cardComp.create());
    if (m_cardWindow) {
        m_cardWindow->setProperty("waveMode", spec.mode);
        m_cardWindow->setProperty("sessionId", spec.sessionId);
        m_cardWindow->setProperty("headline", spec.title);
        m_cardWindow->setProperty("detailText", spec.subtitle);
        m_cardWindow->setProperty("shortFingerprint", spec.shortFingerprint);
        m_cardWindow->setProperty("authStatusText", spec.authStatusText);
        m_cardWindow->setProperty("sasCode", spec.sasCode);
        m_cardWindow->setProperty("peerVerified", spec.verified);
        m_cardWindow->setProperty("fileCount", spec.fileCount);
        m_cardWindow->setProperty("totalSizeText", spec.totalSizeText);
        m_cardWindow->setProperty("filePreviewNames", spec.filePreviewNames);
        m_cardWindow->setProperty("interactiveCard", spec.interactive);
        m_cardWindow->setProperty("senderPendingCard", spec.senderPending);
        m_cardWindow->setProperty("allowTrustPin", spec.allowTrustPin);
        m_cardWindow->setProperty("reducedMotion", cfg.reducedMotion);
        m_cardWindow->setProperty("totalDurationSec", totalWaveSec);
        m_cardWindow->setProperty("revealDelayMs", cardRevealDelayMs);
        m_cardWindow->setProperty("freezeAtSec", spec.freezeAtMs >= 0 ? (static_cast<double>(spec.freezeAtMs) / 1000.0) : -1.0);
        m_cardWindow->setProperty("accentPrimary", primaryCol);
        m_cardWindow->setProperty("accentSecondary", secondaryCol);
        m_cardWindow->setProperty("cardSurface", cardBg);
        m_cardWindow->setProperty("cardText", cardText);

        bool cardOk = false;
        if (m_env.displayServer == QLatin1String("wayland") && WaylandOverlayAdapter::isAvailable()) {
            cardOk = WaylandOverlayAdapter::configureArrivalCardSurface(m_cardWindow, primaryScr, spec.interactive);
            if (cardOk && adapterName == QLatin1String("fallback")) {
                adapterName = QStringLiteral("wayland-layer-shell");
                blurMode = QStringLiteral("reduced-motion");
            }
        } else if (m_env.displayServer == QLatin1String("x11") && X11OverlayAdapter::isComposited()) {
            cardOk = X11OverlayAdapter::configureArrivalCardWindow(m_cardWindow, primaryScr, spec.interactive);
            if (cardOk && adapterName == QLatin1String("fallback")) {
                adapterName = QStringLiteral("x11-composited");
                blurMode = QStringLiteral("reduced-motion");
            }
        }

        if (!cardOk) {
            m_cardWindow->deleteLater();
            m_cardWindow = nullptr;
            destroyWaveWindowsNow();
            emit fallbackNoticeNeeded(spec.title, spec.subtitle);
            m_lastMetrics = OverlayMetrics{};
            m_lastMetrics.adapterUsed = QStringLiteral("notification-fallback");
            m_lastMetrics.blurMode = QStringLiteral("none");
            emit overlayFinished(m_lastMetrics);
            return false;
        }

        connect(m_cardWindow, SIGNAL(accepted(QString,bool)), this, SIGNAL(requestAccepted(QString,bool)));
        connect(m_cardWindow, SIGNAL(declined(QString)), this, SIGNAL(requestDeclined(QString)));
        connect(m_cardWindow, SIGNAL(cancelled(QString)), this, SIGNAL(pendingRequestCancelled(QString)));
        connect(m_cardWindow, SIGNAL(finished()), this, SLOT(onCardFinished()));
        m_cardWindow->show();
        if (adapterName == QLatin1String("x11-composited") && !spec.interactive)
            X11OverlayAdapter::makeFullClickThrough(m_cardWindow);
    }

    m_activeAdapterName = adapterName;
    m_activeBlurMode = blurMode;
    return isActive();
}

void OverlayController::onOverlayWaveCompleted() {
    m_wavePhaseActive = false;
    m_recordedWaveMs = static_cast<double>(m_totalClock.elapsed());
    // Snapshot wave frame-pacing metrics immediately so IPC status reflects the completed wave while card awaits decision
    OverlayMetrics snap;
    snap.presetUsed = m_activePresetName;
    snap.displayRefreshHz = m_activeRefreshHz;
    snap.captureMs = m_activeCaptureMs;
    snap.firstFrameLatencyMs = m_activeFirstFrameMs;
    snap.adapterUsed = m_activeAdapterName;
    snap.blurMode = m_activeBlurMode;
    snap.durationMs = m_recordedWaveMs;
    snap.waveDurationMs = m_recordedWaveMs;
    snap.frameCount = m_frameTimes.size();
    if (!m_frameTimes.isEmpty()) {
        double sum = 0.0;
        for (double d : m_frameTimes) sum += d;
        const double avgMs = sum / m_frameTimes.size();
        snap.avgFps = (avgMs > 0.1) ? (1000.0 / avgMs) : 0.0;
        QList<double> sorted = m_frameTimes;
        std::sort(sorted.begin(), sorted.end());
        snap.medianFrameMs = sorted[sorted.size() / 2];
        const double budgetMs = (m_activeRefreshHz > 10.0) ? (1000.0 / m_activeRefreshHz) : 16.67;
        const double dropThresh = qMax(14.5, qMax(budgetMs * 1.85, snap.medianFrameMs * 1.85));
        int drops = 0;
        for (double d : m_frameTimes) if (d > dropThresh) ++drops;
        snap.droppedFrames = drops;
    }
    m_lastMetrics = snap;
    // Immediately wipe temporary snapshot RAM & release full-screen GPU textures!
    destroyWaveWindowsNow();
    // If card reveal had not started yet (e.g. user clicked early to dismiss frozen snapshot), reveal card now!
    if (m_cardWindow && m_cardWindow->property("revealProgress").toDouble() < 0.05) {
        QMetaObject::invokeMethod(m_cardWindow, "revealNow");
    }
}

void OverlayController::onCardFinished() {
    OverlayMetrics m;
    m.presetUsed = m_activePresetName;
    m.displayRefreshHz = m_activeRefreshHz;
    m.captureMs = m_activeCaptureMs;
    m.firstFrameLatencyMs = m_activeFirstFrameMs;
    m.adapterUsed = m_activeAdapterName;
    m.blurMode = m_activeBlurMode;
    m.durationMs = static_cast<double>(m_totalClock.elapsed());
    m.waveDurationMs = m_recordedWaveMs > 0.0 ? m_recordedWaveMs : m.durationMs;
    m.frameCount = m_frameTimes.size();
    m.coalescedEvents = m_coalescedCount;
    if (!m_frameTimes.isEmpty()) {
        double sum = 0.0;
        double maxDt = 0.0;
        for (double d : m_frameTimes) {
            sum += d;
            if (d > maxDt) maxDt = d;
        }
        const double avgMs = sum / m_frameTimes.size();
        m.avgFps = (avgMs > 0.1) ? (1000.0 / avgMs) : 0.0;
        m.maxFrameMs = maxDt;
        QList<double> sorted = m_frameTimes;
        std::sort(sorted.begin(), sorted.end());
        const double medianMs = sorted[sorted.size() / 2];
        m.medianFrameMs = medianMs;
        const double budgetMs = (m_activeRefreshHz > 10.0) ? (1000.0 / m_activeRefreshHz) : 16.67;
        const double dropThresh = qMax(14.5, qMax(budgetMs * 1.85, medianMs * 1.85));
        int drops = 0;
        for (double d : m_frameTimes) {
            if (d > dropThresh) ++drops;
        }
        m.droppedFrames = drops;
        m.droppedFramePct = (100.0 * static_cast<double>(drops)) / static_cast<double>(m_frameTimes.size());
        m.p95FrameMs = sorted[qMin(sorted.size() - 1, static_cast<int>(sorted.size() * 0.95))];
        m.p99FrameMs = sorted[qMin(sorted.size() - 1, static_cast<int>(sorted.size() * 0.99))];
    }
    if (!m_cpuSyncTimes.isEmpty()) {
        QList<double> s = m_cpuSyncTimes;
        std::sort(s.begin(), s.end());
        m.cpuSyncMedianMs = s[s.size() / 2];
    }
    if (!m_gpuRenderTimes.isEmpty()) {
        QList<double> s = m_gpuRenderTimes;
        std::sort(s.begin(), s.end());
        m.gpuRenderMedianMs = s[s.size() / 2];
    }
    m_lastMetrics = m;
    destroyAllWindowsNow();
    emit overlayFinished(m);

    if (m_queuedSpec.valid) {
        const QueuedWaveSpec next = m_queuedSpec;
        m_queuedSpec = QueuedWaveSpec{};
        QTimer::singleShot(40, this, [this, next]() {
            launchWaveOverlayNow(next);
        });
    }
}

void OverlayController::dismissActive(bool gracefulFade) {
    m_queuedSpec.valid = false;
    if (!isActive()) return;
    if (gracefulFade) {
        for (QQuickWindow* w : std::as_const(m_waveWindows)) {
            if (w) QMetaObject::invokeMethod(w, "dismiss");
        }
        if (m_cardWindow)
            QMetaObject::invokeMethod(m_cardWindow, "dismiss");
        QTimer::singleShot(420, this, [this]() {
            if (isActive())
                onCardFinished();
        });
    } else {
        onCardFinished();
    }
}

void OverlayController::destroyWaveWindowsNow() {
    m_wavePhaseActive = false;
    stopWindowChangeSafetyWatch();
    if (m_snapshotProvider)
        m_snapshotProvider->clearAndWipeAll();
    for (QQuickWindow* w : std::as_const(m_waveWindows)) {
        if (w) {
            w->hide();
            w->releaseResources();
            w->deleteLater();
        }
    }
    m_waveWindows.clear();
}

void OverlayController::destroyAllWindowsNow() {
    destroyWaveWindowsNow();
    m_activeMode = -1;
    if (m_cardWindow) {
        m_cardWindow->hide();
        m_cardWindow->releaseResources();
        m_cardWindow->deleteLater();
        m_cardWindow = nullptr;
    }
}

} // namespace zendrop
