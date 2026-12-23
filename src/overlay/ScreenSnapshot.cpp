#include "ScreenSnapshot.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMutexLocker>
#include <QPixmap>

#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
#include <wayland-client.h>

namespace zendrop {

namespace {

struct WaylandCaptureCtx {
    wl_shm* shm = nullptr;
    zwlr_screencopy_manager_v1* mgr = nullptr;
    std::vector<wl_output*> outputs;

    uint32_t fmt = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    uint32_t flags = 0;
    bool gotBufferInfo = false;
    bool copyReady = false;
    bool copyFailed = false;
};

void registryGlobal(void* data, wl_registry* reg, uint32_t name, const char* iface, uint32_t version) {
    auto* ctx = static_cast<WaylandCaptureCtx*>(data);
    if (std::strcmp(iface, wl_shm_interface.name) == 0) {
        ctx->shm = static_cast<wl_shm*>(wl_registry_bind(reg, name, &wl_shm_interface, 1));
    } else if (std::strcmp(iface, wl_output_interface.name) == 0) {
        ctx->outputs.push_back(static_cast<wl_output*>(
            wl_registry_bind(reg, name, &wl_output_interface, std::min<uint32_t>(version, 2))));
    } else if (std::strcmp(iface, zwlr_screencopy_manager_v1_interface.name) == 0) {
        ctx->mgr = static_cast<zwlr_screencopy_manager_v1*>(
            wl_registry_bind(reg, name, &zwlr_screencopy_manager_v1_interface, 1));
    }
}

void registryRemove(void*, wl_registry*, uint32_t) {}

const wl_registry_listener kRegListener = {registryGlobal, registryRemove};

void frameBuffer(void* data, zwlr_screencopy_frame_v1*, uint32_t format, uint32_t width, uint32_t height, uint32_t stride) {
    auto* ctx = static_cast<WaylandCaptureCtx*>(data);
    ctx->fmt = format;
    ctx->width = width;
    ctx->height = height;
    ctx->stride = stride;
    ctx->gotBufferInfo = true;
}

void frameFlags(void* data, zwlr_screencopy_frame_v1*, uint32_t flags) {
    static_cast<WaylandCaptureCtx*>(data)->flags = flags;
}

void frameReady(void* data, zwlr_screencopy_frame_v1*, uint32_t, uint32_t, uint32_t) {
    static_cast<WaylandCaptureCtx*>(data)->copyReady = true;
}

void frameFailed(void* data, zwlr_screencopy_frame_v1*) {
    static_cast<WaylandCaptureCtx*>(data)->copyFailed = true;
}

const zwlr_screencopy_frame_v1_listener kFrameListener = {
    frameBuffer,
    frameFlags,
    frameReady,
    frameFailed
};

ScreenSnapshotResult captureWaylandScreencopyOnce(int outputIndex) {
    ScreenSnapshotResult res;
    res.method = QStringLiteral("wayland-zwlr-screencopy-v1");

    QElapsedTimer timer;
    timer.start();

    wl_display* dpy = wl_display_connect(nullptr);
    if (!dpy) {
        res.method = QStringLiteral("unsupported");
        return res;
    }

    WaylandCaptureCtx ctx;
    wl_registry* reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &kRegListener, &ctx);
    wl_display_roundtrip(dpy);

    auto cleanupWayland = [&]() {
        if (ctx.mgr) zwlr_screencopy_manager_v1_destroy(ctx.mgr);
        for (wl_output* o : ctx.outputs) wl_output_destroy(o);
        if (ctx.shm) wl_shm_destroy(ctx.shm);
        wl_registry_destroy(reg);
        wl_display_disconnect(dpy);
    };

    if (!ctx.shm || !ctx.mgr || ctx.outputs.empty()) {
        res.method = QStringLiteral("unsupported");
        cleanupWayland();
        return res;
    }

    const size_t idx = std::min<size_t>(std::max(0, outputIndex), ctx.outputs.size() - 1);
    // overlay_cursor = 0 => hardware cursor excluded; live hardware cursor moves freely at 144 Hz!
    zwlr_screencopy_frame_v1* frame = zwlr_screencopy_manager_v1_capture_output(ctx.mgr, 0, ctx.outputs[idx]);
    zwlr_screencopy_frame_v1_add_listener(frame, &kFrameListener, &ctx);
    wl_display_roundtrip(dpy);

    if (!ctx.gotBufferInfo || ctx.width == 0 || ctx.height == 0 || ctx.stride == 0) {
        zwlr_screencopy_frame_v1_destroy(frame);
        cleanupWayland();
        return res;
    }

    const size_t byteSize = static_cast<size_t>(ctx.stride) * static_cast<size_t>(ctx.height);
    const int shmFd = ::memfd_create("zendrop-refract-shm", MFD_CLOEXEC);
    if (shmFd < 0 || ::ftruncate(shmFd, static_cast<off_t>(byteSize)) != 0) {
        if (shmFd >= 0) ::close(shmFd);
        zwlr_screencopy_frame_v1_destroy(frame);
        cleanupWayland();
        return res;
    }

    void* mapPtr = ::mmap(nullptr, byteSize, PROT_READ | PROT_WRITE, MAP_SHARED, shmFd, 0);
    if (mapPtr == MAP_FAILED) {
        ::close(shmFd);
        zwlr_screencopy_frame_v1_destroy(frame);
        cleanupWayland();
        return res;
    }

    wl_shm_pool* pool = wl_shm_create_pool(ctx.shm, shmFd, static_cast<int32_t>(byteSize));
    wl_buffer* buffer = wl_shm_pool_create_buffer(
        pool, 0, static_cast<int32_t>(ctx.width), static_cast<int32_t>(ctx.height),
        static_cast<int32_t>(ctx.stride), ctx.fmt);

    zwlr_screencopy_frame_v1_copy(frame, buffer);
    wl_display_flush(dpy);

    const int wlFd = wl_display_get_fd(dpy);
    QElapsedTimer waitClock;
    waitClock.start();
    while (!ctx.copyReady && !ctx.copyFailed && waitClock.elapsed() < 220) {
        while (wl_display_prepare_read(dpy) != 0)
            wl_display_dispatch_pending(dpy);
        if (ctx.copyReady || ctx.copyFailed) {
            wl_display_cancel_read(dpy);
            break;
        }
        pollfd pfd{wlFd, POLLIN, 0};
        if (::poll(&pfd, 1, 40) > 0)
            wl_display_read_events(dpy);
        else
            wl_display_cancel_read(dpy);
        wl_display_dispatch_pending(dpy);
    }

    if (ctx.copyReady) {
        const bool swapRB = (ctx.fmt == WL_SHM_FORMAT_XBGR8888 || ctx.fmt == WL_SHM_FORMAT_ABGR8888);
        const bool yInvert = (ctx.flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT) != 0;

        QImage img(static_cast<int>(ctx.width), static_cast<int>(ctx.height), QImage::Format_RGB32);
        const auto* srcBase = static_cast<const uint8_t*>(mapPtr);
        for (uint32_t y = 0; y < ctx.height; ++y) {
            const uint32_t srcY = yInvert ? (ctx.height - 1 - y) : y;
            const auto* srcRow = reinterpret_cast<const uint32_t*>(srcBase + static_cast<size_t>(srcY) * ctx.stride);
            auto* dstRow = reinterpret_cast<uint32_t*>(img.scanLine(static_cast<int>(y)));
            if (!swapRB) {
                for (uint32_t x = 0; x < ctx.width; ++x)
                    dstRow[x] = 0xFF000000u | (srcRow[x] & 0x00FFFFFFu);
            } else {
                for (uint32_t x = 0; x < ctx.width; ++x) {
                    const uint32_t v = srcRow[x];
                    const uint32_t r = (v & 0x000000FFu) << 16;
                    const uint32_t g = (v & 0x0000FF00u);
                    const uint32_t b = (v & 0x00FF0000u) >> 16;
                    dstRow[x] = 0xFF000000u | r | g | b;
                }
            }
        }
        res.ok = true;
        res.image = std::move(img);
        res.captureMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
    }

    // Zero out SHM pixel buffer immediately before unmapping
    std::memset(mapPtr, 0, byteSize);
    ::munmap(mapPtr, byteSize);
    ::close(shmFd);

    wl_buffer_destroy(buffer);
    wl_shm_pool_destroy(pool);
    zwlr_screencopy_frame_v1_destroy(frame);
    cleanupWayland();
    return res;
}

} // namespace

ScreenSnapshotProvider::ScreenSnapshotProvider()
    : QQuickImageProvider(QQuickImageProvider::Image) {}

void ScreenSnapshotProvider::storeForScreen(int screenIndex, const QImage& img) {
    QMutexLocker lk(&m_mutex);
    m_frames.insert(screenIndex, img);
}

void ScreenSnapshotProvider::clearAndWipeAll() {
    QMutexLocker lk(&m_mutex);
    for (auto it = m_frames.begin(); it != m_frames.end(); ++it) {
        if (!it.value().isNull())
            it.value().fill(0);
    }
    m_frames.clear();
}

QImage ScreenSnapshotProvider::requestImage(const QString& id, QSize* size, const QSize& /*requestedSize*/) {
    // Expected id format: "scr_<screenIdx>_epoch_<N>"
    int scrIdx = 0;
    const QStringList parts = id.split(QLatin1Char('_'));
    if (parts.size() >= 2)
        scrIdx = parts[1].toInt();

    QMutexLocker lk(&m_mutex);
    const QImage img = m_frames.value(scrIdx);
    if (img.isNull()) {
        QImage fallback(4, 4, QImage::Format_RGB32);
        fallback.fill(Qt::black);
        if (size) *size = fallback.size();
        return fallback;
    }
    if (size) *size = img.size();
    return img;
}

ScreenSnapshotResult ScreenSnapshotProvider::captureOnce(const QString& displayServer,
                                                         QScreen* targetScreen,
                                                         int outputIndex) {
    if (displayServer == QLatin1String("wayland")) {
        return captureWaylandScreencopyOnce(outputIndex);
    }

    ScreenSnapshotResult res;
    res.method = QStringLiteral("x11-root-grab");
    QElapsedTimer timer;
    timer.start();
    QScreen* scr = targetScreen ? targetScreen : QGuiApplication::primaryScreen();
    if (!scr) {
        res.method = QStringLiteral("unsupported");
        return res;
    }
    const QPixmap pix = scr->grabWindow(0);
    if (pix.isNull()) {
        res.method = QStringLiteral("unsupported");
        return res;
    }
    res.image = pix.toImage().convertToFormat(QImage::Format_RGB32);
    res.ok = !res.image.isNull();
    res.captureMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
    return res;
}

} // namespace zendrop
