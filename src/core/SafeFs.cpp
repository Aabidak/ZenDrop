#include "SafeFs.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <fcntl.h>
#include <openssl/evp.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace zendrop {

namespace {
constexpr qint64 kDiskSafetyMarginBytes = 16LL * 1024 * 1024; // 16 MiB
constexpr int kMaxPathDepth = 32;
constexpr int kMaxPathLen = 1024;
} // namespace

bool SafeFs::sanitizeRelativePath(const QString& rawRelPath, QString* cleanOut, QString* errorOut) {
    if (rawRelPath.isEmpty() || rawRelPath.size() > kMaxPathLen) {
        if (errorOut) *errorOut = QStringLiteral("Invalid or empty file path");
        return false;
    }
    if (rawRelPath.startsWith(QLatin1Char('/')) || rawRelPath.startsWith(QLatin1Char('\\'))) {
        if (errorOut) *errorOut = QStringLiteral("Absolute paths are rejected");
        return false;
    }
    if (rawRelPath.contains(QLatin1Char('\\'))) {
        if (errorOut) *errorOut = QStringLiteral("Backslash path separators are rejected");
        return false;
    }
    for (const QChar c : rawRelPath) {
        const ushort u = c.unicode();
        if (u < 0x20 || u == 0x7F) {
            if (errorOut) *errorOut = QStringLiteral("Control characters in filename are rejected");
            return false;
        }
    }

    const QStringList parts = rawRelPath.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    if (parts.isEmpty() || parts.size() > kMaxPathDepth) {
        if (errorOut) *errorOut = QStringLiteral("Path depth exceeds safe limit");
        return false;
    }

    QStringList cleanParts;
    for (const QString& seg : parts) {
        if (seg.isEmpty() || seg == QLatin1String(".") || seg == QLatin1String("..")) {
            if (errorOut) *errorOut = QStringLiteral("Path traversal or empty component rejected");
            return false;
        }
        if (seg.size() > 255) {
            if (errorOut) *errorOut = QStringLiteral("Filename component exceeds 255 characters");
            return false;
        }
        if (seg == QLatin1String(".zendrop-tmp")) {
            if (errorOut) *errorOut = QStringLiteral("Reserved internal directory rejected");
            return false;
        }
        cleanParts.append(seg);
    }

    if (cleanOut) *cleanOut = cleanParts.join(QLatin1Char('/'));
    return true;
}

bool SafeFs::hasSymlinkInChain(const QString& baseDir, const QString& relativePath, QString* errorOut) {
    struct stat st{};
    const QByteArray baseRaw = QFile::encodeName(baseDir);
    if (::lstat(baseRaw.constData(), &st) == 0 && S_ISLNK(st.st_mode)) {
        if (errorOut) *errorOut = QStringLiteral("Destination base directory is a symlink");
        return true;
    }

    const QStringList parts = relativePath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QString current = baseDir;
    for (const QString& part : parts) {
        current += QLatin1Char('/') + part;
        const QByteArray curRaw = QFile::encodeName(current);
        if (::lstat(curRaw.constData(), &st) == 0) {
            if (S_ISLNK(st.st_mode)) {
                if (errorOut) *errorOut = QStringLiteral("Unsafe symlink detected in destination path: ") + part;
                return true;
            }
            if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) {
                if (errorOut) *errorOut = QStringLiteral("Special filesystem node rejected in path: ") + part;
                return true;
            }
        }
    }
    return false;
}

bool SafeFs::resolveSafeDestination(const QString& baseReceiveDir,
                                    const QString& sanitizedRelPath,
                                    QString* fullPathOut,
                                    QString* errorOut) {
    QString clean;
    if (!sanitizeRelativePath(sanitizedRelPath, &clean, errorOut))
        return false;

    QDir base(baseReceiveDir);
    if (!base.exists() && !QDir().mkpath(baseReceiveDir)) {
        if (errorOut) *errorOut = QStringLiteral("Cannot create receiving directory");
        return false;
    }

    // Refuse symlink base directory
    struct stat baseSt{};
    if (::lstat(QFile::encodeName(baseReceiveDir).constData(), &baseSt) != 0 ||
        S_ISLNK(baseSt.st_mode) || !S_ISDIR(baseSt.st_mode)) {
        if (errorOut) *errorOut = QStringLiteral("Receiving directory is invalid or a symlink");
        return false;
    }

    const QString canonBase = QFileInfo(baseReceiveDir).canonicalFilePath();
    if (canonBase.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Failed to canonicalize receiving directory");
        return false;
    }

    if (hasSymlinkInChain(canonBase, clean, errorOut))
        return false;

    const QString candidate = QDir::cleanPath(canonBase + QLatin1Char('/') + clean);
    const QString prefix = canonBase.endsWith(QLatin1Char('/')) ? canonBase : (canonBase + QLatin1Char('/'));
    if (!candidate.startsWith(prefix)) {
        if (errorOut) *errorOut = QStringLiteral("Destination escapes receiving directory");
        return false;
    }

    if (fullPathOut) *fullPathOut = candidate;
    return true;
}

bool SafeFs::ensureSafeDirectoryNoSymlinks(const QString& baseDir, const QString& relParent, QString* errorOut) {
    if (relParent.isEmpty())
        return true;
    const QString canonBase = QFileInfo(baseDir).canonicalFilePath();
    if (canonBase.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Base directory does not exist");
        return false;
    }
    QString current = canonBase;
    for (const QString& seg : relParent.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        current += QLatin1Char('/') + seg;
        const QByteArray raw = QFile::encodeName(current);
        struct stat st{};
        if (::lstat(raw.constData(), &st) == 0) {
            if (S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode)) {
                if (errorOut) *errorOut = QStringLiteral("Path component is a symlink or non-directory: ") + seg;
                return false;
            }
        } else {
            if (::mkdir(raw.constData(), 0755) != 0) {
                if (errorOut) *errorOut = QStringLiteral("Failed to create subdirectory: ") + seg;
                return false;
            }
        }
    }
    return true;
}

bool SafeFs::checkDiskSpace(const QString& targetDir, qint64 requiredBytes, qint64* availableBytesOut) {
    QString probe = targetDir;
    while (!QFileInfo::exists(probe) && probe.size() > 1) {
        probe = QFileInfo(probe).path();
    }
    struct statvfs vfs{};
    if (::statvfs(QFile::encodeName(probe).constData(), &vfs) != 0) {
        if (availableBytesOut) *availableBytesOut = -1;
        return false;
    }
    const qint64 avail = static_cast<qint64>(vfs.f_bavail) * static_cast<qint64>(vfs.f_frsize);
    if (availableBytesOut) *availableBytesOut = avail;
    return avail >= (requiredBytes + kDiskSafetyMarginBytes);
}

QString SafeFs::resolveConflictPath(const QString& targetPath, const QString& policy, bool* shouldSkipOut) {
    if (shouldSkipOut) *shouldSkipOut = false;
    if (!QFileInfo::exists(targetPath))
        return targetPath;

    if (policy == QLatin1String("skip")) {
        if (shouldSkipOut) *shouldSkipOut = true;
        return targetPath;
    }
    if (policy == QLatin1String("replace")) {
        return targetPath;
    }

    // Default safe policy: keep_both -> "filename (1).ext"
    const QFileInfo fi(targetPath);
    const QString dir = fi.absolutePath();
    const QString base = fi.completeBaseName();
    const QString ext = fi.suffix();
    for (int i = 1; i <= 9999; ++i) {
        const QString candidate = ext.isEmpty()
            ? QStringLiteral("%1/%2 (%3)").arg(dir, base).arg(i)
            : QStringLiteral("%1/%2 (%3).%4").arg(dir, base).arg(i).arg(ext);
        if (!QFileInfo::exists(candidate))
            return candidate;
    }
    return targetPath;
}

bool SafeFs::isRegularSafeFile(const QString& path, QString* errorOut) {
    struct stat st{};
    const QByteArray raw = QFile::encodeName(path);
    if (::lstat(raw.constData(), &st) != 0) {
        if (errorOut) *errorOut = QStringLiteral("File does not exist or cannot be stat'd");
        return false;
    }
    if (S_ISLNK(st.st_mode)) {
        if (errorOut) *errorOut = QStringLiteral("Symbolic links are not transferred directly for safety");
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        if (errorOut) *errorOut = QStringLiteral("Only regular files are supported");
        return false;
    }
    return true;
}

QString SafeFs::computeFileSha256(const QString& path, qint64 maxBytes, QString* errorOut) {
    const QByteArray raw = QFile::encodeName(path);
    const int fd = ::open(raw.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        if (errorOut) *errorOut = QStringLiteral("Failed to open file safely (NOFOLLOW)");
        return {};
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        if (errorOut) *errorOut = QStringLiteral("Target is not a regular file");
        return {};
    }

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx || EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) {
        if (ctx) EVP_MD_CTX_free(ctx);
        ::close(fd);
        return {};
    }

    // Bounded 64 KiB streaming read buffer (constant memory even for multi-GB files)
    char buf[65536];
    qint64 remaining = maxBytes;
    while (true) {
        size_t toRead = sizeof(buf);
        if (remaining >= 0 && static_cast<qint64>(toRead) > remaining)
            toRead = static_cast<size_t>(remaining);
        if (toRead == 0)
            break;
        const ssize_t n = ::read(fd, buf, toRead);
        if (n < 0) {
            EVP_MD_CTX_free(ctx);
            ::close(fd);
            if (errorOut) *errorOut = QStringLiteral("Read error while hashing file");
            return {};
        }
        if (n == 0)
            break;
        EVP_DigestUpdate(ctx, buf, static_cast<size_t>(n));
        if (remaining >= 0)
            remaining -= n;
    }

    unsigned char digest[32];
    unsigned int dlen = 0;
    EVP_DigestFinal_ex(ctx, digest, &dlen);
    EVP_MD_CTX_free(ctx);
    ::close(fd);

    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(digest), static_cast<qsizetype>(dlen)).toHex());
}

bool SafeFs::collectLocalSelection(const QStringList& localPaths,
                                   QList<SafeFileCandidate>* outFiles,
                                   qint64* totalBytesOut,
                                   QString* errorOut) {
    if (!outFiles) return false;
    outFiles->clear();
    qint64 total = 0;

    for (const QString& rawPath : localPaths) {
        const QFileInfo fi(rawPath);
        if (!fi.exists()) {
            if (errorOut) *errorOut = QStringLiteral("Selected path not found: ") + rawPath;
            return false;
        }
        struct stat st{};
        if (::lstat(QFile::encodeName(rawPath).constData(), &st) != 0)
            continue;
        if (S_ISLNK(st.st_mode))
            continue; // Refuse symlinks

        if (S_ISREG(st.st_mode)) {
            QString clean;
            if (!sanitizeRelativePath(fi.fileName(), &clean, errorOut))
                return false;
            SafeFileCandidate c;
            c.absolutePath = fi.canonicalFilePath();
            c.relativePath = clean;
            c.size = static_cast<qint64>(st.st_size);
            outFiles->append(c);
            total += c.size;
        } else if (S_ISDIR(st.st_mode)) {
            const QString rootName = fi.fileName();
            const QDir rootDir(fi.canonicalFilePath());
            QDirIterator it(rootDir.absolutePath(), QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString fpath = it.next();
                struct stat fst{};
                if (::lstat(QFile::encodeName(fpath).constData(), &fst) != 0 || S_ISLNK(fst.st_mode) || !S_ISREG(fst.st_mode))
                    continue;
                const QString rel = rootName + QLatin1Char('/') + rootDir.relativeFilePath(fpath);
                QString clean;
                if (!sanitizeRelativePath(rel, &clean, errorOut))
                    return false;
                SafeFileCandidate c;
                c.absolutePath = fpath;
                c.relativePath = clean;
                c.size = static_cast<qint64>(fst.st_size);
                outFiles->append(c);
                total += c.size;
                if (outFiles->size() > 4096) {
                    if (errorOut) *errorOut = QStringLiteral("Selection exceeds 4,096 files safety bound");
                    return false;
                }
            }
        }
    }

    if (outFiles->isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("No regular files found in selection");
        return false;
    }
    if (totalBytesOut) *totalBytesOut = total;
    return true;
}

} // namespace zendrop
