#include "SoundEngine.h"

#include <QFile>
#include <QProcess>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <dlfcn.h>

#if __has_include(<pulse/pulseaudio.h>)
#include <pulse/pulseaudio.h>
#define ZENDROP_HAVE_PULSE_HEADERS 1
#else
#define ZENDROP_HAVE_PULSE_HEADERS 0
#endif

static void ensureZenDropSoundResources() {
    Q_INIT_RESOURCE(zendrop_sounds);
}

namespace zendrop {

namespace {

constexpr int kExpectedSampleRate = 48000;
constexpr int kExpectedChannels = 1;
constexpr int kExpectedBitsPerSample = 16;
constexpr qint64 kMaxAssetBytes = 100 * 1024; // Strict < 100 KiB per uncompressed WAV requirement
constexpr qint64 kCooldownMs = 220;           // Anti-overlap burst suppression window
constexpr int kPaSampleS16LE = 3;             // PA_SAMPLE_S16LE (matches qToLittleEndian output on all architectures)

// Frozen ABI types for libpulse-simple.so.0 (unchanged across PulseAudio & PipeWire-Pulse)
struct AbiPaSampleSpec {
    int format;
    uint32_t rate;
    uint8_t channels;
};

struct AbiPaBufferAttr {
    uint32_t maxlength;
    uint32_t tlength;
    uint32_t prebuf;
    uint32_t minreq;
    uint32_t fragsize;
};

using FnPaSimpleNew = void* (*)(const char* server,
                                const char* name,
                                int dir,
                                const char* dev,
                                const char* stream_name,
                                const AbiPaSampleSpec* ss,
                                const void* map,
                                const AbiPaBufferAttr* attr,
                                int* error);
using FnPaSimpleWrite = int (*)(void* s, const void* data, size_t bytes, int* error);
using FnPaSimpleDrain = int (*)(void* s, int* error);
using FnPaSimpleFlush = int (*)(void* s, int* error);
using FnPaSimpleFree = void (*)(void* s);

struct PulseSimpleApi {
    void* handle = nullptr;
    FnPaSimpleNew simpleNew = nullptr;
    FnPaSimpleWrite simpleWrite = nullptr;
    FnPaSimpleDrain simpleDrain = nullptr;
    FnPaSimpleFlush simpleFlush = nullptr;
    FnPaSimpleFree simpleFree = nullptr;
    bool resolved = false;

    bool ensureLoaded() {
        if (resolved)
            return simpleNew != nullptr;
        resolved = true;
        handle = ::dlopen("libpulse-simple.so.0", RTLD_LAZY | RTLD_LOCAL);
        if (!handle)
            return false;
        simpleNew = reinterpret_cast<FnPaSimpleNew>(::dlsym(handle, "pa_simple_new"));
        simpleWrite = reinterpret_cast<FnPaSimpleWrite>(::dlsym(handle, "pa_simple_write"));
        simpleDrain = reinterpret_cast<FnPaSimpleDrain>(::dlsym(handle, "pa_simple_drain"));
        simpleFlush = reinterpret_cast<FnPaSimpleFlush>(::dlsym(handle, "pa_simple_flush"));
        simpleFree = reinterpret_cast<FnPaSimpleFree>(::dlsym(handle, "pa_simple_free"));
        if (!simpleNew || !simpleWrite || !simpleDrain || !simpleFlush || !simpleFree) {
            ::dlclose(handle);
            handle = nullptr;
            simpleNew = nullptr;
            return false;
        }
        return true;
    }
};

static PulseSimpleApi g_pulseSimple;
static std::mutex g_dlMutex;

#if ZENDROP_HAVE_PULSE_HEADERS
struct PulseCoreApi {
    void* handle = nullptr;
    bool resolved = false;
    pa_mainloop* (*mainloop_new)() = nullptr;
    pa_mainloop_api* (*mainloop_get_api)(pa_mainloop*) = nullptr;
    int (*mainloop_prepare)(pa_mainloop*, int) = nullptr;
    int (*mainloop_poll)(pa_mainloop*) = nullptr;
    int (*mainloop_dispatch)(pa_mainloop*) = nullptr;
    void (*mainloop_free)(pa_mainloop*) = nullptr;
    pa_context* (*context_new)(pa_mainloop_api*, const char*) = nullptr;
    int (*context_connect)(pa_context*, const char*, pa_context_flags_t, const pa_spawn_api*) = nullptr;
    void (*context_disconnect)(pa_context*) = nullptr;
    void (*context_unref)(pa_context*) = nullptr;
    pa_context_state_t (*context_get_state)(const pa_context*) = nullptr;
    pa_operation* (*context_get_sink_info_by_name)(pa_context*, const char*, pa_sink_info_cb_t, void*) = nullptr;
    pa_operation_state_t (*operation_get_state)(const pa_operation*) = nullptr;
    void (*operation_cancel)(pa_operation*) = nullptr;
    void (*operation_unref)(pa_operation*) = nullptr;

    bool ensureLoaded() {
        if (resolved)
            return mainloop_new != nullptr;
        resolved = true;
        handle = ::dlopen("libpulse.so.0", RTLD_LAZY | RTLD_LOCAL);
        if (!handle)
            return false;
        mainloop_new = reinterpret_cast<decltype(mainloop_new)>(::dlsym(handle, "pa_mainloop_new"));
        mainloop_get_api = reinterpret_cast<decltype(mainloop_get_api)>(::dlsym(handle, "pa_mainloop_get_api"));
        mainloop_prepare = reinterpret_cast<decltype(mainloop_prepare)>(::dlsym(handle, "pa_mainloop_prepare"));
        mainloop_poll = reinterpret_cast<decltype(mainloop_poll)>(::dlsym(handle, "pa_mainloop_poll"));
        mainloop_dispatch = reinterpret_cast<decltype(mainloop_dispatch)>(::dlsym(handle, "pa_mainloop_dispatch"));
        mainloop_free = reinterpret_cast<decltype(mainloop_free)>(::dlsym(handle, "pa_mainloop_free"));
        context_new = reinterpret_cast<decltype(context_new)>(::dlsym(handle, "pa_context_new"));
        context_connect = reinterpret_cast<decltype(context_connect)>(::dlsym(handle, "pa_context_connect"));
        context_disconnect = reinterpret_cast<decltype(context_disconnect)>(::dlsym(handle, "pa_context_disconnect"));
        context_unref = reinterpret_cast<decltype(context_unref)>(::dlsym(handle, "pa_context_unref"));
        context_get_state = reinterpret_cast<decltype(context_get_state)>(::dlsym(handle, "pa_context_get_state"));
        context_get_sink_info_by_name = reinterpret_cast<decltype(context_get_sink_info_by_name)>(
            ::dlsym(handle, "pa_context_get_sink_info_by_name"));
        operation_get_state = reinterpret_cast<decltype(operation_get_state)>(::dlsym(handle, "pa_operation_get_state"));
        operation_cancel = reinterpret_cast<decltype(operation_cancel)>(::dlsym(handle, "pa_operation_cancel"));
        operation_unref = reinterpret_cast<decltype(operation_unref)>(::dlsym(handle, "pa_operation_unref"));

        if (!mainloop_new || !mainloop_get_api || !mainloop_prepare || !mainloop_poll ||
            !mainloop_dispatch || !mainloop_free || !context_new || !context_connect ||
            !context_disconnect || !context_unref || !context_get_state ||
            !context_get_sink_info_by_name || !operation_get_state || !operation_cancel || !operation_unref) {
            ::dlclose(handle);
            handle = nullptr;
            mainloop_new = nullptr;
            return false;
        }
        return true;
    }

    bool iterateBounded(pa_mainloop* ml, int timeoutUsec) const {
        if (mainloop_prepare(ml, std::max(0, timeoutUsec)) < 0)
            return false;
        if (mainloop_poll(ml) < 0)
            return false;
        return mainloop_dispatch(ml) >= 0;
    }
};

static PulseCoreApi g_pulseCore;
#endif

struct ParsedWav {
    bool ok = false;
    QString error;
    int sampleRate = 0;
    int channels = 0;
    int bitsPerSample = 0;
    QByteArray pcmBytes;
};

ParsedWav parseEmbeddedWav(const QString& resPath) {
    ParsedWav out;
    QFile f(resPath);
    if (!f.open(QIODevice::ReadOnly)) {
        out.error = QStringLiteral("Unable to open resource ") + resPath;
        return out;
    }
    const QByteArray raw = f.readAll();
    if (raw.size() < 44 || raw.size() > kMaxAssetBytes) {
        out.error = QStringLiteral("WAV size out of bounds (<44 B or >100 KiB): ") + QString::number(raw.size());
        return out;
    }
    const auto* b = reinterpret_cast<const uchar*>(raw.constData());
    if (std::memcmp(b, "RIFF", 4) != 0 || std::memcmp(b + 8, "WAVE", 4) != 0) {
        out.error = QStringLiteral("Invalid RIFF/WAVE magic in ") + resPath;
        return out;
    }

    int offset = 12;
    bool gotFmt = false;
    while (offset + 8 <= raw.size()) {
        const char* chunkId = raw.constData() + offset;
        const quint32 chunkSz = qFromLittleEndian<quint32>(b + offset + 4);
        offset += 8;
        if (offset + static_cast<qint64>(chunkSz) > raw.size())
            break;
        if (std::memcmp(chunkId, "fmt ", 4) == 0 && chunkSz >= 16) {
            const quint16 audioFmt = qFromLittleEndian<quint16>(b + offset);
            out.channels = qFromLittleEndian<quint16>(b + offset + 2);
            out.sampleRate = static_cast<int>(qFromLittleEndian<quint32>(b + offset + 4));
            out.bitsPerSample = qFromLittleEndian<quint16>(b + offset + 14);
            if (audioFmt != 1) {
                out.error = QStringLiteral("Unsupported non-PCM format in ") + resPath;
                return out;
            }
            gotFmt = true;
        } else if (std::memcmp(chunkId, "data", 4) == 0) {
            out.pcmBytes = raw.mid(offset, static_cast<qsizetype>(chunkSz));
            break;
        }
        offset += static_cast<int>(chunkSz + (chunkSz & 1U));
    }

    if (!gotFmt || out.pcmBytes.isEmpty() || (out.pcmBytes.size() % 2) != 0) {
        out.error = QStringLiteral("Missing or misaligned fmt/data chunk in ") + resPath;
        return out;
    }
    if (out.sampleRate != kExpectedSampleRate ||
        out.channels != kExpectedChannels ||
        out.bitsPerSample != kExpectedBitsPerSample) {
        out.error = QStringLiteral("Unexpected PCM spec in ") + resPath;
        return out;
    }
    out.ok = true;
    return out;
}

} // namespace

SoundEngine& SoundEngine::instance() {
    static SoundEngine inst;
    return inst;
}

SoundEngine::SoundEngine() {
    ::ensureZenDropSoundResources();
}

SoundEngine::~SoundEngine() {
    shutdown();
}

QString SoundEngine::resourcePathFor(SoundEvent event) {
    switch (event) {
    case SoundEvent::ConnectionRequest:
        return QStringLiteral(":/sounds/request.wav");
    case SoundEvent::ConnectionAccepted:
        return QStringLiteral(":/sounds/accepted.wav");
    case SoundEvent::TransferCompleted:
        return QStringLiteral(":/sounds/completed.wav");
    case SoundEvent::TransferFailed:
        return QStringLiteral(":/sounds/failed.wav");
    }
    return QStringLiteral(":/sounds/request.wav");
}

bool SoundEngine::verifyEmbeddedAssets(QString* errorOut) {
    ::ensureZenDropSoundResources();
    const SoundEvent allEvents[] = {
        SoundEvent::ConnectionRequest,
        SoundEvent::ConnectionAccepted,
        SoundEvent::TransferCompleted,
        SoundEvent::TransferFailed
    };
    for (SoundEvent ev : allEvents) {
        const ParsedWav w = parseEmbeddedWav(resourcePathFor(ev));
        if (!w.ok) {
            if (errorOut) *errorOut = w.error;
            return false;
        }
        const double durMs = (static_cast<double>(w.pcmBytes.size()) / 2.0 / kExpectedSampleRate) * 1000.0;
        if (durMs < 350.0 || durMs > 800.0) {
            if (errorOut) *errorOut = QStringLiteral("Asset duration out of 350..800 ms spec: ") + QString::number(durMs);
            return false;
        }
    }
    return true;
}

void SoundEngine::recordSuppressed(const QString& reason) {
    m_suppressedCount.fetch_add(1);
    std::lock_guard<std::mutex> lk(m_reasonMutex);
    m_lastSuppressReason = reason;
}

QString SoundEngine::lastSuppressReason() const {
    std::lock_guard<std::mutex> lk(m_reasonMutex);
    return m_lastSuppressReason;
}

void SoundEngine::resetCountersForTesting() {
    shutdown();
    std::lock_guard<std::mutex> lk(m_mutex);
    m_playedCount.store(0);
    m_suppressedCount.store(0);
    m_hasPlayedOnce = false;
    m_cooldownClock.invalidate();
    std::lock_guard<std::mutex> rlk(m_reasonMutex);
    m_lastSuppressReason.clear();
}

bool SoundEngine::isSystemOutputMuted() const {
    const int sim = m_simMuteState.load();
    if (sim == 1) return true;
    if (sim == 0) return false;
    if (qEnvironmentVariableIntValue("ZENDROP_MUTE_AUDIO") == 1)
        return false;

#if ZENDROP_HAVE_PULSE_HEADERS
    bool loaded = false;
    {
        std::lock_guard<std::mutex> lk(g_dlMutex);
        loaded = g_pulseCore.ensureLoaded();
    }
    if (loaded) {
        pa_mainloop* ml = g_pulseCore.mainloop_new();
        if (ml) {
            pa_context* ctx = g_pulseCore.context_new(g_pulseCore.mainloop_get_api(ml), "ZenDropMuteProbe");
            if (ctx) {
                bool connectInitiated = false;
                bool mutedOut = false;
                if (g_pulseCore.context_connect(ctx, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) >= 0) {
                    connectInitiated = true;
                    QElapsedTimer guard;
                    guard.start();
                    bool connected = false;
                    while (guard.elapsed() < 45) {
                        const pa_context_state_t st = g_pulseCore.context_get_state(ctx);
                        if (st == PA_CONTEXT_READY) { connected = true; break; }
                        if (st == PA_CONTEXT_FAILED || st == PA_CONTEXT_TERMINATED) break;
                        const int remUsec = static_cast<int>(std::max<qint64>(1, 45 - guard.elapsed()) * 1000);
                        if (!g_pulseCore.iterateBounded(ml, remUsec))
                            break;
                        const pa_context_state_t st2 = g_pulseCore.context_get_state(ctx);
                        if (st2 == PA_CONTEXT_READY) { connected = true; break; }
                        if (st2 == PA_CONTEXT_FAILED || st2 == PA_CONTEXT_TERMINATED) break;
                    }
                    if (connected) {
                        struct SinkMuteResult { bool done = false; bool muted = false; } res;
                        pa_operation* op = g_pulseCore.context_get_sink_info_by_name(
                            ctx, "@DEFAULT_SINK@",
                            [](pa_context*, const pa_sink_info* info, int eol, void* ud) {
                                auto* r = static_cast<SinkMuteResult*>(ud);
                                if (eol > 0 || !info) {
                                    r->done = true;
                                    return;
                                }
                                r->muted = (info->mute != 0);
                                r->done = true;
                            },
                            &res);
                        if (op) {
                            while (!res.done && guard.elapsed() < 65) {
                                if (g_pulseCore.operation_get_state(op) != PA_OPERATION_RUNNING)
                                    break;
                                const int remUsec = static_cast<int>(std::max<qint64>(1, 65 - guard.elapsed()) * 1000);
                                if (!g_pulseCore.iterateBounded(ml, remUsec))
                                    break;
                            }
                            if (g_pulseCore.operation_get_state(op) == PA_OPERATION_RUNNING)
                                g_pulseCore.operation_cancel(op);
                            g_pulseCore.operation_unref(op);
                        }
                        mutedOut = res.muted;
                    }
                }
                if (connectInitiated) {
                    const pa_context_state_t finalSt = g_pulseCore.context_get_state(ctx);
                    if (finalSt != PA_CONTEXT_UNCONNECTED &&
                        finalSt != PA_CONTEXT_FAILED &&
                        finalSt != PA_CONTEXT_TERMINATED) {
                        g_pulseCore.context_disconnect(ctx);
                    }
                }
                g_pulseCore.context_unref(ctx);
                g_pulseCore.mainloop_free(ml);
                return mutedOut;
            }
            g_pulseCore.mainloop_free(ml);
        }
    }
#else
    QProcess wp;
    wp.start(QStringLiteral("wpctl"), {QStringLiteral("get-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@")});
    if (wp.waitForFinished(45) && wp.exitCode() == 0) {
        if (wp.readAllStandardOutput().contains("[MUTED]"))
            return true;
    }
#endif
    return false;
}

bool SoundEngine::play(SoundEvent event,
                       const AppSettings& cfg,
                       const RuntimeEnvironment& env,
                       bool forcePreview) {
    if (!cfg.zendropEnabled) {
        recordSuppressed(QStringLiteral("zendrop-disabled"));
        return false;
    }
    if (!forcePreview && !cfg.notificationSounds) {
        recordSuppressed(QStringLiteral("sounds-disabled"));
        return false;
    }
    const double rawVol = std::isfinite(cfg.notificationSoundVolume) ? cfg.notificationSoundVolume : 0.0;
    const double vol = std::clamp(rawVol, 0.0, 1.25);
    if (vol <= 0.005) {
        recordSuppressed(QStringLiteral("volume-zero"));
        return false;
    }
    if (env.displayServer == QLatin1String("headless")) {
        recordSuppressed(QStringLiteral("headless-cli"));
        return false;
    }
    if (!forcePreview && EnvironmentDetector::isSessionLocked()) {
        recordSuppressed(QStringLiteral("session-locked"));
        return false;
    }
    if (!forcePreview && cfg.respectDnd &&
        EnvironmentDetector::isDoNotDisturbActive(env.desktopId, env.caelestiaDetected)) {
        recordSuppressed(QStringLiteral("dnd-active"));
        return false;
    }
    const int simMute = m_simMuteState.load();
    if (simMute == 1) {
        recordSuppressed(QStringLiteral("system-muted"));
        return false;
    }

    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_shuttingDown)
        return false;

    if (!forcePreview && m_hasPlayedOnce && m_cooldownClock.isValid() &&
        m_cooldownClock.elapsed() < kCooldownMs) {
        recordSuppressed(QStringLiteral("cooldown-anti-overlap"));
        return false;
    }

    ParsedWav wav = parseEmbeddedWav(resourcePathFor(event));
    if (!wav.ok) {
        recordSuppressed(QStringLiteral("asset-invalid"));
        return false;
    }

    m_cooldownClock.start();
    m_hasPlayedOnce = true;
    m_lastEvent.store(static_cast<int>(event));
    m_playedCount.fetch_add(1);

    // Cancel any still-decaying previous tail (< 15 ms slice granularity) without blocking caller!
    const uint64_t token = m_cancelToken.fetch_add(1) + 1;

    // Silent dry-run mode for automated CTest & 4-hour soak execution (0 speaker noise)
    if (qEnvironmentVariableIntValue("ZENDROP_MUTE_AUDIO") == 1) {
        return true;
    }

    // Perceptual loudness curve (vol^1.30) with sample-accurate int16 saturation guard (strict S16LE)
    const double linearGain = std::pow(vol, 1.30);
    QByteArray scaledPcm = std::move(wav.pcmBytes);
    auto* samples = reinterpret_cast<uchar*>(scaledPcm.data());
    const int sampleCount = scaledPcm.size() / 2;
    for (int i = 0; i < sampleCount; ++i) {
        const qint16 rawS = qFromLittleEndian<qint16>(samples + i * 2);
        const long scaled = std::lround(static_cast<double>(rawS) * linearGain);
        const qint16 clamped = static_cast<qint16>(std::clamp(scaled, -32767L, 32767L));
        qToLittleEndian<qint16>(clamped, samples + i * 2);
    }

    m_pendingJob = PendingJob{
        /*valid=*/true,
        /*pcmLe=*/std::move(scaledPcm),
        /*token=*/token,
        /*checkLiveSinkMute=*/(simMute == -1)
    };

    if (!m_workerRunning) {
        // Any prior worker already set m_workerRunning = false right before returning; join is instantaneous
        if (m_worker.joinable())
            m_worker.join();
        m_workerRunning = true;
        m_worker = std::thread(&SoundEngine::workerLoop, this);
    }

    return true;
}

void SoundEngine::workerLoop() {
    while (true) {
        PendingJob job;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shuttingDown || !m_pendingJob.valid) {
                m_pendingJob = PendingJob{};
                m_workerRunning = false;
                return;
            }
            job = std::move(m_pendingJob);
            m_pendingJob = PendingJob{};
        }

        if (m_cancelToken.load() != job.token)
            continue;

        // Perform live PipeWire/PulseAudio sink mute check off the 144 Hz GUI/render thread
        if (job.checkLiveSinkMute && isSystemOutputMuted()) {
            recordSuppressed(QStringLiteral("system-muted"));
            continue;
        }

        if (m_cancelToken.load() != job.token)
            continue;

        playPcmSliceLoop(job.pcmLe, job.token);
    }
}

void SoundEngine::playPcmSliceLoop(const QByteArray& pcmLe, uint64_t token) {
    bool okApi = false;
    {
        std::lock_guard<std::mutex> dlk(g_dlMutex);
        okApi = g_pulseSimple.ensureLoaded();
    }
    if (!okApi)
        return;

    AbiPaSampleSpec ss{};
    ss.format = kPaSampleS16LE;
    ss.rate = kExpectedSampleRate;
    ss.channels = kExpectedChannels;

    AbiPaBufferAttr ba{};
    ba.maxlength = static_cast<uint32_t>(-1);
    ba.tlength = 2400 * 2; // 50 ms low-latency target buffer
    ba.prebuf = 480 * 2;   // 10 ms instant playback onset
    ba.minreq = static_cast<uint32_t>(-1);
    ba.fragsize = static_cast<uint32_t>(-1);

    int err = 0;
    void* stream = g_pulseSimple.simpleNew(
        nullptr, "ZenDrop", /*PA_STREAM_PLAYBACK=*/1, nullptr,
        "ZenDrop Liquid Notification", &ss, nullptr, &ba, &err);
    if (!stream)
        return;

    const char* ptr = pcmLe.constData();
    size_t remaining = static_cast<size_t>(pcmLe.size());
    constexpr size_t kSliceBytes = 720 * 2; // 15 ms slice for instant cancellation

    while (remaining > 0 && m_cancelToken.load() == token) {
        const size_t n = std::min(remaining, kSliceBytes);
        if (g_pulseSimple.simpleWrite(stream, ptr, n, &err) < 0)
            break;
        ptr += n;
        remaining -= n;
    }

    if (m_cancelToken.load() == token) {
        g_pulseSimple.simpleDrain(stream, &err);
    } else {
        g_pulseSimple.simpleFlush(stream, &err);
    }
    g_pulseSimple.simpleFree(stream);
}

void SoundEngine::cancelActive() {
    m_cancelToken.fetch_add(1);
    std::lock_guard<std::mutex> lk(m_mutex);
    m_pendingJob = PendingJob{};
}

void SoundEngine::shutdown() {
    m_cancelToken.fetch_add(1);
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_shuttingDown = true;
        m_pendingJob = PendingJob{};
        if (m_worker.joinable())
            toJoin = std::move(m_worker);
        m_workerRunning = false;
    }
    if (toJoin.joinable())
        toJoin.join();
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_shuttingDown = false;
    }
}

} // namespace zendrop
