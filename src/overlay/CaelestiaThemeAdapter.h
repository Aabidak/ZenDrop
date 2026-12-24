#pragma once

#include <QColor>
#include <QDBusVariant>
#include <QFileSystemWatcher>
#include <QObject>
#include <QString>

namespace zendrop {

class CaelestiaThemeAdapter : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY paletteChanged)
    Q_PROPERTY(bool caelestiaPresent READ caelestiaPresent NOTIFY paletteChanged)
    Q_PROPERTY(QString source READ source NOTIFY paletteChanged)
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
    bool caelestiaPresent() const { return m_caelestiaPresent; }
    QString source() const { return m_source; }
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

    Q_INVOKABLE QColor clampAccent(const QColor& raw, const QColor& surfaceBg) const {
        return ensureReadableAccent(raw, surfaceBg);
    }

    static QColor extractReadableAccentFromWallpaper(const QString& imagePath, bool darkSurface, const QString& cacheFilePath = {});
    static double wcagContrastRatio(const QColor& a, const QColor& b);
    static QColor ensureReadableAccent(const QColor& raw, const QColor& surfaceBg);

    void reload();

public slots:
    void onPortalSettingChanged(const QString& ns, const QString& key, const QDBusVariant& value);

signals:
    void paletteChanged();

private:
    void applyDerivedPaletteFromAccent(const QColor& rawAccent, bool dark, const QString& sourceName);
    bool tryLoadCaelestia();
    bool tryLoadDesktopAndWallpaper();

    QString m_homeDir;
    QString m_schemePath;
    QString m_cachePath;
    QFileSystemWatcher m_watcher;
    bool m_available = false;
    bool m_caelestiaPresent = false;
    QString m_source{QStringLiteral("zendrop-default")};
    bool m_dark = true;
    QColor m_primary{QStringLiteral("#38bdf8")};
    QColor m_secondary{QStringLiteral("#0ea5e9")};
    QColor m_tertiary{QStringLiteral("#7dd3fc")};
    QColor m_surface{QStringLiteral("#0b121a")};
    QColor m_surfaceContainer{QStringLiteral("#111b26")};
    QColor m_surfaceContainerHigh{QStringLiteral("#172432")};
    QColor m_onSurface{QStringLiteral("#edf4fa")};
    QColor m_onSurfaceVariant{QStringLiteral("#8aa2b6")};
    QColor m_outline{QStringLiteral("#233446")};
};

} // namespace zendrop
