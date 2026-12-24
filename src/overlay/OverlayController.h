#pragma once

#include "../core/Config.h"
#include "../core/Environment.h"
#include "CaelestiaThemeAdapter.h"
#include "ScreenSnapshot.h"

#include <QColor>
#include <QElapsedTimer>
#include <QList>
#include <QLocalSocket>
#include <QObject>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QString>
#include <QStringList>

namespace zendrop {

struct OverlayMetrics {
    int frameCount = 0;
    int droppedFrames = 0;
    double droppedFramePct = 0.0;
    double displayRefreshHz = 0.0;
    double avgFps = 0.0;
    double medianFrameMs = 0.0;
    double p95FrameMs = 0.0;
    double p99FrameMs = 0.0;
    double maxFrameMs = 0.0;
    double captureMs = 0.0;
    double firstFrameLatencyMs = 0.0;
    double cpuSyncMedianMs = 0.0;
    double gpuRenderMedianMs = 0.0;
    double waveDurationMs = 0.0;
    double durationMs = 0.0;
    QString presetUsed;
    QString adapterUsed;
    QString blurMode; // wayland-zwlr-screencopy-v1-refraction | x11-root-grab-refraction | meniscus-fallback | reduced-motion | none
    int coalescedEvents = 0;
    bool suppressed = false;
    QString suppressReason;
};

class OverlayController : public QObject {
    Q_OBJECT
public:
    OverlayController(QQmlEngine* engine,
                      ConfigStore* config,
                      CaelestiaThemeAdapter* caelestia,
                      const RuntimeEnvironment& env,
                      QObject* parent = nullptr);
    ~OverlayController() override;

    void attachQmlEngine(QQmlEngine* engine);
    bool hasQmlEngine() const { return m_engine != nullptr; }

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
                             bool isRemote = false);
    bool showSenderPendingApproval(const QString& sessionId,
                                   const QString& peerName,
                                   const QString& authStatusText,
                                   const QString& verifierCode,
                                   int fileCount,
                                   const QString& totalSizeText,
                                   const QStringList& filePreviewNames,
                                   const QString& description,
                                   bool withWave = true);
    bool showConnectionConfirmed(const QString& peerName, const QString& channelSubtitle = {});
    bool showTransferComplete(const QString& summary, bool withWave = true);
    bool showStatusToast(const QString& stateKind, const QString& title, const QString& subtitle);
    bool showPreviewWave(int mode, int freezeAtMs = -1);
    void dismissActive(bool gracefulFade = true);

    bool isActive() const { return !m_waveWindows.isEmpty() || m_cardWindow != nullptr; }
    OverlayMetrics lastMetrics() const { return m_lastMetrics; }

signals:
    void requestAccepted(const QString& sessionId, bool trustPeer);
    void requestDeclined(const QString& sessionId);
    void pendingRequestCancelled(const QString& sessionId);
    void overlayFinished(const OverlayMetrics& metrics);
    void fallbackNoticeNeeded(const QString& title, const QString& body);

private slots:
    void onOverlayWaveCompleted();
    void onCardFinished();

private:
    struct QueuedWaveSpec {
        bool valid = false;
        int mode = 0;
        QString stateKind;
        QString sessionId;
        QString title;
        QString subtitle;
        QString shortFingerprint;
        QString authStatusText;
        QString sasCode;
        bool verified = false;
        int fileCount = 0;
        QString totalSizeText;
        QStringList filePreviewNames;
        bool interactive = false;
        bool senderPending = false;
        bool allowTrustPin = true;
        bool cardOnly = false;
        int freezeAtMs = -1;
    };

    bool checkGateAllowsOverlay(bool isIncomingRequest, QString* reasonOut);
    bool enqueueOrLaunchWave(const QueuedWaveSpec& spec);
    bool launchWaveOverlayNow(const QueuedWaveSpec& spec);
    QList<QScreen*> targetScreens() const;
    void startWindowChangeSafetyWatch();
    void stopWindowChangeSafetyWatch();
    void destroyWaveWindowsNow();
    void destroyAllWindowsNow();

    QQmlEngine* m_engine = nullptr;
    ConfigStore* m_config = nullptr;
    CaelestiaThemeAdapter* m_caelestia = nullptr;
    ScreenSnapshotProvider* m_snapshotProvider = nullptr; // Owned by m_engine
    RuntimeEnvironment m_env;

    QList<QQuickWindow*> m_waveWindows;
    QQuickWindow* m_cardWindow = nullptr;
    QLocalSocket* m_hyprEventSocket = nullptr;
    QByteArray m_hyprEventBuf;
    int m_snapshotEpoch = 0;
    int m_activeMode = -1;
    bool m_wavePhaseActive = false;
    bool m_firstFrameRecorded = false;
    double m_recordedWaveMs = 0.0;
    double m_activeCaptureMs = 0.0;
    double m_activeFirstFrameMs = 0.0;
    double m_activeRefreshHz = 60.0;
    QString m_activePresetName;
    QString m_activeAdapterName;
    QString m_activeBlurMode;
    QList<double> m_frameTimes;
    QList<double> m_cpuSyncTimes;
    QList<double> m_gpuRenderTimes;
    QElapsedTimer m_frameClock;
    QElapsedTimer m_cpuSyncClock;
    QElapsedTimer m_gpuRenderClock;
    QElapsedTimer m_totalClock;
    QElapsedTimer m_rateClock;
    bool m_hasShownOnce = false;
    int m_coalescedCount = 0;
    QueuedWaveSpec m_queuedSpec;
    OverlayMetrics m_lastMetrics;
};

} // namespace zendrop
