#pragma once

#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>
#include <QScreen>
#include <QString>

namespace zendrop {

struct ScreenSnapshotResult {
    bool ok = false;
    QImage image;
    double captureMs = 0.0;
    QString method; // "wayland-zwlr-screencopy-v1" | "x11-root-grab" | "unsupported"
};

class ScreenSnapshotProvider : public QQuickImageProvider {
public:
    ScreenSnapshotProvider();

    void storeForScreen(int screenIndex, const QImage& img);
    void clearAndWipeAll();

    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;

    // Performs strictly ONE event-scoped in-memory frame capture of targetScreen
    // with overlay_cursor = 0 (hardware cursor excluded so live cursor glides freely).
    // Zero subprocesses, zero disk I/O, zero continuous capture.
    static ScreenSnapshotResult captureOnce(const QString& displayServer,
                                            QScreen* targetScreen,
                                            int outputIndex = 0);

private:
    QMutex m_mutex;
    QHash<int, QImage> m_frames;
};

} // namespace zendrop
