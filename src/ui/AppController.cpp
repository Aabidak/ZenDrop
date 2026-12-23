#include "AppController.h"
#include "QrSvg.h"

#include <QAction>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QMenu>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>
#include <QWindow>

namespace zendrop {

AppController::AppController(Identity* identity,
                             ConfigStore* config,
                             DiscoveryService* discovery,
                             TransferEngine* engine,
                             CaelestiaThemeAdapter* caelestia,
                             OverlayController* overlay,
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
    connect(m_discovery, &DiscoveryService::peersChanged, this, &AppController::peersChanged);

    connect(m_engine, &TransferEngine::incomingConnectionRequest, this, [this](const PeerSessionInfo& s) {
        m_pendingRequest = s;
        m_hasPendingRequest = true;
        emit pendingRequestChanged();

        const QString desc = s.trusted
            ? QStringLiteral("Verified trusted device wants to connect and share files.")
            : QStringLiteral("Unverified nearby device wants to connect. Confirm code: %1").arg(s.sasCode);

        if (m_overlay) {
            m_overlay->showIncomingRequest(s.sessionId, s.peerDisplayName, s.peerAvatarId, s.sasCode, s.trusted || s.qrVerified, desc);
        } else {
            sendDesktopNotification(QStringLiteral("ZenDrop request from ") + s.peerDisplayName, desc);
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
        setBanner(QStringLiteral("Connected securely to %1 (TLS 1.3 · %2)").arg(s.peerDisplayName, s.sasCode), false);
        if (m_overlay)
            m_overlay->showConnectionConfirmed(s.peerDisplayName);
        emit navigateToTab(1);
    });

    connect(m_engine, &TransferEngine::connectionRejected, this, [this](const QString& sid, const QString& peerName, const QString& reason) {
        if (m_hasPendingRequest && m_pendingRequest.sessionId == sid) {
            m_hasPendingRequest = false;
            emit pendingRequestChanged();
        }
        if (m_hasActiveSession && m_activeSessionId == sid) {
            m_hasActiveSession = false;
            m_activeSessionId.clear();
            emit sessionChanged();
        }
        if (m_overlay)
            m_overlay->dismissActive(true);
        setBanner(QStringLiteral("Connection with %1 %2").arg(peerName.isEmpty() ? QStringLiteral("peer") : peerName, reason.toLower()), false);
    });

    connect(m_engine, &TransferEngine::connectionFailed, this, [this](const QString& sid, const QString& reason) {
        if (m_hasPendingRequest && m_pendingRequest.sessionId == sid) {
            m_hasPendingRequest = false;
            emit pendingRequestChanged();
        }
        if (m_hasActiveSession && m_activeSessionId == sid) {
            m_hasActiveSession = false;
            m_activeSessionId.clear();
            emit sessionChanged();
        }
        if (m_overlay)
            m_overlay->dismissActive(true);
        setBanner(reason, true);
    });

    connect(m_engine, &TransferEngine::sessionDisconnected, this, [this](const QString& sid, const QString& peerName) {
        if (m_hasActiveSession && m_activeSessionId == sid) {
            m_hasActiveSession = false;
            m_activeSessionId.clear();
            emit sessionChanged();
        }
        setBanner(QStringLiteral("Disconnected from %1").arg(peerName), false);
    });

    connect(m_engine, &TransferEngine::incomingTransferOffer, this, [this](const TransferState& ts) {
        m_pendingOffer = ts;
        m_hasPendingOffer = true;
        emit pendingOfferChanged();
        emit transfersChanged();
        sendDesktopNotification(
            QStringLiteral("Incoming files from ") + ts.peerName,
            QStringLiteral("%1 file(s) · %2").arg(ts.files.size()).arg(formatBytes(ts.totalBytes)));
    });

    connect(m_engine, &TransferEngine::transferUpdated, this, [this](const TransferState& ts) {
        if (m_hasPendingOffer && m_pendingOffer.transferId == ts.transferId && ts.status != QLatin1String("offered")) {
            m_hasPendingOffer = false;
            emit pendingOfferChanged();
        }
        emit transfersChanged();
        if (ts.status == QLatin1String("cancelled") || ts.status == QLatin1String("rejected"))
            emit historyChanged();
    });

    connect(m_engine, &TransferEngine::transferCompleted, this, [this](const TransferState& ts) {
        if (m_hasPendingOffer && m_pendingOffer.transferId == ts.transferId) {
            m_hasPendingOffer = false;
            emit pendingOfferChanged();
        }
        emit transfersChanged();
        emit historyChanged();
        const QString msg = QStringLiteral("%1 %2 file(s) (%3) — SHA-256 verified")
            .arg(ts.direction == QLatin1String("receive") ? QStringLiteral("Received") : QStringLiteral("Sent"))
            .arg(ts.files.size())
            .arg(formatBytes(ts.totalBytes));
        setBanner(msg, false);
        if (m_overlay)
            m_overlay->showTransferComplete(msg);
        sendDesktopNotification(QStringLiteral("ZenDrop transfer complete"), msg);
    });

    connect(m_engine, &TransferEngine::transferFailed, this, [this](const TransferState& ts) {
        if (m_hasPendingOffer && m_pendingOffer.transferId == ts.transferId) {
            m_hasPendingOffer = false;
            emit pendingOfferChanged();
        }
        emit transfersChanged();
        emit historyChanged();
        setBanner(QStringLiteral("Transfer failed: ") + ts.errorMessage, true);
    });

    connect(m_engine, &TransferEngine::peerRequestedFiles, this, [this](const QString& /*sid*/, const QString& peerName, const QString& note) {
        const QString msg = note.isEmpty()
            ? QStringLiteral("%1 asked you to choose files to share.").arg(peerName)
            : QStringLiteral("%1 requested files: \"%2\"").arg(peerName, note);
        setBanner(msg, false);
        sendDesktopNotification(QStringLiteral("File request from ") + peerName, msg);
        emit navigateToTab(1);
    });

    if (m_overlay) {
        connect(m_overlay, &OverlayController::requestAccepted, this, &AppController::acceptIncomingRequest);
        connect(m_overlay, &OverlayController::requestDeclined, this, &AppController::declineIncomingRequest);
        connect(m_overlay, &OverlayController::fallbackNoticeNeeded, this, &AppController::sendDesktopNotification);
    }

    syncTrustToDiscovery();
}

void AppController::setupTray(QWindow* mainWindow) {
    if (!QSystemTrayIcon::isSystemTrayAvailable() || m_tray)
        return;
    m_tray = new QSystemTrayIcon(QIcon(QStringLiteral(":/icons/zendrop.svg")), this);
    m_tray->setToolTip(QStringLiteral("ZenDrop — Nearby File Sharing"));

    auto* menu = new QMenu();
    QAction* openAct = menu->addAction(QStringLiteral("Open ZenDrop"));
    QAction* recvAct = menu->addAction(QStringLiteral("Open Received Folder"));
    menu->addSeparator();
    QAction* quitAct = menu->addAction(QStringLiteral("Quit ZenDrop"));

    connect(openAct, &QAction::triggered, this, [this, mainWindow]() {
        if (mainWindow) {
            mainWindow->show();
            mainWindow->raise();
            mainWindow->requestActivate();
        }
        emit requestShowWindow();
    });
    connect(recvAct, &QAction::triggered, this, &AppController::openReceivedFolder);
    connect(quitAct, &QAction::triggered, qApp, &QCoreApplication::quit);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this, mainWindow](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger && mainWindow) {
            mainWindow->show();
            mainWindow->raise();
            mainWindow->requestActivate();
        }
    });

    m_tray->setContextMenu(menu);
    m_tray->show();
}

void AppController::preloadSharedPaths(const QStringList& paths) {
    addLocalPaths(paths);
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
    return QrSvg::encodeToSvgDataUri(pairUri(), QStringLiteral("#0f172a"), QStringLiteral("#ffffff"));
}

QVariantList AppController::peersList() const {
    QVariantList out;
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
    return m;
}

QVariantMap AppController::pendingTransferOfferMap() const {
    if (!m_hasPendingOffer) return {};
    QVariantMap m;
    m[QStringLiteral("transferId")] = m_pendingOffer.transferId;
    m[QStringLiteral("peerName")] = m_pendingOffer.peerName;
    m[QStringLiteral("fileCount")] = m_pendingOffer.files.size();
    m[QStringLiteral("totalBytes")] = m_pendingOffer.totalBytes;
    m[QStringLiteral("totalSizeText")] = formatBytes(m_pendingOffer.totalBytes);
    QStringList names;
    for (int i = 0; i < qMin(5, m_pendingOffer.files.size()); ++i)
        names.append(m_pendingOffer.files[i].relativePath);
    m[QStringLiteral("fileNames")] = names;
    return m;
}

QVariantList AppController::transfersList() const {
    QVariantList out;
    for (const auto& t : m_engine->activeTransfers()) {
        QVariantMap m;
        m[QStringLiteral("transferId")] = t.transferId;
        m[QStringLiteral("direction")] = t.direction;
        m[QStringLiteral("peerName")] = t.peerName;
        m[QStringLiteral("status")] = t.status;
        m[QStringLiteral("errorMessage")] = t.errorMessage;
        m[QStringLiteral("fileCount")] = t.files.size();
        m[QStringLiteral("fileSummary")] = t.files.isEmpty() ? QString() : (t.files.size() == 1 ? t.files.first().relativePath : QStringLiteral("%1 (+%2)").arg(t.files.first().relativePath).arg(t.files.size() - 1));
        m[QStringLiteral("totalBytes")] = t.totalBytes;
        m[QStringLiteral("transferredBytes")] = t.transferredBytes;
        m[QStringLiteral("totalSizeText")] = formatBytes(t.totalBytes);
        m[QStringLiteral("transferredSizeText")] = formatBytes(t.transferredBytes);
        const double pct = (t.totalBytes > 0) ? qBound(0.0, static_cast<double>(t.transferredBytes) / static_cast<double>(t.totalBytes), 1.0) : (t.status == QLatin1String("completed") ? 1.0 : 0.0);
        m[QStringLiteral("progress")] = pct;
        m[QStringLiteral("speedText")] = t.speedBytesPerSec > 0 ? (formatBytes(static_cast<qint64>(t.speedBytesPerSec)) + QStringLiteral("/s")) : QStringLiteral("—");
        m[QStringLiteral("etaText")] = (t.etaSeconds >= 0 && t.status == QLatin1String("active")) ? QStringLiteral("~%1s").arg(t.etaSeconds) : QStringLiteral("—");
        m[QStringLiteral("destPath")] = t.files.size() == 1 ? t.files.first().finalPath : t.primaryDestPath;
        out.append(m);
    }
    return out;
}

QVariantList AppController::historyList() const {
    QVariantList out;
    for (const auto& h : m_config->listHistory(100)) {
        QVariantMap m;
        m[QStringLiteral("transferId")] = h.transferId;
        m[QStringLiteral("direction")] = h.direction;
        m[QStringLiteral("peerName")] = h.peerName;
        m[QStringLiteral("fileSummary")] = h.fileSummary;
        m[QStringLiteral("fileCount")] = h.fileCount;
        m[QStringLiteral("totalSizeText")] = formatBytes(h.totalBytes);
        m[QStringLiteral("status")] = h.status;
        m[QStringLiteral("sha256Short")] = h.sha256.left(12);
        m[QStringLiteral("destPath")] = h.destPath;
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
        m[QStringLiteral("displayName")] = p.displayName;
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
                                       bool animationsEnabled) {
    AppSettings s = m_config->settings();
    s.deviceName = deviceName.trimmed().isEmpty() ? QStringLiteral("Linux Device") : deviceName.trimmed().left(48);
    s.avatarId = avatarId.isEmpty() ? QStringLiteral("wave") : avatarId;
    if (!receiveDir.trimmed().isEmpty())
        s.receiveDir = receiveDir.trimmed();
    s.discoverable = discoverable;
    s.animationsEnabled = animationsEnabled;
    s.onboardingCompleted = true;
    m_config->saveSettings(s);

    m_discovery->configure(m_identity->deviceId(), s.deviceName, s.avatarId, m_engine->listenPort(), s.preferredInterface);
    m_discovery->setDiscoverable(s.discoverable && !s.hiddenTrustedOnly);
    emit settingsChanged();
    emit networkChanged();
}

void AppController::setSetting(const QString& key, const QVariant& value) {
    QString err;
    if (!m_config->updateSettingFromJson(key, QJsonValue::fromVariant(value), &err)) {
        setBanner(err, true);
        return;
    }
    const AppSettings s = m_config->settings();
    m_discovery->configure(m_identity->deviceId(), s.deviceName, s.avatarId, m_engine->listenPort(), s.preferredInterface);
    m_discovery->setDiscoverable(s.discoverable && !s.hiddenTrustedOnly);
    emit settingsChanged();
    emit networkChanged();
}

void AppController::refreshDiscovery() {
    m_discovery->refreshNow();
    emit networkChanged();
    emit peersChanged();
}

void AppController::connectToDevice(const QString& deviceId) {
    DiscoveredPeer p;
    if (!m_discovery->findPeer(deviceId, &p)) {
        setBanner(QStringLiteral("Device is no longer reachable"), true);
        return;
    }
    if (!p.compatible) {
        setBanner(QStringLiteral("Incompatible ZenDrop protocol version (v%1)").arg(p.protocolVersion), true);
        return;
    }
    const QString sid = m_engine->connectToPeer(p.host, p.port, p.deviceId);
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
        setBanner(QStringLiteral("Connection request sent to %1 — awaiting approval...").arg(p.displayName), false);
    }
}

void AppController::connectManual(const QString& host, int port) {
    const QString h = host.trimmed();
    if (h.isEmpty() || port <= 0 || port > 65535) {
        setBanner(QStringLiteral("Enter a valid local IP address and port"), true);
        return;
    }
    const QString sid = m_engine->connectToPeer(h, static_cast<quint16>(port));
    if (!sid.isEmpty()) {
        m_activeSessionId = sid;
        m_activeSession = PeerSessionInfo{};
        m_activeSession.sessionId = sid;
        m_activeSession.peerDisplayName = QStringLiteral("%1:%2").arg(h).arg(port);
        m_activeSession.state = QStringLiteral("pending");
        m_activeSession.initiator = true;
        m_hasActiveSession = true;
        emit sessionChanged();
        setBanner(QStringLiteral("Connecting to %1:%2 over TLS 1.3...").arg(h).arg(port), false);
    }
}

void AppController::connectPairQr(const QString& uri) {
    const PairQrPayload qr = Protocol::decodePairQrUri(uri);
    if (!qr.valid) {
        setBanner(QStringLiteral("Invalid or incompatible ZenDrop pairing code"), true);
        return;
    }
    const QString sid = m_engine->connectToPeer(qr.host, qr.port, qr.deviceId, qr.fingerprint, qr.token);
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
        setBanner(QStringLiteral("Pairing with %1 using pinned fingerprint...").arg(qr.displayName), false);
    }
}

void AppController::acceptIncomingRequest(const QString& sessionId, bool trustPeer) {
    if (m_overlay)
        m_overlay->dismissActive(true);
    m_engine->acceptConnection(sessionId, trustPeer);
}

void AppController::declineIncomingRequest(const QString& sessionId) {
    m_engine->declineConnection(sessionId);
}

void AppController::cancelOutgoingConnection() {
    if (m_hasActiveSession && m_activeSession.state == QLatin1String("pending"))
        m_engine->cancelPendingConnection(m_activeSessionId);
}

void AppController::disconnectSession() {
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
        if (!m_selectedPaths.contains(canon))
            m_selectedPaths.append(canon);
    }
    recomputeSelectedSize();
}

void AppController::removeSelectedFile(int index) {
    if (index >= 0 && index < m_selectedPaths.size()) {
        m_selectedPaths.removeAt(index);
        recomputeSelectedSize();
    }
}

void AppController::clearSelectedFiles() {
    m_selectedPaths.clear();
    recomputeSelectedSize();
}

void AppController::recomputeSelectedSize() {
    m_selectedMeta.clear();
    m_selectedTotalBytes = 0;
    for (const QString& p : std::as_const(m_selectedPaths)) {
        const QFileInfo fi(p);
        QVariantMap m;
        m[QStringLiteral("path")] = p;
        m[QStringLiteral("name")] = fi.fileName();
        m[QStringLiteral("isDir")] = fi.isDir();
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
        m[QStringLiteral("ext")] = fi.isDir() ? QStringLiteral("folder") : fi.suffix().toLower();
        m_selectedMeta.append(m);
        m_selectedTotalBytes += sz;
    }
    emit selectionChanged();
}

void AppController::sendSelectedFiles() {
    if (!m_hasActiveSession || m_activeSession.state != QLatin1String("connected")) {
        setBanner(QStringLiteral("Connect to a nearby device first"), true);
        return;
    }
    if (m_selectedPaths.isEmpty()) {
        setBanner(QStringLiteral("Select at least one file or folder to send"), true);
        return;
    }
    QString err;
    const QString tid = m_engine->sendFiles(m_activeSessionId, m_selectedPaths, &err);
    if (tid.isEmpty()) {
        setBanner(err.isEmpty() ? QStringLiteral("Failed to prepare file transfer") : err, true);
        return;
    }
    setBanner(QStringLiteral("Transfer offered to %1 — waiting for confirmation").arg(m_activeSession.peerDisplayName), false);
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

void AppController::cancelTransfer(const QString& transferId) {
    m_engine->cancelTransfer(transferId);
}

void AppController::revokeTrustedPeer(const QString& deviceId) {
    if (m_config->revokeTrustedPeer(deviceId)) {
        syncTrustToDiscovery();
        emit trustedChanged();
        setBanner(QStringLiteral("Device trust revoked"), false);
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
    if (!path.isEmpty() && QFileInfo::exists(path))
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void AppController::clearBanner() {
    if (!m_bannerMessage.isEmpty()) {
        m_bannerMessage.clear();
        m_bannerIsError = false;
        emit bannerChanged();
    }
}

void AppController::previewFluidWave(int mode, int freezeAtMs) {
    if (!m_overlay) return;
    m_overlay->showPreviewWave(mode, freezeAtMs);
}

void AppController::dismissActiveOverlay() {
    if (m_hasPendingRequest) {
        declineIncomingRequest(m_pendingRequest.sessionId);
    } else if (m_overlay) {
        m_overlay->dismissActive(true);
    }
}

bool AppController::thunarInstalled() const {
    QFile f(QDir::homePath() + QStringLiteral("/.config/Thunar/uca.xml"));
    if (!f.open(QIODevice::ReadOnly)) return false;
    return f.readAll().contains("zendrop-send-nearby");
}

bool AppController::installThunarIntegration() {
    const QStringList candidates{
        QStringLiteral("/usr/share/zendrop/thunar/install-thunar-action.sh"),
        QDir::homePath() + QStringLiteral("/Projects/ZenDrop/assets/thunar/install-thunar-action.sh")
    };
    for (const QString& script : candidates) {
        if (QFileInfo::exists(script)) {
            const int rc = QProcess::execute(QStringLiteral("/usr/bin/bash"), {script});
            emit settingsChanged();
            setBanner(rc == 0 ? QStringLiteral("Thunar 'Send Nearby with ZenDrop' action installed") : QStringLiteral("Failed to install Thunar action"), rc != 0);
            return rc == 0;
        }
    }
    return false;
}

bool AppController::uninstallThunarIntegration() {
    const QStringList candidates{
        QStringLiteral("/usr/share/zendrop/thunar/uninstall-thunar-action.sh"),
        QDir::homePath() + QStringLiteral("/Projects/ZenDrop/assets/thunar/uninstall-thunar-action.sh")
    };
    for (const QString& script : candidates) {
        if (QFileInfo::exists(script)) {
            const int rc = QProcess::execute(QStringLiteral("/usr/bin/bash"), {script});
            emit settingsChanged();
            setBanner(rc == 0 ? QStringLiteral("Thunar action removed cleanly") : QStringLiteral("Failed to remove Thunar action"), rc != 0);
            return rc == 0;
        }
    }
    return false;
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
    if (m_config->settings().respectDnd &&
        EnvironmentDetector::isDoNotDisturbActive(m_env.desktopEnvironment, m_env.caelestiaDetected)) {
        return;
    }
    QDBusInterface notify(QStringLiteral("org.freedesktop.Notifications"),
                          QStringLiteral("/org/freedesktop/Notifications"),
                          QStringLiteral("org.freedesktop.Notifications"),
                          QDBusConnection::sessionBus());
    if (notify.isValid()) {
        notify.asyncCall(QStringLiteral("Notify"),
                         QStringLiteral("ZenDrop"),
                         static_cast<uint>(0),
                         QStringLiteral("zendrop"),
                         title,
                         body,
                         QStringList(),
                         QVariantMap(),
                         5000);
    }
}

void AppController::syncTrustToDiscovery() {
    QHash<QString, bool> tmap;
    for (const auto& tp : m_config->listTrustedPeers())
        tmap.insert(tp.deviceId, true);
    m_discovery->markTrustedState(tmap);
}

void AppController::setBanner(const QString& msg, bool isError) {
    m_bannerMessage = msg;
    m_bannerIsError = isError;
    emit bannerChanged();
}

QJsonObject AppController::liveStatusJson() const {
    QJsonObject o;
    o[QStringLiteral("ok")] = true;
    o[QStringLiteral("running")] = true;
    o[QStringLiteral("version")] = version();
    o[QStringLiteral("deviceId")] = deviceId();
    o[QStringLiteral("deviceName")] = m_config->settings().deviceName;
    o[QStringLiteral("listenPort")] = listenPort();
    o[QStringLiteral("localAddress")] = localAddress();
    o[QStringLiteral("discoverable")] = m_config->settings().discoverable;
    o[QStringLiteral("peersDiscovered")] = m_discovery->peers().size();
    o[QStringLiteral("activeSessions")] = m_engine->activeSessions().size();
    o[QStringLiteral("activeTransfers")] = m_engine->activeTransfers().size();
    o[QStringLiteral("overlayMode")] = m_env.overlayMode;
    return o;
}

} // namespace zendrop
