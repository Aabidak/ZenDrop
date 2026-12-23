#include "CaelestiaThemeAdapter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

namespace zendrop {

CaelestiaThemeAdapter::CaelestiaThemeAdapter(QObject* parent) : QObject(parent) {
    m_schemePath = QDir::homePath() + QStringLiteral("/.local/state/caelestia/scheme.json");
    if (QFileInfo::exists(m_schemePath)) {
        m_watcher.addPath(m_schemePath);
        connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this]() {
            // Re-add watch after atomic replace in dynamic theme engine
            QTimer::singleShot(120, this, [this]() {
                if (QFileInfo::exists(m_schemePath) && !m_watcher.files().contains(m_schemePath))
                    m_watcher.addPath(m_schemePath);
                reload();
            });
        });
        reload();
    }
}

void CaelestiaThemeAdapter::reload() {
    QFile f(m_schemePath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
        if (m_available) {
            m_available = false;
            emit paletteChanged();
        }
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return;

    const QJsonObject root = doc.object();
    const QJsonObject cols = root.value(QStringLiteral("colours")).toObject();
    if (cols.isEmpty())
        return;

    auto readHex = [&](const char* key, const QColor& fallback) -> QColor {
        const QString hex = cols.value(QLatin1String(key)).toString().trimmed();
        if (hex.size() == 6 || hex.size() == 8) {
            const QColor c(QStringLiteral("#") + hex);
            if (c.isValid()) return c;
        }
        return fallback;
    };

    m_available = true;
    m_dark = root.value(QStringLiteral("mode")).toString(QStringLiteral("dark")) != QLatin1String("light");
    m_primary = readHex("primary", m_primary);
    m_secondary = readHex("secondary", m_secondary);
    m_tertiary = readHex("tertiary", m_tertiary);
    m_surface = readHex("surface", m_surface);
    m_surfaceContainer = readHex("surfaceContainer", m_surfaceContainer);
    m_surfaceContainerHigh = readHex("surfaceContainerHigh", m_surfaceContainerHigh);
    m_onSurface = readHex("onSurface", m_onSurface);
    m_onSurfaceVariant = readHex("onSurfaceVariant", m_onSurfaceVariant);
    m_outline = readHex("outlineVariant", m_outline);
    emit paletteChanged();
}

} // namespace zendrop
