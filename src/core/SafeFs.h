#pragma once

#include <QList>
#include <QString>
#include <cstdint>

namespace zendrop {

struct SafeFileCandidate {
    QString absolutePath;
    QString relativePath;
    qint64 size = 0;
    QString sha256;
    bool isDirectory = false;
};

class SafeFs {
public:
    static constexpr qint64 kMaxTextShareBytes = 1024 * 1024; // 1 MiB UTF-8 text/clipboard cap
    static constexpr int kMaxSelectionEntries = 10000;

    static bool sanitizeRelativePath(const QString& rawRelPath, QString* cleanOut, QString* errorOut = nullptr);
    static bool resolveSafeDestination(const QString& baseReceiveDir,
                                       const QString& sanitizedRelPath,
                                       QString* fullPathOut,
                                       QString* errorOut = nullptr);
    static bool hasSymlinkInChain(const QString& baseDir, const QString& relativePath, QString* errorOut = nullptr);
    static bool checkDiskSpace(const QString& targetDir, qint64 requiredBytes, qint64* availableBytesOut = nullptr);
    static QString resolveConflictPath(const QString& targetPath, const QString& policy, bool* shouldSkipOut = nullptr);
    static bool hasDestinationConflict(const QString& baseReceiveDir, const QStringList& relativePaths);
    static QString computeFileSha256(const QString& path, qint64 maxBytes = -1, QString* errorOut = nullptr);
    static bool collectLocalSelection(const QStringList& localPaths,
                                      QList<SafeFileCandidate>* outFiles,
                                      qint64* totalBytesOut,
                                      QString* errorOut = nullptr);
    static bool writeStagedTextNote(const QString& stagingDir,
                                    const QString& labelPrefix,
                                    const QString& textContent,
                                    QString* outPath,
                                    QString* errorOut = nullptr);
    static bool ensureSafeDirectoryNoSymlinks(const QString& baseDir, const QString& relParent, QString* errorOut = nullptr);
    static bool isRegularSafeFile(const QString& path, QString* errorOut = nullptr);
};

} // namespace zendrop
