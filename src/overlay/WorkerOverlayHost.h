#pragma once

#include "../core/Config.h"
#include "../core/Environment.h"
#include "IOverlayHost.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>

namespace zendrop {

// Lightweight event-driven overlay proxy:
// - When Main.qml is loaded in-process, delegates directly to the in-process OverlayController.
// - When running as a headless/tray background receiver (~20 MiB PSS), spawns a short-lived
//   `zendrop --overlay-worker` child process on demand and lets it exit immediately after
//   the floating panel retracts, returning 100% of GPU/Mesa/LLVM/QML pages to the OS.
class WorkerOverlayHost : public IOverlayHost {
    Q_OBJECT
public:
    WorkerOverlayHost(ConfigStore* config,
                      const RuntimeEnvironment& env,
                      QObject* parent = nullptr);
    ~WorkerOverlayHost() override;

    void setInProcessDelegate(IOverlayHost* delegate);
    IOverlayHost* inProcessDelegate() const { return m_delegate; }

    bool hasQmlEngine() const override { return true; }

    bool showIncomingRequest(const QString& sessionId,
                             const QString& senderName,
                             const QString& shortFingerprint,
                             const QString& authStatusText,
                             const QString& sasCode,
                             bool verified,
                             int fileCount,
                             const QString& totalSizeText,
                             const QStringList& filePreviewNames,
                             const QString& description,
                             bool allowTrustPin = true,
                             bool isRemote = false) override;

    bool showSenderPendingApproval(const QString& sessionId,
                                   const QString& peerName,
                                   const QString& authStatusText,
                                   const QString& verifierCode,
                                   int fileCount,
                                   const QString& totalSizeText,
                                   const QStringList& filePreviewNames,
                                   const QString& description,
                                   bool withWave = true) override;

    bool showConnectionConfirmed(const QString& peerName, const QString& channelSubtitle = {}) override;
    bool showTransferComplete(const QString& summary, bool withWave = true) override;
    bool showStatusToast(const QString& stateKind, const QString& title, const QString& subtitle) override;
    bool showPreviewWave(int mode, int freezeAtMs = -1) override;
    void dismissActive(bool gracefulFade = true) override;

    bool isActive() const override;
    OverlayMetrics lastMetrics() const override;

private:
    bool checkGateAllowsOverlay(bool isIncomingRequest, QString* reasonOut);
    bool sendWorkerCommand(const QJsonObject& cmd);
    void ensureWorkerStarted();
    void onWorkerStdout();

    ConfigStore* m_config = nullptr;
    RuntimeEnvironment m_env;
    QPointer<IOverlayHost> m_delegate;

    QProcess* m_worker = nullptr;
    QByteArray m_stdoutBuf;
    bool m_workerActive = false;
    bool m_hasShownOnce = false;
    QElapsedTimer m_rateClock;
    OverlayMetrics m_lastMetrics;
};

} // namespace zendrop
