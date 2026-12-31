#include "AppController.h"
#include "../core/SoundEngine.h"
#include "QrSvg.h"
#include "SniTrayIcon.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QStyleHints>
#include <QUrl>

namespace zendrop {

namespace {
bool isSafePassivePreviewFile(const QFileInfo& fi) {
    if (!fi.exists() || fi.isDir() || fi.isSymLink() || fi.isExecutable())
        return false;
    // Strict passive-viewer allowlist (CWE-78 / CWE-184): never pass active/archive/installer/script formats to xdg-open!
    static const QStringList safePassiveExts{
        QStringLiteral("txt"), QStringLiteral("md"), QStringLiteral("log"),
        QStringLiteral("json"), QStringLiteral("csv"), QStringLiteral("pdf"),
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("webp"), QStringLiteral("gif"), QStringLiteral("bmp"),
        QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"),
        QStringLiteral("ogg"), QStringLiteral("mp4"), QStringLiteral("mkv"),
        QStringLiteral("webm")
    };
    return safePassiveExts.contains(fi.suffix().toLower());
}
} // namespace

AppController::AppController(Identity* identity,
                             ConfigStore* config,
                             DiscoveryService* discovery,
                             TransferEngine* engine,
                             CaelestiaThemeAdapter* caelestia,
                             IOverlayHost* overlay,
                             const RuntimeEnvironment& env,
                             QObject* parent)
    : QObject(parent),
      m_identity(identity),
      m_config(config),
      m_discovery(discovery),
      m_engine(engine),
      m_caelestia(caelestia),
      m_overlay(overlay),
      m_env(env) {
    connect(m_discovery, &DiscoveryService::peersChanged, this, [this]() {
        // Prune any deselected/expired recipients cleanly
        if (!m_selectedRecipientIds.isEmpty()) {
            QStringList kept;
            for (const QString& rid : std::as_const(m_selectedRecipientIds)) {
                if (m_discovery->findPeer(rid, nullptr))
                    kept.append(rid);
            }
            if (kept.size() != m_selectedRecipientIds.size()) {
                m_selectedRecipientIds = kept;
                emit recipientsChanged();
            }
        }
        emit peersChanged();
    });
    connect(m_discovery, &DiscoveryService::networkInterfaceChanged, this, [this]() {
        const AppSettings cur = m_config->settings();
        if (cur.zendropEnabled && (cur.onboardingCompleted || cur.backgroundReceiving) && !m_engine->isListening()) {
            QString err;
            m_engine->startListening(cur.listenPort, &err);
        }
        syncTrayState();
        emit networkChanged();
        emit peersChanged();
    });

    // Event-driven system suspend/resume handler (zero polling; pauses sockets cleanly on sleep & restores LAN on wake)
    QDBusConnection::systemBus().connect(
        QStringLiteral("org.freedesktop.login1"),
        QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"),
        QStringLiteral("PrepareForSleep"),
        this,
        SLOT(onPrepareForSleep(bool)));

    // Subscribe to interactive freedesktop notification action buttons (Tier C Accept / Decline)
    QDBusConnection::sessionBus().connect(
        QStringLiteral("org.freedesktop.Notifications"),
        QStringLiteral("/org/freedesktop/Notifications"),
        QStringLiteral("org.freedesktop.Notifications"),
        QStringLiteral("ActionInvoked"),
        this,
        SLOT(onNotificationActionInvoked(uint,QString)));

    connect(m_engine, &TransferEngine::incomingConnectionRequest, this, [this](const PeerSessionInfo& s) {
        TrustedPeer pinnedPeer;
        if (s.trusted && !m_config->settings().requireRequestConfirm &&
            m_config->findTrustedById(s.peerDeviceId, &pinnedPeer) && pinnedPeer.autoAcceptTransfers) {
            m_engine->acceptConnection(s.sessionId, true, true);
            return;
        }

        m_pendingRequest = s;
        m_hasPendingRequest = true;
        m_pendingRequestIsRemote = false;
        m_pendingRequestOverlayShown = false;

        // Only load in-process QML overlay engine automatically if external overlays are actually supported & allowed
        const bool canUseExternalOverlay = (m_env.visualTier == QLatin1String("TIER_A") || m_env.visualTier == QLatin1String("TIER_B")) &&
                                           m_config->settings().animationsEnabled;
        if (canUseExternalOverlay && m_overlay && !m_overlay->hasQmlEngine() && m_uiLoader) {
            m_uiLoader();
        }

        const QString authLabel = s.trusted
            ? QStringLiteral("Trusted")
            : (s.qrVerified ? QStringLiteral("QR Verified") : QStringLiteral("Unverified"));

        const QString totalSz = s.previewFileCount > 0 ? formatBytes(s.previewTotalBytes) : QString();
        const QString desc = s.previewFileCount > 0
            ? QStringLiteral("Incoming nearby transfer")
            : (s.trusted
               ? QStringLiteral("Trusted device wants to start an encrypted session")
               : QStringLiteral("Incoming nearby connection request"));

        bool shown = false;
        if (m_overlay) {
            shown = m_overlay->showIncomingRequest(
                s.sessionId,
                s.peerDisplayName,
                s.peerShortFingerprint,
                authLabel,
                s.sasCode,
                s.trusted || s.qrVerified,
                s.previewFileCount,
                totalSz,
                s.previewFileNames,
                desc,
                true,
                false);
        }
        m_pendingRequestOverlayShown = shown;
        emit pendingRequestChanged();
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::ConnectionRequest));
            const QString notifBody = s.previewFileCount > 0
                ? QStringLiteral("%1 (%2 item(s), %3) · SAS %4").arg(desc).arg(s.previewFileCount).arg(totalSz, s.sasCode)
                : QStringLiteral("%1 · SAS %2").arg(desc, s.sasCode);
            sendInteractiveRequestNotification(s.sessionId, QStringLiteral("ZenDrop request from ") + s.peerDisplayName, notifBody);
            if (!EnvironmentDetector::isSessionLocked())
                showMainWindow();
        }
    });

    connect(m_engine, &TransferEngine::connectionConfirmed, this, [this](const PeerSessionInfo& s) {
        m_hasPendingRequest = false;
        emit pendingRequestChanged();
        m_activeSessionId = s.sessionId;
        m_activeSession = s;
        m_hasActiveSession = true;
        emit sessionChanged();
        syncTrustToDiscovery();
        emit trustedChanged();
        setBanner(QStringLiteral("Connected to %1 (TLS 1.3 · %2)").arg(s.peerDisplayName, s.sasCode), false);
        const bool canUseExternalOverlay = (m_env.visualTier == QLatin1String("TIER_A") || m_env.visualTier == QLatin1String("TIER_B")) &&
                                           m_config->settings().animationsEnabled;
        if (canUseExternalOverlay && m_overlay && !m_overlay->hasQmlEngine() && m_uiLoader)
            m_uiLoader();
        bool shown = false;
        if (m_overlay && m_overlay->hasQmlEngine())
            shown = m_overlay->showConnectionConfirmed(s.peerDisplayName, QStringLiteral("Encrypted nearby connection established"));
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::ConnectionAccepted));
            sendDesktopNotification(QStringLiteral("Connected to ") + s.peerDisplayName, QStringLiteral("Encrypted nearby TLS 1.3 connection established"));
        }
        emit navigateToTab(1);

        if (m_multiSendSessionPaths.contains(s.sessionId)) {
            const QStringList batchPaths = m_multiSendSessionPaths.take(s.sessionId);
            const bool batchIsText = m_multiSendSessionIsText.take(s.sessionId);
            QString err;
            m_engine->sendFiles(s.sessionId, batchPaths, &err, batchIsText);
            emit navigateToTab(2);
        } else if (m_autoSendStagedOnConfirm && s.initiator && !m_selectedPaths.isEmpty()) {
            m_autoSendStagedOnConfirm = false;
            sendSelectedFiles();
        } else {
            m_autoSendStagedOnConfirm = false;
        }
    });

    connect(m_engine, &TransferEngine::connectionRejected, this, [this](const QString& sid, const QString& peerName, const QString& reason) {
        m_autoSendStagedOnConfirm = false;
        m_multiSendSessionPaths.remove(sid);
        m_multiSendSessionIsText.remove(sid);
        if (m_hasPendingRequest && m_pendingRequest.sessionId == sid) {
            m_hasPendingRequest = false;
            emit pendingRequestChanged();
        }
        if (m_hasActiveSession && m_activeSessionId == sid) {
            m_hasActiveSession = false;
            m_activeSessionId.clear();
            emit sessionChanged();
        }
        const QString who = peerName.isEmpty() ? QStringLiteral("Recipient") : peerName;
        const bool isCancel = reason.contains(QLatin1String("cancel"), Qt::CaseInsensitive);
        const QString tTitle = isCancel ? QStringLiteral("Transfer cancelled") : QStringLiteral("Transfer declined");
        const QString tSub = isCancel
            ? QStringLiteral("Connection request cancelled")
            : QStringLiteral("%1 declined the transfer request").arg(who);
        bool shown = false;
        if (m_overlay && m_overlay->hasQmlEngine()) {
            shown = m_overlay->showStatusToast(isCancel ? QStringLiteral("cancelled") : QStringLiteral("declined"), tTitle, tSub);
        } else if (m_overlay) {
            m_overlay->dismissActive(true);
        }
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::TransferFailed));
            sendDesktopNotification(tTitle, tSub);
        }
        setBanner(QStringLiteral("Connection with %1 %2").arg(peerName.isEmpty() ? QStringLiteral("peer") : peerName, reason.toLower()), false);
    });

    connect(m_engine, &TransferEngine::connectionFailed, this, [this](const QString& sid, const QString& reason) {
        m_autoSendStagedOnConfirm = false;
        m_multiSendSessionPaths.remove(sid);
        m_multiSendSessionIsText.remove(sid);
        if (m_hasPendingRequest && m_pendingRequest.sessionId == sid) {
            m_hasPendingRequest = false;
            emit pendingRequestChanged();
        }
        if (m_hasActiveSession && m_activeSessionId == sid) {
            m_hasActiveSession = false;
            m_activeSessionId.clear();
            emit sessionChanged();
        }
        const QString failSub = reason.isEmpty() ? QStringLiteral("Unable to establish encrypted nearby connection") : reason;
        bool shown = false;
        if (m_overlay && m_overlay->hasQmlEngine()) {
            shown = m_overlay->showStatusToast(QStringLiteral("failed"), QStringLiteral("Connection failed"), failSub);
        } else if (m_overlay) {
            m_overlay->dismissActive(true);
        }
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::TransferFailed));
            sendDesktopNotification(QStringLiteral("Connection failed"), failSub);
        }
        setBanner(reason, true);
    });

    connect(m_engine, &TransferEngine::sessionDisconnected, this, [this](const QString& sid, const QString& peerName) {
        m_autoSendStagedOnConfirm = false;
        if (m_hasActiveSession && m_activeSessionId == sid) {
            m_hasActiveSession = false;
            m_activeSessionId.clear();
            emit sessionChanged();
        }
        setBanner(QStringLiteral("Disconnected from %1").arg(peerName), false);
    });

    connect(m_engine, &TransferEngine::incomingTransferOffer, this, [this](const TransferState& ts) {
        bool shownExternalConsent = false;
        if (ts.status == QLatin1String("offered")) {
            m_pendingOffer = ts;
            m_hasPendingOffer = true;
            emit pendingOfferChanged();

            QStringList allRels;
            QStringList previewNames;
            for (int i = 0; i < ts.files.size(); ++i) {
                allRels.append(ts.files[i].relativePath);
                if (i < 8)
                    previewNames.append(ts.files[i].relativePath.left(96));
            }
            const AppSettings cfg = m_config->settings();
            const bool hasConflict = SafeFs::hasDestinationConflict(cfg.receiveDir, allRels);
            const bool replaceNeedsExplicitConfirm =
                (cfg.conflictPolicy == QLatin1String("replace") && hasConflict);

            if (!isMainWindowOpen() && !replaceNeedsExplicitConfirm && m_overlay) {
                const QString shortFp = ts.peerFingerprint.size() >= 16
                    ? QStringLiteral("%1-%2-%3-%4")
                          .arg(ts.peerFingerprint.mid(0, 4).toUpper(),
                               ts.peerFingerprint.mid(4, 4).toUpper(),
                               ts.peerFingerprint.mid(8, 4).toUpper(),
                               ts.peerFingerprint.mid(12, 4).toUpper())
                    : QString();
                const QString sas = (m_hasActiveSession && m_activeSessionId == ts.sessionId)
                    ? m_activeSession.sasCode
                    : QString();
                const QString desc = ts.isTextNote
                    ? QStringLiteral("Incoming text note")
                    : QStringLiteral("Incoming nearby transfer");
                shownExternalConsent = m_overlay->showIncomingRequest(
                    QStringLiteral("offer:") + ts.transferId,
                    ts.peerName,
                    shortFp,
                    QStringLiteral("Connected TLS 1.3"),
                    sas,
                    /*verified=*/true,
                    static_cast<int>(ts.files.size()),
                    formatBytes(ts.totalBytes),
                    previewNames,
                    desc,
                    /*allowTrustPin=*/false,
                    /*isRemote=*/false);
            }
            if (!shownExternalConsent) {
                playFallbackSound(static_cast<int>(SoundEvent::ConnectionRequest));
                if (!replaceNeedsExplicitConfirm && !isMainWindowOpen() && m_env.notificationActionsSupported &&
                    !EnvironmentDetector::isSessionLockedOrUnknown()) {
                    sendInteractiveRequestNotification(
                        QStringLiteral("offer:") + ts.transferId,
                        QStringLiteral("Incoming files from ") + ts.peerName,
                        QStringLiteral("%1 file(s) · %2").arg(ts.files.size()).arg(formatBytes(ts.totalBytes)));
                    shownExternalConsent = true;
                } else if (!EnvironmentDetector::isSessionLocked()) {
                    showMainWindow();
                }
            }
        }
        emit transfersChanged();
        syncTrayState();
        if (!shownExternalConsent) {
            sendDesktopNotification(
                QStringLiteral("Incoming files from ") + ts.peerName,
                QStringLiteral("%1 file(s) · %2").arg(ts.files.size()).arg(formatBytes(ts.totalBytes)));
        }
    });

    connect(m_engine, &TransferEngine::transferUpdated, this, [this](const TransferState& ts) {
        if (m_hasPendingOffer && m_pendingOffer.transferId == ts.transferId && ts.status != QLatin1String("offered")) {
            m_hasPendingOffer = false;
            emit pendingOfferChanged();
        }
        emit transfersChanged();
        syncTrayState();
        if (ts.status == QLatin1String("cancelled") || ts.status == QLatin1String("rejected")) {
            emit historyChanged();
            const bool isCancel = (ts.status == QLatin1String("cancelled"));
            const QString tTitle = isCancel ? QStringLiteral("Transfer cancelled") : QStringLiteral("Transfer declined");
            const QString tSub = isCancel ? QStringLiteral("Transfer stopped before completion")
                                          : QStringLiteral("File transfer offer declined");
            bool shown = false;
            if (m_overlay && m_overlay->hasQmlEngine())
                shown = m_overlay->showStatusToast(isCancel ? QStringLiteral("cancelled") : QStringLiteral("declined"), tTitle, tSub);
            if (!shown) {
                playFallbackSound(static_cast<int>(SoundEvent::TransferFailed));
                sendDesktopNotification(tTitle, tSub);
            }
        }
    });

    connect(m_engine, &TransferEngine::transferCompleted, this, [this](const TransferState& ts) {
        if (m_hasPendingOffer && m_pendingOffer.transferId == ts.transferId) {
            m_hasPendingOffer = false;
            emit pendingOfferChanged();
        }
        emit transfersChanged();
        emit historyChanged();
        syncTrayState();
        const QString verb = ts.direction == QLatin1String("receive") ? QStringLiteral("Received") : QStringLiteral("Sent");
        const QString fileWord = ts.files.size() == 1 ? QStringLiteral("file") : QStringLiteral("files");
        const QString toastSub = QStringLiteral("%1 %2 %3, %4  ·  Verified with SHA-256")
            .arg(verb)
            .arg(ts.files.size())
            .arg(fileWord, formatBytes(ts.totalBytes));
        setBanner(toastSub, false);
        bool shown = false;
        if (m_overlay && m_overlay->hasQmlEngine())
            shown = m_overlay->showStatusToast(QStringLiteral("completed"), QStringLiteral("Transfer complete"), toastSub);
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::TransferCompleted));
            sendDesktopNotification(QStringLiteral("ZenDrop transfer complete"), toastSub);
        }
    });

    connect(m_engine, &TransferEngine::transferFailed, this, [this](const TransferState& ts) {
        if (m_hasPendingOffer && m_pendingOffer.transferId == ts.transferId) {
            m_hasPendingOffer = false;
            emit pendingOfferChanged();
        }
        emit transfersChanged();
        emit historyChanged();
        syncTrayState();
        const QString errText = ts.errorMessage.isEmpty()
            ? QStringLiteral("Connection interrupted before completion")
            : ts.errorMessage;
        setBanner(QStringLiteral("Transfer failed: ") + errText, true);
        bool shown = false;
        if (m_overlay && m_overlay->hasQmlEngine())
            shown = m_overlay->showStatusToast(QStringLiteral("failed"), QStringLiteral("Transfer failed"), errText);
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::TransferFailed));
            sendDesktopNotification(QStringLiteral("Transfer failed"), errText);
        }
    });

    connect(m_engine, &TransferEngine::peerRequestedFiles, this, [this](const QString& /*sid*/, const QString& peerName, const QString& note) {
        const QString msg = note.isEmpty()
            ? QStringLiteral("%1 asked you to choose files to share.").arg(peerName)
            : QStringLiteral("%1 requested files: \"%2\"").arg(peerName, note);
        setBanner(msg, false);
        sendDesktopNotification(QStringLiteral("File request from ") + peerName, msg);
        if (!EnvironmentDetector::isSessionLocked()) {
            showMainWindow();
            emit navigateToTab(1);
        }
    });

    if (m_overlay) {
        connect(m_overlay, &IOverlayHost::requestAccepted, this, &AppController::acceptIncomingRequest);
        connect(m_overlay, &IOverlayHost::requestDeclined, this, &AppController::declineIncomingRequest);
        connect(m_overlay, &IOverlayHost::pendingRequestCancelled, this, [this](const QString& sid) {
            if (sid.startsWith(QLatin1String("rm-")))
                cancelRemoteSession();
            else
                cancelOutgoingConnection();
        });
        connect(m_overlay, &IOverlayHost::fallbackNoticeNeeded, this, &AppController::sendDesktopNotification);
    }

    m_remoteCountdownTimer.setInterval(1000);
    connect(&m_remoteCountdownTimer, &QTimer::timeout, this, [this]() {
        if (m_wormhole && m_wormhole->state() == WormholeEngine::State::InvitationReady) {
            emit remoteChanged();
        } else {
            m_remoteCountdownTimer.stop();
        }
    });

    syncTrustToDiscovery();
}

void AppController::setUiLoaderCallback(std::function<QWindow*()> loader) {
    m_uiLoader = std::move(loader);
}

void AppController::setUiUnloaderCallback(std::function<void()> unloader) {
    m_uiUnloader = std::move(unloader);
}

bool AppController::requestCloseMainWindowToBackground() {
    const AppSettings s = m_config->settings();
    if (s.zendropEnabled && s.backgroundReceiving && m_uiUnloader) {
        if (m_mainWindow)
            m_mainWindow->hide();
        QTimer::singleShot(0, this, [this]() {
            if (m_uiUnloader)
                m_uiUnloader();
            onMainWindowClosedToBackground();
        });
        return true;
    }
    return false;
}

void AppController::setLegacyTrayCallbacks(LegacyTraySetupFn setupFn, LegacyTraySyncFn syncFn) {
    m_legacyTraySetup = std::move(setupFn);
    m_legacyTraySync = std::move(syncFn);
}

void AppController::attachMainWindow(QWindow* mainWindow) {
    m_mainWindow = mainWindow;
}

void AppController::onMainWindowClosedToBackground() {
    m_mainWindow = nullptr;
    // Event-driven discovery: idle background receiver does NOT need avahi-browse or UDP multicast listening!
    m_discovery->stopBrowsing();
    if (m_wormhole && !m_wormhole->isActive()) {
        resetRemoteState();
    }
    const AppSettings s = m_config->settings();
    if (!s.zendropEnabled || !s.backgroundReceiving) {
        quitApplication();
    }
}

void AppController::quitApplication() {
    for (const QString& p : std::as_const(m_stagedTextNotePaths))
        QFile::remove(p);
    m_stagedTextNotePaths.clear();
    m_discovery->stopAll();
    m_engine->stopAllAndClose(QStringLiteral("ZenDrop quitting"));
    if (m_wormhole) {
        m_wormhole->releaseAllResources();
        m_wormhole.reset();
    }
    if (m_overlay)
        m_overlay->dismissActive(false);
    SoundEngine::instance().shutdown();
    QCoreApplication::quit();
}

void AppController::showMainWindow() {
    if (!m_mainWindow && m_uiLoader) {
        m_mainWindow = m_uiLoader();
    }
    if (m_mainWindow) {
        m_mainWindow->show();
        m_mainWindow->raise();
        m_mainWindow->requestActivate();
        if (m_config->settings().zendropEnabled && m_config->settings().onboardingCompleted && !m_discovery->isBrowsing()) {
            m_discovery->startBrowsing();
        }
    }
    emit requestShowWindow();
}

bool AppController::trayAvailable() const {
    return (m_sniTray && m_sniTray->isRegistered()) || m_legacyTrayActive || m_env.trayAvailable;
}

void AppController::setupTray(QWindow* mainWindow) {
    if (mainWindow)
        m_mainWindow = mainWindow;
    if (m_sniTray || m_legacyTrayActive)
        return;

    auto* sni = new SniTrayIcon(this);
    const bool registeredNow = sni->registerOnSessionBus();
    if (registeredNow || m_env.displayServer == QLatin1String("wayland") ||
        !(m_env.displayServer == QLatin1String("x11") && m_env.x11SystemTrayAvailable)) {
        m_sniTray = sni;
        connect(m_sniTray, &SniTrayIcon::openRequested, this, &AppController::showMainWindow);
        connect(m_sniTray, &SniTrayIcon::toggleEnabledRequested, this, [this](bool enabled) {
            setSetting(QStringLiteral("zendropEnabled"), enabled);
        });
        connect(m_sniTray, &SniTrayIcon::toggleVisibleRequested, this, [this](bool visible) {
            if (visible)
                setSetting(QStringLiteral("hiddenTrustedOnly"), false);
            setSetting(QStringLiteral("discoverable"), visible);
        });
        connect(m_sniTray, &SniTrayIcon::openReceivedRequested, this, &AppController::openReceivedFolder);
        connect(m_sniTray, &SniTrayIcon::quitRequested, this, &AppController::quitApplication);
        syncTrayState();
        return;
    }
    delete sni;

    // Fallback for bare X11 environments ONLY when an actual _NET_SYSTEM_TRAY_Sn manager is running!
    // Never load libzendrop_ui.so (Qt6::Widgets + Qt6::Qml) in background mode on trayless sessions!
    if (m_env.displayServer == QLatin1String("x11") && m_env.x11SystemTrayAvailable &&
        m_legacyTraySetup && m_legacyTraySetup()) {
        m_legacyTrayActive = true;
        syncTrayState();
    }
}

void AppController::syncTrayState() {
    if (!m_sniTray && !m_legacyTrayActive)
        return;
    const AppSettings s = m_config->settings();
    const bool netPermitted = isRuntimeNetworkingPermitted(s);
    const bool canToggleVisible = netPermitted && s.allowIncomingRequests;
    const bool nearbyVisible = netPermitted && s.discoverable && !s.hiddenTrustedOnly;

    QString statusLine = QStringLiteral("Status: Ready");
    if (!s.zendropEnabled) {
        statusLine = QStringLiteral("Status: Off (Network halted)");
    } else if (!netPermitted) {
        statusLine = QStringLiteral("Status: Complete onboarding to enable");
    } else {
        int activeCount = 0;
        const auto list = m_engine->activeTransfers();
        for (const auto& t : list) {
            if (t.status == QLatin1String("active") || t.status == QLatin1String("offered")) {
                ++activeCount;
                const int pct = t.totalBytes > 0 ? static_cast<int>((t.transferredBytes * 100) / t.totalBytes) : 0;
                statusLine = QStringLiteral("Transferring: %1% (%2)")
                    .arg(pct)
                    .arg(t.speedBytesPerSec > 0 ? (formatBytes(static_cast<qint64>(t.speedBytesPerSec)) + QStringLiteral("/s")) : QStringLiteral("starting"));
                break;
            }
        }
        if (activeCount == 0) {
            statusLine = (s.discoverable && !s.hiddenTrustedOnly && s.allowIncomingRequests)
                ? QStringLiteral("Status: Visible on local LAN")
                : QStringLiteral("Status: Hidden · Ready to send");
        }
    }

    const bool sysDark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    if (m_sniTray) {
        m_sniTray->updateState(s.zendropEnabled, nearbyVisible, canToggleVisible, statusLine, sysDark);
    } else if (m_legacyTrayActive && m_legacyTraySync) {
        m_legacyTraySync(s.zendropEnabled, nearbyVisible, canToggleVisible, statusLine);
    }
}

void AppController::applyRuntimeNetworkPolicy() {
    const AppSettings s = m_config->settings();
    if (!s.zendropEnabled) {
        m_discovery->stopAll();
        m_engine->stopAllAndClose(QStringLiteral("ZenDrop disabled by user"));
        if (m_wormhole) {
            if (m_wormhole->isActive())
                m_wormhole->cancelActiveSession();
            resetRemoteState();
        }
        if (m_overlay)
            m_overlay->dismissActive(false);
        SoundEngine::instance().cancelActive();
        m_hasActiveSession = false;
        m_activeSessionId.clear();
        m_hasPendingRequest = false;
        m_hasPendingOffer = false;
        emit sessionChanged();
        emit pendingRequestChanged();
        emit pendingOfferChanged();
        emit peersChanged();
        emit transfersChanged();
        // Section 3 Target: When ZenDrop is disabled and no UI window is open, retain zero background processes!
        if (!isMainWindowOpen()) {
            QTimer::singleShot(0, this, &AppController::quitApplication);
        }
    } else if (!isRuntimeNetworkingPermitted(s)) {
        // Section 9 Privacy Gate: Do not expose any network listener or LAN discovery socket
        // on a fresh installation prior to explicit user onboarding / configured consent!
        m_discovery->stopAll();
        m_engine->stopListening();
    } else {
        if (!m_engine->isListening()) {
            QString err;
            m_engine->startListening(s.listenPort, &err);
        }
        m_discovery->configure(m_identity->deviceId(), s.deviceName, s.avatarId, m_engine->listenPort(), s.preferredInterface);
        // Only run active LAN browsing (avahi-browse + multicast listener) while the UI window is open!
        if (isMainWindowOpen())
            m_discovery->startBrowsing();
        else
            m_discovery->stopBrowsing();
        m_discovery->setDiscoverable(s.onboardingCompleted && s.discoverable && !s.hiddenTrustedOnly && s.allowIncomingRequests);
    }
    syncTrayState();
    emit networkChanged();
}

void AppController::preloadSharedPaths(const QStringList& paths) {
    addLocalPaths(paths);
    showMainWindow();
    if (!m_selectedPaths.isEmpty())
        emit navigateToTab(1);
}

QString AppController::localAddress() const {
    return EnvironmentDetector::primaryLanAddress(m_config->settings().preferredInterface);
}

QString AppController::pairUri() const {
    return m_engine->buildLocalPairQrUri(localAddress());
}

QString AppController::pairQrSvg() const {
    return QrSvg::encodeToSvgDataUri(pairUri(), QStringLiteral("#0b1826"), QStringLiteral("#ffffff"));
}

QVariantList AppController::peersList() const {
    QVariantList out;
    if (!m_config->settings().zendropEnabled)
        return out;
    for (const auto& p : m_discovery->peers()) {
        QVariantMap m;
        m[QStringLiteral("deviceId")] = p.deviceId;
        m[QStringLiteral("displayName")] = p.disambiguatedName.isEmpty() ? p.displayName : p.disambiguatedName;
        m[QStringLiteral("avatarId")] = p.avatarId;
        m[QStringLiteral("host")] = p.host;
        m[QStringLiteral("port")] = p.port;
        m[QStringLiteral("compatible")] = p.compatible;
        m[QStringLiteral("protocolVersion")] = p.protocolVersion;
        m[QStringLiteral("trusted")] = p.trusted;
        m[QStringLiteral("source")] = p.source;
        m[QStringLiteral("connected")] = m_hasActiveSession && m_activeSession.peerDeviceId == p.deviceId && m_activeSession.state == QLatin1String("connected");
        out.append(m);
    }
    return out;
}

QVariantMap AppController::activeSessionMap() const {
    if (!m_hasActiveSession) return {};
    QVariantMap m;
    m[QStringLiteral("sessionId")] = m_activeSession.sessionId;
    m[QStringLiteral("peerDeviceId")] = m_activeSession.peerDeviceId;
    m[QStringLiteral("peerName")] = m_activeSession.peerDisplayName;
    m[QStringLiteral("peerAvatarId")] = m_activeSession.peerAvatarId;
    m[QStringLiteral("peerShortFingerprint")] = m_activeSession.peerShortFingerprint;
    m[QStringLiteral("sasCode")] = m_activeSession.sasCode;
    m[QStringLiteral("trusted")] = m_activeSession.trusted;
    m[QStringLiteral("qrVerified")] = m_activeSession.qrVerified;
    m[QStringLiteral("state")] = m_activeSession.state;
    m[QStringLiteral("initiator")] = m_activeSession.initiator;
    return m;
}

QVariantMap AppController::pendingRequestMap() const {
    if (!m_hasPendingRequest) return {};
    QVariantMap m;
    m[QStringLiteral("sessionId")] = m_pendingRequest.sessionId;
    m[QStringLiteral("peerDeviceId")] = m_pendingRequest.peerDeviceId;
    m[QStringLiteral("peerName")] = m_pendingRequest.peerDisplayName;
    m[QStringLiteral("peerAvatarId")] = m_pendingRequest.peerAvatarId;
    m[QStringLiteral("peerShortFingerprint")] = m_pendingRequest.peerShortFingerprint;
    m[QStringLiteral("sasCode")] = m_pendingRequest.sasCode;
    m[QStringLiteral("trusted")] = m_pendingRequest.trusted;
    m[QStringLiteral("qrVerified")] = m_pendingRequest.qrVerified;
    m[QStringLiteral("fileCount")] = m_pendingRequest.previewFileCount;
    m[QStringLiteral("totalSizeText")] = m_pendingRequest.previewFileCount > 0 ? formatBytes(m_pendingRequest.previewTotalBytes) : QString();
    m[QStringLiteral("fileNames")] = m_pendingRequest.previewFileNames;
    m[QStringLiteral("isRemote")] = m_pendingRequestIsRemote;
    m[QStringLiteral("showInAppDialog")] = !m_pendingRequestOverlayShown;
    return m;
}

void AppController::onPrepareForSleep(bool sleeping) {
    if (sleeping) {
        // Entering system sleep/suspend: stop multicast beacons/Avahi and pause active nearby streams cleanly
        m_discovery->stopAll();
        for (const auto& t : m_engine->activeTransfers()) {
            if (t.status == QLatin1String("active"))
                m_engine->pauseTransfer(t.transferId);
        }
    } else {
        // Waking from sleep: bounded 1.5s link-settle restore (never silently connects to unverified devices!)
        QTimer::singleShot(1500, this, [this]() {
            if (m_config->settings().zendropEnabled) {
                applyRuntimeNetworkPolicy();
                m_discovery->handleNetworkInterfaceChange();
            }
        });
    }
}

QVariantMap AppController::pendingTransferOfferMap() const {
    if (!m_hasPendingOffer) return {};
    QVariantMap m;
    m[QStringLiteral("transferId")] = m_pendingOffer.transferId;
    m[QStringLiteral("peerName")] = m_pendingOffer.peerName;
    m[QStringLiteral("fileCount")] = m_pendingOffer.files.size();
    m[QStringLiteral("totalBytes")] = m_pendingOffer.totalBytes;
    m[QStringLiteral("totalSizeText")] = formatBytes(m_pendingOffer.totalBytes);
    m[QStringLiteral("isTextNote")] = m_pendingOffer.isTextNote;
    QStringList names;
    QStringList allRels;
    for (int i = 0; i < m_pendingOffer.files.size(); ++i) {
        allRels.append(m_pendingOffer.files[i].relativePath);
        if (i < 6)
            names.append(m_pendingOffer.files[i].relativePath);
    }
    m[QStringLiteral("fileNames")] = names;
    m[QStringLiteral("hasConflict")] = SafeFs::hasDestinationConflict(m_config->settings().receiveDir, allRels);
    return m;
}

QVariantList AppController::transfersList() const {
    QVariantList out;
    for (const auto& t : m_engine->activeTransfers()) {
        QVariantMap m;
        m[QStringLiteral("transferId")] = t.transferId;
        m[QStringLiteral("direction")] = t.direction;
        m[QStringLiteral("transport")] = QStringLiteral("nearby");
        m[QStringLiteral("routeMode")] = QStringLiteral("Direct TLS 1.3");
        m[QStringLiteral("peerName")] = t.peerName;
        m[QStringLiteral("status")] = t.status;
        m[QStringLiteral("isTextNote")] = t.isTextNote;
        m[QStringLiteral("errorMessage")] = t.errorMessage;
        m[QStringLiteral("fileCount")] = t.files.size();
        m[QStringLiteral("fileSummary")] = t.files.isEmpty()
            ? QString()
            : (t.files.size() == 1 ? t.files.first().relativePath
                                   : QStringLiteral("%1 (+%2)").arg(t.files.first().relativePath).arg(t.files.size() - 1));

        // Explicit honest capability flags (Section 4: never display nonfunctional controls!)
        const bool isOut = (t.direction == QLatin1String("send"));
        m[QStringLiteral("canPause")] = (t.status == QLatin1String("active"));
        m[QStringLiteral("canResume")] = (t.status == QLatin1String("paused"));
        m[QStringLiteral("canCancel")] = (t.status == QLatin1String("active") ||
                                          t.status == QLatin1String("paused") ||
                                          t.status == QLatin1String("offered") ||
                                          t.status == QLatin1String("queued"));
        m[QStringLiteral("canPromote")] = (t.status == QLatin1String("queued"));
        m[QStringLiteral("canRetry")] = isOut && !t.sourcePaths.isEmpty() &&
                                        (t.status == QLatin1String("failed") ||
                                         t.status == QLatin1String("cancelled") ||
                                         t.status == QLatin1String("rejected"));
        m[QStringLiteral("retryLabel")] = QStringLiteral("Retry");

        // Individual file progress + Overall progress
        const int curIdx = qBound(0, t.currentFileIndex, qMax(0, static_cast<int>(t.files.size()) - 1));
        const QString curName = t.files.isEmpty() ? QString() : t.files[curIdx].relativePath;
        const qint64 curFileTotal = t.files.isEmpty() ? 0 : t.files[curIdx].size;
        const qint64 curFileDone = (t.status == QLatin1String("completed")) ? curFileTotal : qMin(curFileTotal, t.currentFileTransferredBytes);
        const double curFilePct = (curFileTotal > 0)
            ? qBound(0.0, static_cast<double>(curFileDone) / static_cast<double>(curFileTotal), 1.0)
            : (t.status == QLatin1String("completed") ? 1.0 : 0.0);

        m[QStringLiteral("currentFileName")] = curName;
        m[QStringLiteral("currentFileIndexText")] = QStringLiteral("%1 of %2").arg(qMin<int>(t.files.size(), t.currentFileIndex + 1)).arg(t.files.size());
        m[QStringLiteral("currentFileProgress")] = curFilePct;
        m[QStringLiteral("currentFileSizeText")] = QStringLiteral("%1 / %2").arg(formatBytes(curFileDone), formatBytes(curFileTotal));

        m[QStringLiteral("totalBytes")] = t.totalBytes;
        m[QStringLiteral("transferredBytes")] = t.transferredBytes;
        m[QStringLiteral("totalSizeText")] = formatBytes(t.totalBytes);
        m[QStringLiteral("transferredSizeText")] = formatBytes(t.transferredBytes);
        const double pct = (t.totalBytes > 0)
            ? qBound(0.0, static_cast<double>(t.transferredBytes) / static_cast<double>(t.totalBytes), 1.0)
            : (t.status == QLatin1String("completed") ? 1.0 : 0.0);
        m[QStringLiteral("progress")] = pct;
        m[QStringLiteral("speedText")] = (t.status == QLatin1String("paused"))
            ? QStringLiteral("Paused")
            : ((t.status == QLatin1String("queued"))
               ? QStringLiteral("Queued")
               : (t.speedBytesPerSec > 0 ? (formatBytes(static_cast<qint64>(t.speedBytesPerSec)) + QStringLiteral("/s")) : QStringLiteral("—")));
        m[QStringLiteral("etaText")] = (t.etaSeconds >= 0 && t.status == QLatin1String("active"))
            ? (t.etaSeconds == 0 ? QStringLiteral("< 1s") : QStringLiteral("~%1s").arg(t.etaSeconds))
            : QStringLiteral("—");
        const QString destPath = (t.files.size() == 1) ? t.files.first().finalPath : t.primaryDestPath;
        m[QStringLiteral("destPath")] = destPath;
        m[QStringLiteral("destIsSingleFile")] = (t.files.size() == 1 && !t.files.first().finalPath.isEmpty());
        out.append(m);
    }

    // Also include an active/paused Remote Magic Wormhole streaming transfer if in progress
    if (m_wormhole && (m_wormhole->state() == WormholeEngine::State::Transferring ||
                       m_wormhole->state() == WormholeEngine::State::ChannelConfirmed)) {
        const RemoteOfferInfo ro = m_wormhole->currentOffer();
        const qint64 done = m_wormhole->bytesTransferred();
        const qint64 tot = m_wormhole->bytesTotal();
        const double spd = m_wormhole->speedBytesPerSec();
        const bool isPaused = m_wormhole->isPaused();
        const double pct = tot > 0 ? qBound(0.0, static_cast<double>(done) / static_cast<double>(tot), 1.0) : 0.0;
        const int eta = (!isPaused && spd > 1024.0 && tot > done) ? static_cast<int>((tot - done) / spd) : -1;

        QVariantMap rm;
        rm[QStringLiteral("transferId")] = m_wormhole->sessionId();
        rm[QStringLiteral("direction")] = m_wormhole->isSender() ? QStringLiteral("send") : QStringLiteral("receive");
        rm[QStringLiteral("transport")] = QStringLiteral("remote");
        rm[QStringLiteral("routeMode")] = m_wormhole->transportMode();
        rm[QStringLiteral("peerName")] = m_wormhole->peerDisplayName() + QStringLiteral(" · ") + m_wormhole->transportMode();
        rm[QStringLiteral("status")] = isPaused ? QStringLiteral("paused") : QStringLiteral("active");
        rm[QStringLiteral("isTextNote")] = m_wormhole->isTextNote();
        rm[QStringLiteral("errorMessage")] = QString();
        rm[QStringLiteral("fileCount")] = qMax(1, ro.fileCount);
        rm[QStringLiteral("fileSummary")] = ro.primaryName;
        rm[QStringLiteral("canPause")] = (m_wormhole->state() == WormholeEngine::State::Transferring && !isPaused);
        rm[QStringLiteral("canResume")] = (m_wormhole->state() == WormholeEngine::State::Transferring && isPaused);
        rm[QStringLiteral("canCancel")] = true;
        rm[QStringLiteral("canPromote")] = false;
        rm[QStringLiteral("canRetry")] = false;
        rm[QStringLiteral("retryLabel")] = QStringLiteral("New Code");
        rm[QStringLiteral("currentFileName")] = ro.primaryName;
        rm[QStringLiteral("currentFileIndexText")] = QStringLiteral("1 of %1").arg(qMax(1, ro.fileCount));
        rm[QStringLiteral("currentFileProgress")] = pct;
        rm[QStringLiteral("currentFileSizeText")] = QStringLiteral("%1 / %2").arg(formatBytes(done), formatBytes(tot));
        rm[QStringLiteral("totalBytes")] = tot;
        rm[QStringLiteral("transferredBytes")] = done;
        rm[QStringLiteral("totalSizeText")] = formatBytes(tot);
        rm[QStringLiteral("transferredSizeText")] = formatBytes(done);
        rm[QStringLiteral("progress")] = pct;
        rm[QStringLiteral("speedText")] = isPaused ? QStringLiteral("Paused") : (spd > 0 ? (formatBytes(static_cast<qint64>(spd)) + QStringLiteral("/s")) : QStringLiteral("—"));
        rm[QStringLiteral("etaText")] = eta >= 0 ? (eta == 0 ? QStringLiteral("< 1s") : QStringLiteral("~%1s").arg(eta)) : QStringLiteral("—");
        rm[QStringLiteral("destPath")] = QString();
        rm[QStringLiteral("destIsSingleFile")] = !ro.isDirectoryBundle;
        out.append(rm);
    }
    return out;
}

QVariantList AppController::historyList() const {
    QVariantList out;
    for (const auto& h : m_config->listHistory(200)) {
        QVariantMap m;
        m[QStringLiteral("transferId")] = h.transferId;
        m[QStringLiteral("direction")] = h.direction;
        m[QStringLiteral("transport")] = h.transport;
        m[QStringLiteral("routeMode")] = h.routeMode;
        m[QStringLiteral("peerId")] = h.peerId;
        m[QStringLiteral("peerName")] = h.peerName;
        m[QStringLiteral("fileSummary")] = h.fileSummary;
        m[QStringLiteral("fileCount")] = h.fileCount;
        m[QStringLiteral("totalBytes")] = h.totalBytes;
        m[QStringLiteral("totalSizeText")] = formatBytes(h.totalBytes);
        m[QStringLiteral("transferredSizeText")] = formatBytes(h.transferredBytes);
        m[QStringLiteral("status")] = h.status;
        m[QStringLiteral("verified")] = h.verified;
        m[QStringLiteral("isTextNote")] = h.isTextNote;
        m[QStringLiteral("sha256Short")] = h.sha256.left(12);
        m[QStringLiteral("destPath")] = h.destPath;
        const QFileInfo fi(h.destPath);
        m[QStringLiteral("destExists")] = !h.destPath.isEmpty() && fi.exists();
        m[QStringLiteral("destIsFile")] = !h.destPath.isEmpty() && fi.exists() && fi.isFile();
        m[QStringLiteral("canCopyText")] = h.isTextNote && h.status == QLatin1String("completed") &&
                                           !h.destPath.isEmpty() && fi.exists() && fi.isFile() &&
                                           fi.size() <= SafeFs::kMaxTextShareBytes;
        bool sourcesExist = !h.sourcePaths.isEmpty();
        for (const QString& sp : h.sourcePaths) {
            if (!QFileInfo::exists(sp)) { sourcesExist = false; break; }
        }
        m[QStringLiteral("canRetry")] = (h.direction == QLatin1String("send")) && sourcesExist &&
                                        (h.status == QLatin1String("failed") ||
                                         h.status == QLatin1String("cancelled") ||
                                         h.status == QLatin1String("rejected"));
        m[QStringLiteral("retryLabel")] = (h.transport == QLatin1String("remote"))
            ? QStringLiteral("New Code")
            : QStringLiteral("Retry");
        m[QStringLiteral("errorMessage")] = h.errorMessage;
        m[QStringLiteral("timeText")] = QDateTime::fromSecsSinceEpoch(h.finishedAt > 0 ? h.finishedAt : h.createdAt).toString(QStringLiteral("MMM d, hh:mm"));
        out.append(m);
    }
    return out;
}

QVariantList AppController::trustedPeersList() const {
    QVariantList out;
    for (const auto& p : m_config->listTrustedPeers()) {
        QVariantMap m;
        m[QStringLiteral("deviceId")] = p.deviceId;
        m[QStringLiteral("displayName")] = p.effectiveName();
        m[QStringLiteral("rawDisplayName")] = p.displayName;
        m[QStringLiteral("customAlias")] = p.customAlias;
        m[QStringLiteral("avatarId")] = p.avatarId;
        m[QStringLiteral("shortFingerprint")] = QStringLiteral("%1-%2-%3-%4")
            .arg(p.fingerprint.mid(0, 4).toUpper(), p.fingerprint.mid(4, 4).toUpper(),
                 p.fingerprint.mid(8, 4).toUpper(), p.fingerprint.mid(12, 4).toUpper());
        m[QStringLiteral("autoAccept")] = p.autoAcceptTransfers;
        m[QStringLiteral("lastSeenText")] = QDateTime::fromSecsSinceEpoch(p.lastSeen).toString(QStringLiteral("MMM d, hh:mm"));
        out.append(m);
    }
    return out;
}

QVariantList AppController::selectedFilesList() const {
    return m_selectedMeta;
}

void AppController::completeOnboarding(const QString& deviceName,
                                       const QString& avatarId,
                                       const QString& receiveDir,
                                       bool discoverable,
                                       bool animationsEnabled,
                                       bool backgroundReceiving) {
    AppSettings s = m_config->settings();
    s.deviceName = deviceName.trimmed().isEmpty() ? QStringLiteral("Linux Device") : deviceName.trimmed().left(48);
    s.avatarId = avatarId.isEmpty() ? QStringLiteral("wave") : avatarId;
    if (!receiveDir.trimmed().isEmpty())
        s.receiveDir = receiveDir.trimmed();
    s.discoverable = discoverable;
    s.animationsEnabled = animationsEnabled;
    if (backgroundReceiving) {
        s.backgroundReceiving = true;
        s.autoStart = true;
    }
    s.zendropEnabled = true;
    s.onboardingCompleted = true;
    m_config->saveSettings(s);

    applyRuntimeNetworkPolicy();
    emit settingsChanged();
}

void AppController::setSetting(const QString& key, const QVariant& value) {
    QString err;
    if (!m_config->updateSettingFromJson(key, QJsonValue::fromVariant(value), &err)) {
        setBanner(err, true);
        return;
    }
    applyRuntimeNetworkPolicy();
    emit settingsChanged();
}

void AppController::refreshDiscovery() {
    if (!m_config->settings().zendropEnabled) {
        setBanner(QStringLiteral("Turn ZenDrop On to scan for nearby devices"), false);
        return;
    }
    m_discovery->refreshNow();
    emit networkChanged();
    emit peersChanged();
}

void AppController::collectStagedPreview(int* countOut, qint64* totalBytesOut, QStringList* namesOut) const {
    if (countOut) *countOut = 0;
    if (totalBytesOut) *totalBytesOut = 0;
    if (namesOut) namesOut->clear();
    if (m_selectedPaths.isEmpty())
        return;

    QList<SafeFileCandidate> candidates;
    qint64 total = 0;
    if (!SafeFs::collectLocalSelection(m_selectedPaths, &candidates, &total))
        return;
    if (countOut) *countOut = candidates.size();
    if (totalBytesOut) *totalBytesOut = total;
    if (namesOut) {
        for (int i = 0; i < qMin<qsizetype>(8, candidates.size()); ++i)
            namesOut->append(candidates[i].relativePath.left(96));
    }
}

void AppController::connectToDevice(const QString& deviceId) {
    if (!m_config->settings().zendropEnabled) {
        setBanner(QStringLiteral("ZenDrop is currently turned off"), true);
        return;
    }
    DiscoveredPeer p;
    if (!m_discovery->findPeer(deviceId, &p)) {
        setBanner(QStringLiteral("Device is no longer reachable on the local network"), true);
        return;
    }
    if (!p.compatible) {
        setBanner(QStringLiteral("Incompatible ZenDrop protocol version (v%1)").arg(p.protocolVersion), true);
        return;
    }
    int pCount = 0;
    qint64 pBytes = 0;
    QStringList pNames;
    collectStagedPreview(&pCount, &pBytes, &pNames);
    m_autoSendStagedOnConfirm = (pCount > 0);

    const QString sid = m_engine->connectToPeer(p.host, p.port, p.deviceId, {}, {}, pCount, pBytes, pNames);
    if (!sid.isEmpty()) {
        m_activeSessionId = sid;
        m_activeSession = PeerSessionInfo{};
        m_activeSession.sessionId = sid;
        m_activeSession.peerDeviceId = p.deviceId;
        m_activeSession.peerDisplayName = p.displayName;
        m_activeSession.state = QStringLiteral("pending");
        m_activeSession.initiator = true;
        m_hasActiveSession = true;
        emit sessionChanged();
        setBanner(QStringLiteral("Request sent to %1 — awaiting approval").arg(p.displayName), false);
        if (m_overlay && m_overlay->hasQmlEngine()) {
            m_overlay->showSenderPendingApproval(
                sid,
                p.displayName,
                QStringLiteral("Waiting for approval"),
                QString(),
                pCount,
                pCount > 0 ? formatBytes(pBytes) : QString(),
                pNames,
                QStringLiteral("Waiting for recipient approval"),
                /*withWave=*/false);
        }
    }
}

void AppController::connectManual(const QString& host, int port) {
    if (!m_config->settings().zendropEnabled) {
        setBanner(QStringLiteral("ZenDrop is currently turned off"), true);
        return;
    }
    const QString h = host.trimmed();
    if (h.isEmpty() || port <= 0 || port > 65535) {
        setBanner(QStringLiteral("Enter a valid local IP address and port"), true);
        return;
    }
    int pCount = 0;
    qint64 pBytes = 0;
    QStringList pNames;
    collectStagedPreview(&pCount, &pBytes, &pNames);
    m_autoSendStagedOnConfirm = (pCount > 0);

    const QString sid = m_engine->connectToPeer(h, static_cast<quint16>(port), {}, {}, {}, pCount, pBytes, pNames);
    if (!sid.isEmpty()) {
        const QString peerLabel = QStringLiteral("%1:%2").arg(h).arg(port);
        m_activeSessionId = sid;
        m_activeSession = PeerSessionInfo{};
        m_activeSession.sessionId = sid;
        m_activeSession.peerDisplayName = peerLabel;
        m_activeSession.state = QStringLiteral("pending");
        m_activeSession.initiator = true;
        m_hasActiveSession = true;
        emit sessionChanged();
        setBanner(QStringLiteral("Connecting to %1 over TLS 1.3…").arg(peerLabel), false);
        if (m_overlay && m_overlay->hasQmlEngine()) {
            m_overlay->showSenderPendingApproval(
                sid,
                peerLabel,
                QStringLiteral("Waiting for approval"),
                QString(),
                pCount,
                pCount > 0 ? formatBytes(pBytes) : QString(),
                pNames,
                QStringLiteral("Waiting for recipient approval"),
                /*withWave=*/false);
        }
    }
}

void AppController::connectPairQr(const QString& uri) {
    if (!m_config->settings().zendropEnabled) {
        setBanner(QStringLiteral("ZenDrop is currently turned off"), true);
        return;
    }
    const PairQrPayload qr = Protocol::decodePairQrUri(uri);
    if (!qr.valid) {
        setBanner(QStringLiteral("Invalid or incompatible ZenDrop pairing code"), true);
        return;
    }
    int pCount = 0;
    qint64 pBytes = 0;
    QStringList pNames;
    collectStagedPreview(&pCount, &pBytes, &pNames);
    m_autoSendStagedOnConfirm = (pCount > 0);

    const QString sid = m_engine->connectToPeer(qr.host, qr.port, qr.deviceId, qr.fingerprint, qr.token, pCount, pBytes, pNames);
    if (!sid.isEmpty()) {
        m_activeSessionId = sid;
        m_activeSession = PeerSessionInfo{};
        m_activeSession.sessionId = sid;
        m_activeSession.peerDeviceId = qr.deviceId;
        m_activeSession.peerDisplayName = qr.displayName;
        m_activeSession.state = QStringLiteral("pending");
        m_activeSession.initiator = true;
        m_hasActiveSession = true;
        emit sessionChanged();
        setBanner(QStringLiteral("Pairing with %1 using pinned certificate…").arg(qr.displayName), false);
        if (m_overlay && m_overlay->hasQmlEngine()) {
            m_overlay->showSenderPendingApproval(
                sid,
                qr.displayName,
                QStringLiteral("Waiting for approval"),
                QString(),
                pCount,
                pCount > 0 ? formatBytes(pBytes) : QString(),
                pNames,
                QStringLiteral("Waiting for recipient approval"),
                /*withWave=*/false);
        }
    }
}

void AppController::acceptIncomingRequest(const QString& sessionId, bool trustPeer) {
    if (sessionId.startsWith(QLatin1String("offer:"))) {
        if (m_overlay)
            m_overlay->dismissActive(true);
        const QString tid = sessionId.mid(6);
        acceptTransferOffer(tid, m_config->settings().conflictPolicy);
        return;
    }
    if (sessionId.startsWith(QLatin1String("rm-"))) {
        if (m_overlay)
            m_overlay->dismissActive(true);
        if (m_hasPendingRequest && m_pendingRequest.sessionId == sessionId) {
            m_hasPendingRequest = false;
            m_pendingRequestIsRemote = false;
            emit pendingRequestChanged();
        }
        // Enforce mandatory explicit confirmation whenever conflictPolicy == "replace" and destination conflicts exist!
        if (m_config->settings().conflictPolicy == QLatin1String("replace") &&
            remoteStateMap().value(QStringLiteral("offerHasConflict")).toBool()) {
            showMainWindow();
            emit navigateToTab(5);
            setBanner(QStringLiteral("Existing file conflict detected — confirm Replace overwrite in Remote Sharing to proceed"), false);
            return;
        }
        if (m_wormhole)
            m_wormhole->acceptIncomingOffer(m_config->settings().conflictPolicy);
        return;
    }
    if (m_overlay)
        m_overlay->dismissActive(true);
    const bool approvePreview = m_hasPendingRequest &&
                                m_pendingRequest.sessionId == sessionId &&
                                m_pendingRequest.previewFileCount > 0;
    m_engine->acceptConnection(sessionId, trustPeer, approvePreview);
}

void AppController::declineIncomingRequest(const QString& sessionId) {
    if (sessionId.startsWith(QLatin1String("offer:"))) {
        const QString tid = sessionId.mid(6);
        declineTransferOffer(tid);
        return;
    }
    const QString peerName = (m_hasPendingRequest && m_pendingRequest.sessionId == sessionId)
        ? m_pendingRequest.peerDisplayName
        : QString();
    if (sessionId.startsWith(QLatin1String("rm-"))) {
        if (m_hasPendingRequest && m_pendingRequest.sessionId == sessionId) {
            m_hasPendingRequest = false;
            m_pendingRequestIsRemote = false;
            emit pendingRequestChanged();
        }
        if (m_wormhole)
            m_wormhole->declineIncomingOffer();
        return;
    }
    if (m_hasPendingRequest && m_pendingRequest.sessionId == sessionId) {
        m_hasPendingRequest = false;
        emit pendingRequestChanged();
    }
    m_engine->declineConnection(sessionId);
    if (m_overlay && m_overlay->hasQmlEngine()) {
        m_overlay->showStatusToast(
            QStringLiteral("declined"),
            QStringLiteral("Transfer declined"),
            peerName.isEmpty()
                ? QStringLiteral("Incoming transfer request declined")
                : QStringLiteral("Declined request from %1").arg(peerName));
    } else if (m_overlay) {
        m_overlay->dismissActive(true);
    }
}

void AppController::cancelOutgoingConnection() {
    m_autoSendStagedOnConfirm = false;
    if (m_hasActiveSession && m_activeSession.state == QLatin1String("pending")) {
        m_engine->cancelPendingConnection(m_activeSessionId);
        if (m_overlay && m_overlay->hasQmlEngine()) {
            m_overlay->showStatusToast(QStringLiteral("cancelled"),
                                       QStringLiteral("Transfer cancelled"),
                                       QStringLiteral("Connection request cancelled"));
        }
    }
}

void AppController::disconnectSession() {
    m_autoSendStagedOnConfirm = false;
    if (m_hasActiveSession)
        m_engine->disconnectSession(m_activeSessionId);
}

void AppController::addLocalUrls(const QVariantList& urls) {
    QStringList paths;
    for (const QVariant& v : urls) {
        const QUrl u = v.toUrl();
        const QString p = u.isLocalFile() ? u.toLocalFile() : v.toString();
        if (!p.isEmpty())
            paths.append(p);
    }
    addLocalPaths(paths);
}

void AppController::addLocalPaths(const QStringList& paths) {
    for (const QString& p : paths) {
        const QFileInfo fi(p);
        if (!fi.exists() || fi.isSymLink())
            continue;
        const QString canon = fi.canonicalFilePath();
        if (!canon.isEmpty() && !m_selectedPaths.contains(canon))
            m_selectedPaths.append(canon);
    }
    recomputeSelectedSize();
}

bool AppController::stageTextNote(const QString& text) {
    QString outPath, err;
    const QString stageDir = m_config->cacheDir() + QStringLiteral("/staged-notes");
    if (!SafeFs::writeStagedTextNote(stageDir, QStringLiteral("ZenDrop-Note"), text, &outPath, &err)) {
        setBanner(err, true);
        return false;
    }
    m_stagedTextNotePaths.insert(outPath);
    addLocalPaths({outPath});
    setBanner(QStringLiteral("Staged text note (%1) — choose recipient to share").arg(formatBytes(text.toUtf8().size())), false);
    return true;
}

bool AppController::stageClipboardText() {
    // STRICT PRIVACY INVARIANT (Section 3): Read clipboard ONCE strictly upon explicit user click!
    // Never attach a dataChanged signal or background clipboard watcher.
    auto* cb = QGuiApplication::clipboard();
    if (!cb) {
        setBanner(QStringLiteral("System clipboard is unavailable"), true);
        return false;
    }
    const QString cbText = cb->text();
    if (cbText.trimmed().isEmpty()) {
        setBanner(QStringLiteral("Clipboard does not currently contain text to share"), true);
        return false;
    }
    QString outPath, err;
    const QString stageDir = m_config->cacheDir() + QStringLiteral("/staged-notes");
    if (!SafeFs::writeStagedTextNote(stageDir, QStringLiteral("ZenDrop-Clipboard"), cbText, &outPath, &err)) {
        setBanner(err, true);
        return false;
    }
    m_stagedTextNotePaths.insert(outPath);
    addLocalPaths({outPath});
    setBanner(QStringLiteral("Staged current clipboard text (%1) — review before sending").arg(formatBytes(cbText.toUtf8().size())), false);
    return true;
}

bool AppController::copyTextFileContent(const QString& path) {
    if (path.isEmpty()) return false;
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile() || fi.isSymLink() || fi.size() > SafeFs::kMaxTextShareBytes) {
        setBanner(QStringLiteral("Text note file is unavailable or exceeds 1 MiB limit"), true);
        return false;
    }
    QFile f(fi.canonicalFilePath());
    if (!f.open(QIODevice::ReadOnly)) {
        setBanner(QStringLiteral("Unable to read received text note"), true);
        return false;
    }
    const QString content = QString::fromUtf8(f.readAll());
    f.close();
    if (auto* cb = QGuiApplication::clipboard()) {
        cb->setText(content);
        setBanner(QStringLiteral("Copied received text note to clipboard"), false);
        return true;
    }
    return false;
}

void AppController::removeSelectedFile(int index) {
    if (index >= 0 && index < m_selectedPaths.size()) {
        const QString removed = m_selectedPaths.takeAt(index);
        if (m_stagedTextNotePaths.remove(removed))
            QFile::remove(removed);
        recomputeSelectedSize();
    }
}

void AppController::clearSelectedFiles() {
    for (const QString& p : std::as_const(m_stagedTextNotePaths))
        QFile::remove(p);
    m_stagedTextNotePaths.clear();
    m_selectedPaths.clear();
    recomputeSelectedSize();
}

void AppController::recomputeSelectedSize() {
    m_selectedMeta.clear();
    m_selectedTotalBytes = 0;
    for (const QString& p : std::as_const(m_selectedPaths)) {
        const QFileInfo fi(p);
        const bool isStagedNote = m_stagedTextNotePaths.contains(p);
        QVariantMap m;
        m[QStringLiteral("path")] = p;
        m[QStringLiteral("name")] = fi.fileName();
        m[QStringLiteral("isDir")] = fi.isDir();
        m[QStringLiteral("isTextNote")] = isStagedNote;
        qint64 sz = fi.isDir() ? 0 : fi.size();
        if (fi.isDir()) {
            QList<SafeFileCandidate> files;
            qint64 dirTotal = 0;
            if (SafeFs::collectLocalSelection({p}, &files, &dirTotal))
                sz = dirTotal;
            m[QStringLiteral("subCount")] = files.size();
        }
        m[QStringLiteral("sizeBytes")] = sz;
        m[QStringLiteral("sizeText")] = formatBytes(sz);
        if (isStagedNote) {
            m[QStringLiteral("ext")] = fi.fileName().startsWith(QLatin1String("ZenDrop-Clipboard"))
                ? QStringLiteral("clip")
                : QStringLiteral("text");
        } else {
            m[QStringLiteral("ext")] = fi.isDir() ? QStringLiteral("folder") : fi.suffix().toLower();
        }
        m_selectedMeta.append(m);
        m_selectedTotalBytes += sz;
    }
    emit selectionChanged();
}

void AppController::toggleRecipientSelection(const QString& deviceId) {
    if (deviceId.isEmpty()) return;
    if (m_selectedRecipientIds.contains(deviceId))
        m_selectedRecipientIds.removeAll(deviceId);
    else
        m_selectedRecipientIds.append(deviceId);
    emit recipientsChanged();
}

void AppController::clearRecipientSelection() {
    if (!m_selectedRecipientIds.isEmpty()) {
        m_selectedRecipientIds.clear();
        emit recipientsChanged();
    }
}

void AppController::sendSelectedFiles() {
    if (!m_selectedRecipientIds.isEmpty() &&
        (m_selectedRecipientIds.size() > 1 || !m_hasActiveSession || m_activeSession.state != QLatin1String("connected"))) {
        sendToSelectedRecipients();
        return;
    }
    if (!m_hasActiveSession || m_activeSession.state != QLatin1String("connected")) {
        setBanner(QStringLiteral("Select one or more nearby devices to connect and send"), true);
        return;
    }
    if (m_selectedPaths.isEmpty()) {
        setBanner(QStringLiteral("Add at least one file, folder, or text snippet first"), true);
        return;
    }
    const bool allTextNotes = !m_selectedPaths.isEmpty() && m_stagedTextNotePaths.size() == m_selectedPaths.size();
    QString err;
    const QString tid = m_engine->sendFiles(m_activeSessionId, m_selectedPaths, &err, allTextNotes);
    if (tid.isEmpty()) {
        setBanner(err.isEmpty() ? QStringLiteral("Failed to prepare file transfer") : err, true);
        return;
    }
    setBanner(QStringLiteral("Streaming to %1 over TLS 1.3").arg(m_activeSession.peerDisplayName), false);
    emit navigateToTab(2);
}

void AppController::sendToSelectedRecipients() {
    if (!m_config->settings().zendropEnabled) {
        setBanner(QStringLiteral("Turn on ZenDrop first to share with nearby devices"), true);
        return;
    }
    if (m_selectedPaths.isEmpty()) {
        setBanner(QStringLiteral("Add at least one file, folder, or text snippet first"), true);
        return;
    }
    if (m_selectedRecipientIds.isEmpty()) {
        sendSelectedFiles();
        return;
    }

    const bool allTextNotes = !m_selectedPaths.isEmpty() && m_stagedTextNotePaths.size() == m_selectedPaths.size();
    int pCount = 0;
    qint64 pBytes = 0;
    QStringList pNames;
    collectStagedPreview(&pCount, &pBytes, &pNames);

    int dispatchedImmediate = 0;
    int connectingPeers = 0;
    for (const QString& peerId : std::as_const(m_selectedRecipientIds)) {
        QString liveSid;
        if (m_engine->findConnectedSessionForPeer(peerId, &liveSid)) {
            QString err;
            if (!m_engine->sendFiles(liveSid, m_selectedPaths, &err, allTextNotes).isEmpty())
                ++dispatchedImmediate;
            continue;
        }
        DiscoveredPeer p;
        if (!m_discovery->findPeer(peerId, &p) || !p.compatible)
            continue;
        const QString sid = m_engine->connectToPeer(p.host, p.port, p.deviceId, {}, {}, pCount, pBytes, pNames);
        if (!sid.isEmpty()) {
            m_multiSendSessionPaths.insert(sid, m_selectedPaths);
            m_multiSendSessionIsText.insert(sid, allTextNotes);
            ++connectingPeers;
        }
    }

    if (dispatchedImmediate == 0 && connectingPeers == 0) {
        setBanner(QStringLiteral("Selected nearby recipients are no longer reachable"), true);
        return;
    }
    setBanner(QStringLiteral("Dispatched to %1 recipient(s) (%2 streaming/queued, %3 awaiting recipient approval)")
                  .arg(dispatchedImmediate + connectingPeers)
                  .arg(dispatchedImmediate)
                  .arg(connectingPeers),
              false);
    if (dispatchedImmediate > 0)
        emit navigateToTab(2);
}

void AppController::requestFilesFromPeer(const QString& note) {
    if (!m_hasActiveSession || m_activeSession.state != QLatin1String("connected"))
        return;
    m_engine->requestFilesFromPeer(m_activeSessionId, note);
    setBanner(QStringLiteral("File request sent to %1").arg(m_activeSession.peerDisplayName), false);
}

void AppController::acceptTransferOffer(const QString& transferId, const QString& conflictPolicy) {
    m_engine->acceptTransfer(transferId, conflictPolicy);
}

void AppController::declineTransferOffer(const QString& transferId) {
    m_engine->declineTransfer(transferId);
}

bool AppController::pauseTransfer(const QString& transferId) {
    bool ok = false;
    if (transferId.startsWith(QLatin1String("rm-"))) {
        ok = m_wormhole && m_wormhole->pauseTransfer();
    } else {
        ok = m_engine->pauseTransfer(transferId);
    }
    if (ok) {
        emit transfersChanged();
        emit remoteChanged();
        syncTrayState();
    }
    return ok;
}

bool AppController::resumeTransfer(const QString& transferId) {
    bool ok = false;
    if (transferId.startsWith(QLatin1String("rm-"))) {
        ok = m_wormhole && m_wormhole->resumeTransfer();
    } else {
        ok = m_engine->resumeTransfer(transferId);
    }
    if (ok) {
        emit transfersChanged();
        emit remoteChanged();
        syncTrayState();
    }
    return ok;
}

void AppController::cancelTransfer(const QString& transferId) {
    if (transferId.startsWith(QLatin1String("rm-"))) {
        cancelRemoteSession();
        return;
    }
    m_engine->cancelTransfer(transferId);
}

void AppController::retryTransfer(const QString& transferId) {
    if (transferId.startsWith(QLatin1String("rm-"))) {
        // Magic Wormhole PAKE codes are strictly single-use: re-stage original files and issue a fresh one-time code!
        HistoryEntry h;
        QStringList paths;
        if (m_wormhole && m_wormhole->sessionId() == transferId && !m_wormhole->sourcePaths().isEmpty()) {
            paths = m_wormhole->sourcePaths();
        } else if (m_config->findHistoryById(transferId, &h) && h.direction == QLatin1String("send")) {
            paths = h.sourcePaths;
        }
        if (paths.isEmpty()) {
            setBanner(QStringLiteral("Original files are unavailable to generate a new remote code"), true);
            return;
        }
        m_selectedPaths.clear();
        addLocalPaths(paths);
        resetRemoteState();
        createRemoteInvitation();
        setBanner(QStringLiteral("Generated a fresh one-time Remote code (single-use Wormhole codes cannot be reused)"), false);
        emit navigateToTab(5);
        return;
    }

    QString err;
    const QString res = m_engine->retryTransfer(transferId, &err);
    if (res.isEmpty()) {
        setBanner(err.isEmpty() ? QStringLiteral("Unable to retry transfer") : err, true);
        return;
    }
    setBanner(QStringLiteral("Retrying encrypted nearby transfer (resuming verified partial data if present)"), false);
    emit transfersChanged();
}

bool AppController::promoteQueuedTransfer(const QString& transferId) {
    const bool ok = m_engine->promoteQueuedTransfer(transferId);
    if (ok) emit transfersChanged();
    return ok;
}

void AppController::clearFinishedTransfers() {
    m_engine->clearFinishedTransfers();
    emit transfersChanged();
}

bool AppController::renameTrustedPeer(const QString& deviceId, const QString& customAlias) {
    if (!m_config->renameTrustedPeer(deviceId, customAlias)) {
        setBanner(QStringLiteral("Unable to rename trusted device"), true);
        return false;
    }
    TrustedPeer updated;
    if (m_config->findTrustedById(deviceId, &updated) &&
        m_hasActiveSession && m_activeSession.peerDeviceId == deviceId) {
        m_activeSession.peerDisplayName = updated.effectiveName();
        emit sessionChanged();
    }
    syncTrustToDiscovery();
    emit trustedChanged();
    setBanner(customAlias.trimmed().isEmpty()
                  ? QStringLiteral("Reset trusted device name to advertised hostname")
                  : QStringLiteral("Renamed trusted device to \"%1\"").arg(customAlias.trimmed().left(48)),
              false);
    return true;
}

void AppController::revokeTrustedPeer(const QString& deviceId) {
    if (m_config->revokeTrustedPeer(deviceId)) {
        syncTrustToDiscovery();
        emit trustedChanged();
        setBanner(QStringLiteral("Removed trusted device"), false);
    }
}

void AppController::setTrustedAutoAccept(const QString& deviceId, bool autoAccept) {
    TrustedPeer p;
    if (m_config->findTrustedById(deviceId, &p)) {
        p.autoAcceptTransfers = autoAccept;
        m_config->upsertTrustedPeer(p);
        emit trustedChanged();
    }
}

void AppController::removeHistoryItem(const QString& transferId) {
    m_config->removeHistoryEntry(transferId);
    emit historyChanged();
}

void AppController::clearHistory() {
    m_config->clearHistory();
    emit historyChanged();
}

void AppController::openReceivedFolder() {
    const QString dir = m_config->settings().receiveDir;
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void AppController::openLocalPath(const QString& path) {
    if (path.isEmpty())
        return;
    const QFileInfo fi(path);
    if (!fi.exists())
        return;
    // Security rule (CWE-78 / CWE-59): NEVER follow symlinks or launch active/executable/archive formats!
    if (!isSafePassivePreviewFile(fi)) {
        setBanner(QStringLiteral("Opened containing folder — ZenDrop never executes received files or symlinks"), false);
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absolutePath()));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.canonicalFilePath()));
}

void AppController::openContainingFolder(const QString& path) {
    if (path.isEmpty()) {
        openReceivedFolder();
        return;
    }
    const QFileInfo fi(path);
    if (!fi.exists() || fi.isSymLink()) {
        openReceivedFolder();
        return;
    }
    const QString folder = fi.isDir() ? fi.canonicalFilePath() : fi.absolutePath();
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void AppController::clearBanner() {
    if (!m_bannerMessage.isEmpty()) {
        m_bannerMessage.clear();
        m_bannerIsError = false;
        emit bannerChanged();
    }
}

void AppController::previewFluidWave(int mode, int freezeAtMs) {
    if (m_overlay && !m_overlay->hasQmlEngine() && m_uiLoader)
        m_uiLoader();
    if (!m_overlay) return;
    m_overlay->showPreviewWave(mode, freezeAtMs);
}

void AppController::previewSound(const QString& kind) {
    const QString k = kind.trimmed().toLower();
    SoundEvent ev = SoundEvent::ConnectionRequest;
    if (k == QLatin1String("accepted") || k == QLatin1String("connected"))
        ev = SoundEvent::ConnectionAccepted;
    else if (k == QLatin1String("completed") || k == QLatin1String("complete"))
        ev = SoundEvent::TransferCompleted;
    else if (k == QLatin1String("failed") || k == QLatin1String("declined") || k == QLatin1String("cancelled"))
        ev = SoundEvent::TransferFailed;
    SoundEngine::instance().play(ev, m_config->settings(), m_env, /*forcePreview=*/true);
}

void AppController::playFallbackSound(int eventCode) {
    // Skip fallback audio when visual overlay was suppressed specifically due to incoming spam rate-limiting
    if (m_overlay && m_overlay->lastMetrics().suppressed &&
        m_overlay->lastMetrics().suppressReason == QLatin1String("Incoming overlay rate-limited")) {
        return;
    }
    SoundEngine::instance().play(static_cast<SoundEvent>(eventCode), m_config->settings(), m_env);
}

void AppController::dismissActiveOverlay() {
    if (m_hasPendingRequest) {
        declineIncomingRequest(m_pendingRequest.sessionId);
    } else if (m_overlay) {
        m_overlay->dismissActive(true);
    }
}

bool AppController::thunarInstalled() const {
    return FileManagerAdapter::isInstalled(QStringLiteral("thunar"));
}

QVariantList AppController::fileManagersList() const {
    return FileManagerAdapter::toVariantList(FileManagerAdapter::listAll());
}

bool AppController::installThunarIntegration() {
    return installFileManagerIntegration(QStringLiteral("thunar"));
}

bool AppController::uninstallThunarIntegration() {
    return uninstallFileManagerIntegration(QStringLiteral("thunar"));
}

bool AppController::installFileManagerIntegration(const QString& fmId) {
    QString err;
    const bool ok = FileManagerAdapter::install(fmId, &err);
    emit settingsChanged();
    setBanner(ok ? QStringLiteral("Enabled 'Share with ZenDrop' for %1").arg(fmId)
                 : (err.isEmpty() ? QStringLiteral("Failed to enable file manager integration") : err),
              !ok);
    return ok;
}

bool AppController::uninstallFileManagerIntegration(const QString& fmId) {
    QString err;
    const bool ok = FileManagerAdapter::uninstall(fmId, &err);
    emit settingsChanged();
    setBanner(ok ? QStringLiteral("Removed 'Share with ZenDrop' from %1").arg(fmId)
                 : (err.isEmpty() ? QStringLiteral("Failed to remove file manager integration") : err),
              !ok);
    return ok;
}

int AppController::installDetectedFileManagers() {
    QStringList installedIds;
    QString err;
    const int count = FileManagerAdapter::installDetected(&installedIds, &err);
    emit settingsChanged();
    if (count > 0) {
        setBanner(QStringLiteral("Enabled 'Share with ZenDrop' across %1 detected file manager(s): %2")
                      .arg(count)
                      .arg(installedIds.join(QStringLiteral(", "))),
                  false);
    } else {
        setBanner(err.isEmpty() ? QStringLiteral("No supported file managers detected on this system") : err, !err.isEmpty());
    }
    return count;
}

QString AppController::formatBytes(qint64 bytes) const {
    if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
    double v = static_cast<double>(bytes);
    const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    int u = 0;
    while (v >= 1024.0 && u < 4) {
        v /= 1024.0;
        ++u;
    }
    return QStringLiteral("%1 %2").arg(v, 0, 'f', 1).arg(QLatin1String(units[u]));
}

void AppController::sendDesktopNotification(const QString& title, const QString& body) {
    if (!m_config->settings().zendropEnabled)
        return;
    if (m_config->settings().respectDnd &&
        EnvironmentDetector::isDoNotDisturbActive(m_env.desktopEnvironment, m_env.caelestiaDetected)) {
        return;
    }
    const bool redactForLock = EnvironmentDetector::isSessionLockedOrUnknown();
    const QString safeTitle = redactForLock ? QStringLiteral("ZenDrop activity") : title;
    const QString safeBody = redactForLock
        ? QStringLiteral("Open ZenDrop in your unlocked desktop session to view transfer details.")
        : body;

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("/org/freedesktop/Notifications"),
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("Notify"));
        msg << QStringLiteral("ZenDrop")
            << static_cast<uint>(0)
            << QStringLiteral("io.github.zendrop.ZenDrop")
            << safeTitle
            << safeBody
            << QStringList()
            << QVariantMap()
            << 5000;
        bus.asyncCall(msg);
    }
}

void AppController::sendInteractiveRequestNotification(const QString& sessionId,
                                                       const QString& title,
                                                       const QString& body) {
    if (!m_config->settings().zendropEnabled)
        return;
    if (m_config->settings().respectDnd &&
        EnvironmentDetector::isDoNotDisturbActive(m_env.desktopEnvironment, m_env.caelestiaDetected)) {
        return;
    }
    const bool redactForLock = EnvironmentDetector::isSessionLockedOrUnknown();
    const QString safeTitle = redactForLock ? QStringLiteral("ZenDrop incoming request") : title;
    const QString safeBody = redactForLock
        ? QStringLiteral("Open ZenDrop in your unlocked session to verify sender identity and approve.")
        : body;

    // Never attach interactive Accept buttons while the screen is locked or lock state is indeterminate
    QStringList actions;
    if (!redactForLock && m_env.notificationActionsSupported && !sessionId.isEmpty()) {
        actions << QStringLiteral("accept") << QStringLiteral("Accept")
                << QStringLiteral("decline") << QStringLiteral("Decline");
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;

    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.Notifications"),
        QStringLiteral("/org/freedesktop/Notifications"),
        QStringLiteral("org.freedesktop.Notifications"),
        QStringLiteral("Notify"));
    msg << QStringLiteral("ZenDrop")
        << static_cast<uint>(0)
        << QStringLiteral("io.github.zendrop.ZenDrop")
        << safeTitle
        << safeBody
        << actions
        << QVariantMap()
        << 12000;
    QDBusPendingCall call = bus.asyncCall(msg);
    if (!actions.isEmpty()) {
        auto* watcher = new QDBusPendingCallWatcher(call, this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, sessionId](QDBusPendingCallWatcher* w) {
            QDBusPendingReply<uint> reply = *w;
            if (reply.isValid() && reply.value() > 0) {
                if (m_activeNotifSessions.size() >= 32)
                    m_activeNotifSessions.clear();
                m_activeNotifSessions.insert(reply.value(), sessionId);
            }
            w->deleteLater();
        });
    }
}

void AppController::onNotificationActionInvoked(uint notifId, const QString& actionKey) {
    const QString sid = m_activeNotifSessions.take(notifId);
    if (sid.isEmpty() || EnvironmentDetector::isSessionLocked())
        return;
    if (actionKey == QLatin1String("accept")) {
        acceptIncomingRequest(sid, false);
    } else if (actionKey == QLatin1String("decline")) {
        declineIncomingRequest(sid);
    }
}

void AppController::syncTrustToDiscovery() {
    QHash<QString, bool> tmap;
    QHash<QString, QString> amap;
    for (const auto& tp : m_config->listTrustedPeers()) {
        tmap.insert(tp.deviceId, true);
        if (!tp.customAlias.trimmed().isEmpty())
            amap.insert(tp.deviceId, tp.customAlias.trimmed());
    }
    m_discovery->markTrustedState(tmap, amap);
}

void AppController::setBanner(const QString& msg, bool isError) {
    m_bannerMessage = msg;
    m_bannerIsError = isError;
    emit bannerChanged();
}

void AppController::copyToClipboard(const QString& text) {
    if (text.isEmpty()) return;
    if (auto* cb = QGuiApplication::clipboard()) {
        cb->setText(text);
        setBanner(QStringLiteral("Copied invitation code to clipboard"), false);
    }
}

WormholeEngine* AppController::ensureWormholeEngine() {
    if (m_wormhole)
        return m_wormhole.get();

    m_wormhole = std::make_unique<WormholeEngine>(m_config, this);

    connect(m_wormhole.get(), &WormholeEngine::stateChanged, this, [this]() {
        if (m_wormhole && m_wormhole->state() == WormholeEngine::State::InvitationReady) {
            if (!m_remoteCountdownTimer.isActive())
                m_remoteCountdownTimer.start();
        } else {
            m_remoteCountdownTimer.stop();
        }
        emit remoteChanged();
        emit transfersChanged();
        syncTrayState();
    });

    connect(m_wormhole.get(), &WormholeEngine::progressUpdated, this, [this](qint64, qint64, double) {
        emit remoteChanged();
        emit transfersChanged();
        syncTrayState();
    });

    // PROTOCOL EVENT 1A (SENDER): Peer entered valid code & passed mutual SPAKE2 PAKE authentication!
    connect(m_wormhole.get(), &WormholeEngine::senderPeerAuthenticated, this,
            [this](const QString& sid, const QString& peerName, const QString& verifierCode,
                   int fileCount, qint64 totalBytes, const QStringList& previewNames) {
        const bool canUseExternalOverlay = (m_env.visualTier == QLatin1String("TIER_A") || m_env.visualTier == QLatin1String("TIER_B")) &&
                                           m_config->settings().animationsEnabled;
        if (canUseExternalOverlay && m_overlay && !m_overlay->hasQmlEngine() && m_uiLoader)
            m_uiLoader();

        bool shown = false;
        if (m_overlay) {
            shown = m_overlay->showSenderPendingApproval(
                sid,
                peerName,
                QStringLiteral("Waiting for approval"),
                verifierCode,
                fileCount,
                formatBytes(totalBytes),
                previewNames,
                QStringLiteral("Waiting for recipient approval"),
                /*withWave=*/true);
            if (shown) ++m_remoteOverlayCount;
        }
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::ConnectionRequest));
            sendDesktopNotification(
                QStringLiteral("Authenticated with ") + peerName,
                QStringLiteral("Waiting for recipient approval · Code %1").arg(verifierCode));
        }
        setBanner(QStringLiteral("Authenticated with %1 · Waiting for recipient acceptance").arg(peerName), false);
        emit remoteChanged();
    });

    // PROTOCOL EVENT 1B (RECEIVER): Valid code + SPAKE2 PAKE + incoming offer authenticated!
    connect(m_wormhole.get(), &WormholeEngine::receiverOfferAuthenticated, this,
            [this](const RemoteOfferInfo& offer) {
        m_pendingRequest = PeerSessionInfo{};
        m_pendingRequest.sessionId = offer.sessionId;
        m_pendingRequest.peerDisplayName = offer.senderName;
        m_pendingRequest.sasCode = offer.verifierCode;
        m_pendingRequest.trusted = false;
        m_pendingRequest.qrVerified = true;
        m_pendingRequest.previewFileCount = offer.fileCount;
        m_pendingRequest.previewTotalBytes = offer.uncompressedBytes;
        m_pendingRequest.previewFileNames = offer.previewFileNames;
        m_hasPendingRequest = true;
        m_pendingRequestIsRemote = true;
        m_pendingRequestOverlayShown = false;

        const bool canUseExternalOverlay = (m_env.visualTier == QLatin1String("TIER_A") || m_env.visualTier == QLatin1String("TIER_B")) &&
                                           m_config->settings().animationsEnabled;
        if (canUseExternalOverlay && m_overlay && !m_overlay->hasQmlEngine() && m_uiLoader)
            m_uiLoader();

        const QString szText = formatBytes(offer.uncompressedBytes);
        const QString desc = QStringLiteral("Incoming remote transfer");
        bool shown = false;
        if (m_overlay) {
            shown = m_overlay->showIncomingRequest(
                offer.sessionId,
                offer.senderName,
                QString(),
                QStringLiteral("Remote · PAKE"),
                offer.verifierCode,
                true,
                offer.fileCount,
                szText,
                offer.previewFileNames,
                desc,
                false,
                true);
            if (shown) ++m_remoteOverlayCount;
        }
        m_pendingRequestOverlayShown = shown;
        emit pendingRequestChanged();
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::ConnectionRequest));
            sendInteractiveRequestNotification(
                offer.sessionId,
                QStringLiteral("Remote transfer from ") + offer.senderName,
                QStringLiteral("%1 file(s) (%2) · Code %3").arg(offer.fileCount).arg(szText, offer.verifierCode));
            if (!EnvironmentDetector::isSessionLocked())
                showMainWindow();
        }
        emit remoteChanged();
    });

    // PROTOCOL EVENT 2 (BOTH ENDPOINTS): Recipient accepted AND authenticated Transit channel ("go\n") is live!
    connect(m_wormhole.get(), &WormholeEngine::connectionConfirmed, this,
            [this](const QString& /*sid*/, const QString& peerName, const QString& transportMode) {
        const QString sub = QStringLiteral("Encrypted %1 connection established").arg(transportMode);
        bool shown = false;
        if (m_overlay && m_overlay->hasQmlEngine()) {
            shown = m_overlay->showConnectionConfirmed(peerName, sub);
            if (shown) ++m_remoteOverlayCount;
        }
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::ConnectionAccepted));
            sendDesktopNotification(QStringLiteral("Connected to ") + peerName, sub);
        }
        setBanner(QStringLiteral("Connected to %1 via %2 — streaming encrypted files").arg(peerName, transportMode), false);
        emit remoteChanged();
    });

    connect(m_wormhole.get(), &WormholeEngine::transferSucceeded, this,
            [this](const QString& sid, bool wasSender, const QString& peerName,
                   const QString& summary, int fileCount, qint64 totalBytes,
                   const QString& sha256Hex, const QString& savedPath, const QString& transportMode) {
        const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
        HistoryEntry h;
        h.transferId = sid;
        h.direction = wasSender ? QStringLiteral("send") : QStringLiteral("receive");
        h.transport = QStringLiteral("remote");
        h.routeMode = transportMode.isEmpty() ? QStringLiteral("Encrypted Relay") : transportMode;
        h.peerId = QStringLiteral("wormhole");
        h.peerName = peerName.isEmpty() ? QStringLiteral("Remote Peer") : peerName;
        h.fileSummary = fileCount > 1 ? QStringLiteral("%1 (%2 files)").arg(summary).arg(fileCount) : summary;
        h.fileCount = fileCount;
        h.totalBytes = totalBytes;
        h.transferredBytes = totalBytes;
        h.status = QStringLiteral("completed");
        h.verified = !sha256Hex.isEmpty();
        h.isTextNote = m_wormhole ? m_wormhole->isTextNote() : false;
        h.sha256 = sha256Hex;
        h.destPath = savedPath;
        if (wasSender && m_wormhole)
            h.sourcePaths = m_wormhole->sourcePaths();
        h.createdAt = nowSec;
        h.finishedAt = nowSec;
        m_config->recordHistory(h);

        emit historyChanged();
        emit transfersChanged();
        const QString verb = wasSender ? QStringLiteral("Sent") : QStringLiteral("Received");
        const QString fileWord = fileCount == 1 ? QStringLiteral("file") : QStringLiteral("files");
        const QString toastSub = QStringLiteral("%1 %2 %3, %4  ·  Verified with SHA-256")
            .arg(verb)
            .arg(fileCount)
            .arg(fileWord, formatBytes(totalBytes));
        setBanner(toastSub, false);
        bool shown = false;
        if (m_overlay && m_overlay->hasQmlEngine())
            shown = m_overlay->showStatusToast(QStringLiteral("completed"), QStringLiteral("Transfer complete"), toastSub);
        if (!shown) {
            playFallbackSound(static_cast<int>(SoundEvent::TransferCompleted));
            sendDesktopNotification(QStringLiteral("ZenDrop remote transfer complete"), toastSub);
        }
    });

    connect(m_wormhole.get(), &WormholeEngine::sessionEnded, this,
            [this](WormholeEngine::State termState, const QString& reason) {
        m_remoteCountdownTimer.stop();
        if (m_hasPendingRequest && m_pendingRequestIsRemote) {
            m_hasPendingRequest = false;
            m_pendingRequestIsRemote = false;
            emit pendingRequestChanged();
        }
        // Record cancelled, failed, declined, or expired remote transfers in SQLite history
        if (termState != WormholeEngine::State::Completed && m_wormhole && !m_wormhole->sessionId().isEmpty()) {
            const RemoteOfferInfo ro = m_wormhole->currentOffer();
            if (!ro.primaryName.isEmpty() || !m_wormhole->peerDisplayName().isEmpty()) {
                const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
                HistoryEntry h;
                h.transferId = m_wormhole->sessionId();
                h.direction = m_wormhole->isSender() ? QStringLiteral("send") : QStringLiteral("receive");
                h.transport = QStringLiteral("remote");
                h.routeMode = m_wormhole->transportMode().isEmpty() ? QStringLiteral("Magic Wormhole PAKE") : m_wormhole->transportMode();
                h.peerId = QStringLiteral("wormhole");
                h.peerName = m_wormhole->peerDisplayName().isEmpty() ? QStringLiteral("Remote Peer") : m_wormhole->peerDisplayName();
                h.fileSummary = ro.primaryName.isEmpty() ? QStringLiteral("Remote invitation") : ro.primaryName;
                h.fileCount = qMax(1, ro.fileCount);
                h.totalBytes = ro.uncompressedBytes;
                h.transferredBytes = m_wormhole->bytesTransferred();
                if (termState == WormholeEngine::State::Declined)
                    h.status = QStringLiteral("rejected");
                else if (termState == WormholeEngine::State::Cancelled)
                    h.status = QStringLiteral("cancelled");
                else
                    h.status = QStringLiteral("failed");
                h.verified = false;
                h.isTextNote = m_wormhole->isTextNote();
                if (m_wormhole->isSender())
                    h.sourcePaths = m_wormhole->sourcePaths();
                h.errorMessage = reason;
                h.createdAt = nowSec;
                h.finishedAt = nowSec;
                m_config->recordHistory(h);
                emit historyChanged();
            }
        }
        // IMPORTANT (Section 2 & 3): Never play confirmation animation on Decline, Expire, Cancel, or Failure!
        // Retract any active panel and present a card-only top-center status toast (0 water ripples).
        if (termState != WormholeEngine::State::Completed) {
            QString tMode;
            QString tTitle;
            QString tSub;
            if (termState == WormholeEngine::State::Declined) {
                tMode = QStringLiteral("declined");
                tTitle = QStringLiteral("Transfer declined");
                tSub = reason.isEmpty() ? QStringLiteral("Recipient declined the transfer request") : reason;
            } else if (termState == WormholeEngine::State::Cancelled) {
                tMode = QStringLiteral("cancelled");
                tTitle = QStringLiteral("Transfer cancelled");
                tSub = QStringLiteral("Transfer stopped before completion");
            } else if (termState == WormholeEngine::State::Expired) {
                tMode = QStringLiteral("failed");
                tTitle = QStringLiteral("Invitation expired");
                tSub = reason.isEmpty() ? QStringLiteral("One-time invitation code expired") : reason;
            } else if (termState == WormholeEngine::State::Failed) {
                tMode = QStringLiteral("failed");
                tTitle = QStringLiteral("Connection failed");
                tSub = reason.isEmpty() ? QStringLiteral("Unable to complete remote connection") : reason;
            }

            bool shown = false;
            if (!tMode.isEmpty() && m_overlay && m_overlay->hasQmlEngine()) {
                shown = m_overlay->showStatusToast(tMode, tTitle, tSub);
            } else if (m_overlay && m_overlay->isActive()) {
                m_overlay->dismissActive(true);
            }
            if (!shown && !tTitle.isEmpty()) {
                playFallbackSound(static_cast<int>(SoundEvent::TransferFailed));
                sendDesktopNotification(tTitle, tSub);
            }

            const bool isErr = (termState == WormholeEngine::State::Failed || termState == WormholeEngine::State::Expired);
            setBanner(reason, isErr);
        }
        emit remoteChanged();
        emit transfersChanged();
        syncTrayState();
    });

    emit remoteChanged();
    return m_wormhole.get();
}

QVariantMap AppController::remoteStateMap() const {
    QVariantMap m;
    if (!m_wormhole) {
        m[QStringLiteral("loaded")] = false;
        m[QStringLiteral("state")] = QStringLiteral("idle");
        m[QStringLiteral("active")] = false;
        m[QStringLiteral("isSender")] = false;
        m[QStringLiteral("code")] = QString();
        m[QStringLiteral("expirySec")] = 0;
        m[QStringLiteral("verifierCode")] = QString();
        m[QStringLiteral("transportMode")] = QString();
        m[QStringLiteral("peerName")] = QString();
        m[QStringLiteral("statusDetail")] = QStringLiteral("Remote backend unloaded (0 background sockets).");
        m[QStringLiteral("lastError")] = QString();
        m[QStringLiteral("progress")] = 0.0;
        m[QStringLiteral("transferredText")] = QStringLiteral("0 B");
        m[QStringLiteral("totalText")] = QStringLiteral("0 B");
        m[QStringLiteral("speedText")] = QString();
        m[QStringLiteral("overlayEvents")] = m_remoteOverlayCount;
        return m;
    }

    const qint64 done = m_wormhole->bytesTransferred();
    const qint64 tot = m_wormhole->bytesTotal();
    const double spd = m_wormhole->speedBytesPerSec();
    const double pct = tot > 0 ? qBound(0.0, static_cast<double>(done) / static_cast<double>(tot), 1.0)
                               : (m_wormhole->state() == WormholeEngine::State::Completed ? 1.0 : 0.0);

    m[QStringLiteral("loaded")] = true;
    m[QStringLiteral("state")] = m_wormhole->stateString();
    m[QStringLiteral("active")] = m_wormhole->isActive();
    m[QStringLiteral("paused")] = m_wormhole->isPaused();
    m[QStringLiteral("isSender")] = m_wormhole->isSender();
    m[QStringLiteral("sessionId")] = m_wormhole->sessionId();
    m[QStringLiteral("code")] = m_wormhole->invitationCode();
    m[QStringLiteral("expirySec")] = m_wormhole->expiryRemainingSec();
    m[QStringLiteral("verifierCode")] = m_wormhole->verifierCode();
    m[QStringLiteral("transportMode")] = m_wormhole->transportMode();
    m[QStringLiteral("peerName")] = m_wormhole->peerDisplayName();
    m[QStringLiteral("statusDetail")] = m_wormhole->statusDetail();
    m[QStringLiteral("lastError")] = m_wormhole->lastError();
    m[QStringLiteral("progress")] = pct;
    m[QStringLiteral("transferredText")] = formatBytes(done);
    m[QStringLiteral("totalText")] = formatBytes(tot);
    m[QStringLiteral("speedText")] = m_wormhole->isPaused()
        ? QStringLiteral("Paused")
        : (spd > 0 ? (formatBytes(static_cast<qint64>(spd)) + QStringLiteral("/s")) : QString());
    m[QStringLiteral("overlayEvents")] = m_remoteOverlayCount;

    const RemoteOfferInfo ro = m_wormhole->currentOffer();
    m[QStringLiteral("offerName")] = ro.primaryName;
    m[QStringLiteral("offerCount")] = ro.fileCount;
    m[QStringLiteral("offerSizeText")] = formatBytes(ro.uncompressedBytes);
    m[QStringLiteral("offerFiles")] = ro.previewFileNames;
    m[QStringLiteral("offerHasConflict")] = !ro.primaryName.isEmpty() &&
        SafeFs::hasDestinationConflict(m_config->settings().receiveDir, {ro.primaryName});
    return m;
}

void AppController::createRemoteInvitation() {
    if (!m_config->settings().zendropEnabled) {
        setBanner(QStringLiteral("Turn on ZenDrop first to create a remote invitation."), true);
        return;
    }
    if (m_selectedPaths.isEmpty()) {
        setBanner(QStringLiteral("Choose at least one file, folder, or text snippet before generating an invitation code."), true);
        return;
    }
    const bool allTextNotes = !m_selectedPaths.isEmpty() && m_stagedTextNotePaths.size() == m_selectedPaths.size();
    QString err;
    WormholeEngine* wh = ensureWormholeEngine();
    if (!wh->startSendInvitation(m_selectedPaths, &err, allTextNotes)) {
        setBanner(err.isEmpty() ? QStringLiteral("Unable to create remote invitation") : err, true);
    }
}

void AppController::joinRemoteCode(const QString& code) {
    if (!m_config->settings().zendropEnabled) {
        setBanner(QStringLiteral("Turn on ZenDrop first to connect with a remote code."), true);
        return;
    }
    QString err;
    WormholeEngine* wh = ensureWormholeEngine();
    if (!wh->startReceiveWithCode(code, &err)) {
        setBanner(err.isEmpty() ? QStringLiteral("Unable to join remote code") : err, true);
    }
}

void AppController::cancelRemoteSession() {
    if (!m_wormhole) return;
    if (m_overlay && m_overlay->isActive())
        m_overlay->dismissActive(true);
    m_wormhole->cancelActiveSession();
}

void AppController::resetRemoteState() {
    if (!m_wormhole) return;
    m_wormhole->releaseAllResources();
    m_wormhole.reset();
    m_remoteCountdownTimer.stop();
    emit remoteChanged();
}

QJsonObject AppController::liveStatusJson() const {
    const AppSettings s = m_config->settings();
    QJsonObject o;
    o[QStringLiteral("ok")] = true;
    o[QStringLiteral("running")] = true;
    o[QStringLiteral("version")] = version();
    o[QStringLiteral("zendropEnabled")] = s.zendropEnabled;
    o[QStringLiteral("allowIncomingRequests")] = s.allowIncomingRequests;
    o[QStringLiteral("deviceId")] = deviceId();
    o[QStringLiteral("deviceName")] = s.deviceName;
    o[QStringLiteral("listenPort")] = listenPort();
    o[QStringLiteral("localAddress")] = localAddress();
    o[QStringLiteral("discoverable")] = s.zendropEnabled && s.discoverable && !s.hiddenTrustedOnly;
    o[QStringLiteral("peersDiscovered")] = s.zendropEnabled ? m_discovery->peers().size() : 0;
    o[QStringLiteral("activeSessions")] = m_engine->activeSessions().size();
    o[QStringLiteral("activeTransfers")] = m_engine->activeTransfers().size();
    o[QStringLiteral("remoteBackendLoaded")] = (m_wormhole != nullptr);
    o[QStringLiteral("remoteState")] = m_wormhole ? m_wormhole->stateString() : QStringLiteral("unloaded");
    o[QStringLiteral("remoteCode")] = m_wormhole ? m_wormhole->invitationCode() : QString();
    o[QStringLiteral("remoteOverlayEvents")] = m_remoteOverlayCount;
    o[QStringLiteral("desktopEnvironment")] = m_env.desktopEnvironment;
    o[QStringLiteral("desktopId")] = m_env.desktopId;
    o[QStringLiteral("compositor")] = m_env.compositor;
    o[QStringLiteral("visualTier")] = m_env.visualTier;
    o[QStringLiteral("overlayMode")] = m_env.overlayMode;
    o[QStringLiteral("trayAvailable")] = trayAvailable();
    o[QStringLiteral("uiLoaded")] = (m_mainWindow != nullptr);
    o[QStringLiteral("browsingActive")] = m_discovery->isBrowsing();
    return o;
}

QJsonArray AppController::liveTransfersJson() const {
    QJsonArray arr;
    for (const QVariant& v : transfersList()) {
        arr.append(QJsonObject::fromVariantMap(v.toMap()));
    }
    return arr;
}

} // namespace zendrop
