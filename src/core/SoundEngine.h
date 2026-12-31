#pragma once

#include "Config.h"
#include "Environment.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QString>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>

namespace zendrop {

enum class SoundEvent : int {
    ConnectionRequest = 0,  // A  · 01_velvet_meniscus.wav       (584 Hz single droplet + hollow cavity)
    ConnectionAccepted = 1, // B3 · B3_octave_halo_merge.wav     (584 Hz + 1,168 Hz 2:1 octave shimmer)
    TransferCompleted = 2,  // C3 · C3_octave_cushion_close.wav  (584 Hz -> 292 Hz 1:2 plush cushion)
    TransferFailed = 3      // D  · C4_triple_capillary_rest.wav (720 -> 584 -> 480 Hz 3-drop step-down)
};

class SoundEngine {
public:
    static SoundEngine& instance();

    SoundEngine(const SoundEngine&) = delete;
    SoundEngine& operator=(const SoundEngine&) = delete;

    // Event-scoped non-blocking playback (<0.15 ms on GUI/render thread).
    // Returns true if playback passed all privacy/DND/mute/anti-overlap gates and was queued.
    bool play(SoundEvent event,
              const AppSettings& cfg,
              const RuntimeEnvironment& env,
              bool forcePreview = false);

    // Cancels any active playback slice within <15 ms without blocking the caller thread.
    void cancelActive();

    // Cancels and joins any active playback worker cleanly before process/plugin teardown.
    void shutdown();

    // Validates that all 4 embedded 48 kHz 16-bit Mono LPCM WAV assets are intact (<100 KiB each).
    static bool verifyEmbeddedAssets(QString* errorOut = nullptr);
    static QString resourcePathFor(SoundEvent event);

    // Deterministic telemetry & test hooks (zero speaker noise during automated CTest runs)
    uint64_t playedCount() const { return m_playedCount.load(); }
    uint64_t suppressedCount() const { return m_suppressedCount.load(); }
    SoundEvent lastPlayedEvent() const { return static_cast<SoundEvent>(m_lastEvent.load()); }
    QString lastSuppressReason() const;

    void resetCountersForTesting();
    // -1 = query real system PipeWire/PulseAudio sink mute on worker thread; 0 = force unmuted; 1 = force muted
    void setSimulatedSystemMuteForTesting(int muteState) { m_simMuteState.store(muteState); }

private:
    struct PendingJob {
        bool valid = false;
        QByteArray pcmLe;
        uint64_t token = 0;
        bool checkLiveSinkMute = false;
    };

    SoundEngine();
    ~SoundEngine();

    void workerLoop();
    void playPcmSliceLoop(const QByteArray& pcmLe, uint64_t token);
    bool isSystemOutputMuted() const;
    void recordSuppressed(const QString& reason);

    mutable std::mutex m_mutex;
    mutable std::mutex m_reasonMutex;
    QString m_lastSuppressReason;
    QElapsedTimer m_cooldownClock;
    bool m_hasPlayedOnce = false;

    PendingJob m_pendingJob;
    bool m_workerRunning = false;
    bool m_shuttingDown = false;

    std::atomic<uint64_t> m_cancelToken{0};
    std::atomic<uint64_t> m_playedCount{0};
    std::atomic<uint64_t> m_suppressedCount{0};
    std::atomic<int> m_lastEvent{0};
    std::atomic<int> m_simMuteState{-1};

    std::thread m_worker;
};

} // namespace zendrop
