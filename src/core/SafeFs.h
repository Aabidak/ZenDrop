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
};

class SafeFs {
public:
    static bool sanitizeRelativePath(const QString& rawRelPath, QString* cleanOut, QString* errorOut = nullptr);
    static bool resolveSafeDestination(const QString& baseReceiveDir,
                                       const QString& sanitizedRelPath,
                                       QString* fullPathOut,
                                       QString* errorOut = nullptr);
    static bool hasSymlinkInChain(const QString& baseDir, const QString& relativePath, QString* errorOut = nullptr);
    static bool checkDiskSpace(const QString& targetDir, qint64 requiredBytes, qint64* availableBytesOut = nullptr);
    static QString resolveConflictPath(const QString& targetPath, const QString& policy, bool* shouldSkipOut = nullptr);
    static QString computeFileSha256(const QString& path, qint64 maxBytes = -1, QString* errorOut = nullptr);
    static bool collectLocalSelection(const QStringList& localPaths,
                                      QList<SafeFileCandidate>* outFiles,
                                      qint64* totalBytesOut,
                                      QString* errorOut = nullptr);
    static bool ensureSafeDirectoryNoSymlinks(const QString& baseDir, const QString& relParent, QString* errorOut = nullptr);
    static bool isRegularSafeFile(const QString& path, QString* errorOut = nullptr);
};

} // namespace zendrop
