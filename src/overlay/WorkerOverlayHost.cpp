#include "WorkerOverlayHost.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>

namespace zendrop {

WorkerOverlayHost::WorkerOverlayHost(ConfigStore* config,
                                     const RuntimeEnvironment& env,
                                     QObject* parent)
    : IOverlayHost(parent), m_config(config), m_env(env) {}

WorkerOverlayHost::~WorkerOverlayHost() {
    if (m_worker) {
        m_worker->disconnect(this);
        m_worker->terminate();
        if (!m_worker->waitForFinished(250))
            m_worker->kill();
        delete m_worker;
        m_worker = nullptr;
    }
}

void WorkerOverlayHost::setInProcessDelegate(IOverlayHost* delegate) {
    if (m_delegate == delegate)
        return;
    if (m_delegate) {
        m_delegate->disconnect(this);
    }
    m_delegate = delegate;
    if (m_delegate) {
        connect(m_delegate, &IOverlayHost::requestAccepted, this, &IOverlayHost::requestAccepted);
        connect(m_delegate, &IOverlayHost::requestDeclined, this, &IOverlayHost::requestDeclined);
        connect(m_delegate, &IOverlayHost::pendingRequestCancelled, this, &IOverlayHost::pendingRequestCancelled);
        connect(m_delegate, &IOverlayHost::fallbackNoticeNeeded, this, &IOverlayHost::fallbackNoticeNeeded);
        connect(m_delegate, &IOverlayHost::overlayFinished, this, [this](const OverlayMetrics& m) {
            m_lastMetrics = m;
            emit overlayFinished(m);
        });
    }
}

bool WorkerOverlayHost::checkGateAllowsOverlay(bool isIncomingRequest, QString* reasonOut) {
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
    if (cfg.respectDnd && EnvironmentDetector::isDoNotDisturbActive(m_env.desktopId, m_env.caelestiaDetected)) {
        if (reasonOut) *reasonOut = QStringLiteral("Do Not Disturb active");
        return false;
    }
    if (cfg.respectFullscreen && EnvironmentDetector::isFullscreenActive(m_env.displayServer, m_env.desktopId)) {
        if (reasonOut) *reasonOut = QStringLiteral("Fullscreen application active");
        return false;
    }
    if (isIncomingRequest && m_hasShownOnce && m_rateClock.elapsed() < 2500) {
        if (reasonOut) *reasonOut = QStringLiteral("Incoming overlay rate-limited");
        return false;
    }
    // Tier C (uncomposited X11 or Wayland compositor without zwlr_layer_shell_v1, e.g. GNOME Mutter):
    // fall back cleanly to native desktop notifications + accessible ZenDrop acceptance dialog without spawning worker!
    if (m_env.visualTier == QLatin1String("TIER_C") || m_env.visualTier == QLatin1String("HEADLESS") ||
        (m_env.displayServer == QLatin1String("x11") && !EnvironmentDetector::isX11Composited())) {
        if (reasonOut) *reasonOut = QStringLiteral("Tier C universal notification & dialog fallback");
        return false;
    }
    return true;
}

void WorkerOverlayHost::ensureWorkerStarted() {
    if (m_worker && m_worker->state() != QProcess::NotRunning)
        return;
    if (m_worker) {
        m_worker->disconnect(this);
        m_worker->deleteLater();
        m_worker = nullptr;
    }
    m_stdoutBuf.clear();
    m_worker = new QProcess(this);
    m_worker->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_worker, &QProcess::readyReadStandardOutput, this, &WorkerOverlayHost::onWorkerStdout);
    connect(m_worker, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this](int, QProcess::ExitStatus) {
        onWorkerStdout();
        m_workerActive = false;
        if (m_worker) {
            m_worker->deleteLater();
            m_worker = nullptr;
        }
    });
    m_worker->start(QCoreApplication::applicationFilePath(), {QStringLiteral("--overlay-worker")});
}

bool WorkerOverlayHost::sendWorkerCommand(const QJsonObject& cmd) {
    ensureWorkerStarted();
    if (!m_worker)
        return false;
    QByteArray line = QJsonDocument(cmd).toJson(QJsonDocument::Compact);
    line.append('\n');
    m_workerActive = true;
    return m_worker->write(line) == line.size();
}

void WorkerOverlayHost::onWorkerStdout() {
    if (!m_worker)
        return;
    m_stdoutBuf.append(m_worker->readAllStandardOutput());
    while (true) {
        const int nl = m_stdoutBuf.indexOf('\n');
        if (nl < 0)
            break;
        const QByteArray line = m_stdoutBuf.left(nl).trimmed();
        m_stdoutBuf.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject())
            continue;
        const QJsonObject o = doc.object();
        const QString ev = o.value(QStringLiteral("ev")).toString();
        if (ev == QLatin1String("accepted")) {
            emit requestAccepted(o.value(QStringLiteral("sessionId")).toString(),
                                 o.value(QStringLiteral("trustPeer")).toBool(false));
        } else if (ev == QLatin1String("declined")) {
            emit requestDeclined(o.value(QStringLiteral("sessionId")).toString());
        } else if (ev == QLatin1String("cancelled")) {
            emit pendingRequestCancelled(o.value(QStringLiteral("sessionId")).toString());
        } else if (ev == QLatin1String("fallbackNotice")) {
            emit fallbackNoticeNeeded(o.value(QStringLiteral("title")).toString(),
                                      o.value(QStringLiteral("body")).toString());
        } else if (ev == QLatin1String("finished")) {
            OverlayMetrics m;
            m.frameCount = o.value(QStringLiteral("frames")).toInt();
            m.droppedFrames = o.value(QStringLiteral("droppedFrames")).toInt();
            m.droppedFramePct = o.value(QStringLiteral("droppedFramePct")).toDouble();
            m.displayRefreshHz = o.value(QStringLiteral("refreshHz")).toDouble();
            m.avgFps = o.value(QStringLiteral("avgFps")).toDouble();
            m.medianFrameMs = o.value(QStringLiteral("medianFrameMs")).toDouble();
            m.p95FrameMs = o.value(QStringLiteral("p95FrameMs")).toDouble();
            m.p99FrameMs = o.value(QStringLiteral("p99FrameMs")).toDouble();
            m.maxFrameMs = o.value(QStringLiteral("maxFrameMs")).toDouble();
            m.captureMs = o.value(QStringLiteral("captureMs")).toDouble();
            m.firstFrameLatencyMs = o.value(QStringLiteral("firstFrameLatencyMs")).toDouble();
            m.cpuSyncMedianMs = o.value(QStringLiteral("cpuSyncMedianMs")).toDouble();
            m.gpuRenderMedianMs = o.value(QStringLiteral("gpuRenderMedianMs")).toDouble();
            m.waveDurationMs = o.value(QStringLiteral("waveDurationMs")).toDouble();
            m.durationMs = o.value(QStringLiteral("durationMs")).toDouble();
            m.presetUsed = o.value(QStringLiteral("preset")).toString();
            m.adapterUsed = o.value(QStringLiteral("adapter")).toString();
            m.blurMode = o.value(QStringLiteral("blurMode")).toString();
            m.coalescedEvents = o.value(QStringLiteral("coalesced")).toInt();
            m.suppressed = o.value(QStringLiteral("suppressed")).toBool();
            m.suppressReason = o.value(QStringLiteral("suppressReason")).toString();
            m_lastMetrics = m;
            m_workerActive = false;
            emit overlayFinished(m);
        }
    }
}

bool WorkerOverlayHost::showIncomingRequest(const QString& sessionId,
                                            const QString& senderName,
                                            const QString& shortFingerprint,
                                            const QString& authStatusText,
                                            const QString& sasCode,
                                            bool verified,
                                            int fileCount,
                                            const QString& totalSizeText,
                                            const QStringList& filePreviewNames,
                                            const QString& description,
                                            bool allowTrustPin,
                                            bool isRemote) {
    if (m_delegate) {
        return m_delegate->showIncomingRequest(sessionId, senderName, shortFingerprint, authStatusText,
                                               sasCode, verified, fileCount, totalSizeText,
                                               filePreviewNames, description, allowTrustPin, isRemote);
    }
    QString suppress;
    const bool applySpamRateLimit = !sessionId.startsWith(QLatin1String("offer:"));
    if (!checkGateAllowsOverlay(applySpamRateLimit, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        return false;
    }
    m_rateClock.start();
    m_hasShownOnce = true;

    QJsonArray filesArr;
    for (const QString& f : filePreviewNames) filesArr.append(f);
    return sendWorkerCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("incoming")},
        {QStringLiteral("sessionId"), sessionId},
        {QStringLiteral("senderName"), senderName},
        {QStringLiteral("shortFingerprint"), shortFingerprint},
        {QStringLiteral("authStatusText"), authStatusText},
        {QStringLiteral("sasCode"), sasCode},
        {QStringLiteral("verified"), verified},
        {QStringLiteral("fileCount"), fileCount},
        {QStringLiteral("totalSizeText"), totalSizeText},
        {QStringLiteral("filePreviewNames"), filesArr},
        {QStringLiteral("description"), description},
        {QStringLiteral("allowTrustPin"), allowTrustPin},
        {QStringLiteral("isRemote"), isRemote}
    });
}

bool WorkerOverlayHost::showSenderPendingApproval(const QString& sessionId,
                                                  const QString& peerName,
                                                  const QString& authStatusText,
                                                  const QString& verifierCode,
                                                  int fileCount,
                                                  const QString& totalSizeText,
                                                  const QStringList& filePreviewNames,
                                                  const QString& description,
                                                  bool withWave) {
    if (m_delegate) {
        return m_delegate->showSenderPendingApproval(sessionId, peerName, authStatusText, verifierCode,
                                                     fileCount, totalSizeText, filePreviewNames,
                                                     description, withWave);
    }
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        return false;
    }
    QJsonArray filesArr;
    for (const QString& f : filePreviewNames) filesArr.append(f);
    return sendWorkerCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("sender_pending")},
        {QStringLiteral("sessionId"), sessionId},
        {QStringLiteral("peerName"), peerName},
        {QStringLiteral("authStatusText"), authStatusText},
        {QStringLiteral("verifierCode"), verifierCode},
        {QStringLiteral("fileCount"), fileCount},
        {QStringLiteral("totalSizeText"), totalSizeText},
        {QStringLiteral("filePreviewNames"), filesArr},
        {QStringLiteral("description"), description},
        {QStringLiteral("withWave"), withWave}
    });
}

bool WorkerOverlayHost::showConnectionConfirmed(const QString& peerName, const QString& channelSubtitle) {
    if (m_delegate)
        return m_delegate->showConnectionConfirmed(peerName, channelSubtitle);
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        return false;
    }
    return sendWorkerCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("confirmed")},
        {QStringLiteral("peerName"), peerName},
        {QStringLiteral("channelSubtitle"), channelSubtitle}
    });
}

bool WorkerOverlayHost::showTransferComplete(const QString& summary, bool withWave) {
    if (m_delegate)
        return m_delegate->showTransferComplete(summary, withWave);
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        return false;
    }
    return sendWorkerCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("completed")},
        {QStringLiteral("summary"), summary},
        {QStringLiteral("withWave"), withWave}
    });
}

bool WorkerOverlayHost::showStatusToast(const QString& stateKind, const QString& title, const QString& subtitle) {
    if (m_delegate)
        return m_delegate->showStatusToast(stateKind, title, subtitle);
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        return false;
    }
    return sendWorkerCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("toast")},
        {QStringLiteral("stateKind"), stateKind},
        {QStringLiteral("title"), title},
        {QStringLiteral("subtitle"), subtitle}
    });
}

bool WorkerOverlayHost::showPreviewWave(int mode, int freezeAtMs) {
    if (m_delegate)
        return m_delegate->showPreviewWave(mode, freezeAtMs);
    QString suppress;
    if (!checkGateAllowsOverlay(false, &suppress)) {
        m_lastMetrics = OverlayMetrics{};
        m_lastMetrics.suppressed = true;
        m_lastMetrics.suppressReason = suppress;
        m_lastMetrics.blurMode = QStringLiteral("none");
        emit overlayFinished(m_lastMetrics);
        return false;
    }
    return sendWorkerCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("preview")},
        {QStringLiteral("mode"), mode},
        {QStringLiteral("freezeAtMs"), freezeAtMs}
    });
}

void WorkerOverlayHost::dismissActive(bool gracefulFade) {
    if (m_delegate) {
        m_delegate->dismissActive(gracefulFade);
        return;
    }
    if (m_worker && m_worker->state() != QProcess::NotRunning) {
        sendWorkerCommand(QJsonObject{
            {QStringLiteral("cmd"), QStringLiteral("dismiss")},
            {QStringLiteral("graceful"), gracefulFade}
        });
    }
}

bool WorkerOverlayHost::isActive() const {
    if (m_delegate)
        return m_delegate->isActive();
    return m_workerActive && m_worker && m_worker->state() != QProcess::NotRunning;
}

OverlayMetrics WorkerOverlayHost::lastMetrics() const {
    if (m_delegate)
        return m_delegate->lastMetrics();
    return m_lastMetrics;
}

} // namespace zendrop
