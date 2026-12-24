#pragma once

#include <QObject>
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

class IOverlayHost : public QObject {
    Q_OBJECT
public:
    explicit IOverlayHost(QObject* parent = nullptr) : QObject(parent) {}
    ~IOverlayHost() override = default;

    virtual bool hasQmlEngine() const = 0;

    virtual bool showIncomingRequest(const QString& sessionId,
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
                                     bool isRemote = false) = 0;

    virtual bool showSenderPendingApproval(const QString& sessionId,
                                           const QString& peerName,
                                           const QString& authStatusText,
                                           const QString& verifierCode,
                                           int fileCount,
                                           const QString& totalSizeText,
                                           const QStringList& filePreviewNames,
                                           const QString& description,
                                           bool withWave = true) = 0;

    virtual bool showConnectionConfirmed(const QString& peerName, const QString& channelSubtitle = {}) = 0;
    virtual bool showTransferComplete(const QString& summary, bool withWave = true) = 0;
    virtual bool showStatusToast(const QString& stateKind, const QString& title, const QString& subtitle) = 0;
    virtual bool showPreviewWave(int mode, int freezeAtMs = -1) = 0;
    virtual void dismissActive(bool gracefulFade = true) = 0;

    virtual bool isActive() const = 0;
    virtual OverlayMetrics lastMetrics() const = 0;

signals:
    void requestAccepted(const QString& sessionId, bool trustPeer);
    void requestDeclined(const QString& sessionId);
    void pendingRequestCancelled(const QString& sessionId);
    void overlayFinished(const OverlayMetrics& metrics);
    void fallbackNoticeNeeded(const QString& title, const QString& body);
};

} // namespace zendrop
