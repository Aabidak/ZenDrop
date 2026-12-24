#pragma once

#include <QJsonArray>
#include <QList>
#include <QString>
#include <QVariantList>

namespace zendrop {

struct FileManagerStatus {
    QString id;               // thunar | dolphin | nautilus | caja | nemo | pcmanfm | pcmanfm-qt | cosmic-files | efm
    QString displayName;      // Thunar | Dolphin | Nautilus (GNOME Files) | ...
    QString binaryName;       // thunar | dolphin | nautilus | caja | nemo | pcmanfm | pcmanfm-qt | cosmic-files | enlightenment_filemanager
    QString binaryVersion;    // Detected version string when binaryPresent == true
    QString mechanism;        // Thunar UCA XML | KDE KIO ServiceMenu | Nautilus Script | Caja Script | Nemo Action | DES-EMA Action | COSMIC RON Action | EFM XDG Action
    QString targetPath;       // Exact user config/data path managed idempotently
    bool binaryPresent = false;
    bool actionInstalled = false;
};

class FileManagerAdapter {
public:
    static QString resolveZendropBinaryPath();
    static QString resolveUserHomeDir();

    static QList<FileManagerStatus> listAll(const QString& customHomeDir = {},
                                            const QString& zendropBinOverride = {});
    static QVariantList toVariantList(const QList<FileManagerStatus>& list);
    static QJsonArray toJsonArray(const QList<FileManagerStatus>& list);

    static bool isInstalled(const QString& fmId, const QString& customHomeDir = {});

    // Reversible, idempotent installation preserving all unrelated user-customized actions.
    static bool install(const QString& fmId,
                        QString* errorOut = nullptr,
                        const QString& customHomeDir = {},
                        const QString& zendropBinOverride = {});

    // Reversible, idempotent uninstallation preserving all unrelated user-customized actions.
    static bool uninstall(const QString& fmId,
                          QString* errorOut = nullptr,
                          const QString& customHomeDir = {});

    // Installs for all currently installed file managers on the system (ideal for i3, Sway, or multi-DE setups).
    static int installDetected(QStringList* installedIdsOut = nullptr,
                               QString* errorOut = nullptr,
                               const QString& customHomeDir = {},
                               const QString& zendropBinOverride = {});

    static int uninstallAll(QStringList* removedIdsOut = nullptr,
                            const QString& customHomeDir = {});
};

} // namespace zendrop
