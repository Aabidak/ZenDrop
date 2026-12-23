#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QObject>
#include <QString>

namespace zendrop {

class CaelestiaThemeAdapter : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY paletteChanged)
    Q_PROPERTY(bool dark READ isDark NOTIFY paletteChanged)
    Q_PROPERTY(QColor primary READ primary NOTIFY paletteChanged)
    Q_PROPERTY(QColor secondary READ secondary NOTIFY paletteChanged)
    Q_PROPERTY(QColor tertiary READ tertiary NOTIFY paletteChanged)
    Q_PROPERTY(QColor surface READ surface NOTIFY paletteChanged)
    Q_PROPERTY(QColor surfaceContainer READ surfaceContainer NOTIFY paletteChanged)
    Q_PROPERTY(QColor surfaceContainerHigh READ surfaceContainerHigh NOTIFY paletteChanged)
    Q_PROPERTY(QColor onSurface READ onSurface NOTIFY paletteChanged)
    Q_PROPERTY(QColor onSurfaceVariant READ onSurfaceVariant NOTIFY paletteChanged)
    Q_PROPERTY(QColor outline READ outline NOTIFY paletteChanged)

public:
    explicit CaelestiaThemeAdapter(QObject* parent = nullptr);

    bool available() const { return m_available; }
    bool isDark() const { return m_dark; }
    QColor primary() const { return m_primary; }
    QColor secondary() const { return m_secondary; }
    QColor tertiary() const { return m_tertiary; }
    QColor surface() const { return m_surface; }
    QColor surfaceContainer() const { return m_surfaceContainer; }
    QColor surfaceContainerHigh() const { return m_surfaceContainerHigh; }
    QColor onSurface() const { return m_onSurface; }
    QColor onSurfaceVariant() const { return m_onSurfaceVariant; }
    QColor outline() const { return m_outline; }

    void reload();

signals:
    void paletteChanged();

private:
    QString m_schemePath;
    QFileSystemWatcher m_watcher;
    bool m_available = false;
    bool m_dark = true;
    QColor m_primary{QStringLiteral("#34d399")};
    QColor m_secondary{QStringLiteral("#38bdf8")};
    QColor m_tertiary{QStringLiteral("#a7f3d0")};
    QColor m_surface{QStringLiteral("#111618")};
    QColor m_surfaceContainer{QStringLiteral("#182024")};
    QColor m_surfaceContainerHigh{QStringLiteral("#222c31")};
    QColor m_onSurface{QStringLiteral("#ecf2f4")};
    QColor m_onSurfaceVariant{QStringLiteral("#9eb0b8")};
    QColor m_outline{QStringLiteral("#33444c")};
};

} // namespace zendrop
