#include "SafeFs.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <fcntl.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace zendrop {

namespace {
constexpr qint64 kDiskSafetyMarginBytes = 16LL * 1024 * 1024; // 16 MiB
constexpr int kMaxPathDepth = 32;
constexpr int kMaxPathLen = 1024;

QString truncateUtf8ByBytes(const QString& s, int maxUtf8Bytes) {
    if (maxUtf8Bytes <= 0)
        return {};
    if (s.toUtf8().size() <= maxUtf8Bytes)
        return s;
    QString out;
    int usedBytes = 0;
    for (int i = 0; i < s.size();) {
        int cpLen = 1;
        if (s[i].isHighSurrogate() && i + 1 < s.size() && s[i + 1].isLowSurrogate())
            cpLen = 2;
        const QString piece = s.mid(i, cpLen);
        const int pieceBytes = piece.toUtf8().size();
        if (usedBytes + pieceBytes > maxUtf8Bytes)
            break;
        out += piece;
        usedBytes += pieceBytes;
        i += cpLen;
    }
    return out;
}

QString disambiguateRelativeName(const QString& relPath, const QSet<QString>& usedPaths) {
    if (!usedPaths.contains(relPath))
        return relPath;
    const int slash = relPath.lastIndexOf(QLatin1Char('/'));
    const QString parent = (slash >= 0) ? relPath.left(slash + 1) : QString();
    const QString leaf = (slash >= 0) ? relPath.mid(slash + 1) : relPath;
    const QFileInfo lfi(leaf);
    const QString base = lfi.completeBaseName().isEmpty() ? leaf : lfi.completeBaseName();
    const QString ext = truncateUtf8ByBytes(lfi.completeBaseName().isEmpty() ? QString() : lfi.suffix(), 240);
    for (int i = 1; i <= 9999; ++i) {
        const QString suffix = ext.isEmpty()
            ? QStringLiteral(" (%1)").arg(i)
            : QStringLiteral(" (%1).%2").arg(i).arg(ext);
        const int maxBaseBytes = qMax(1, 255 - suffix.toUtf8().size());
        const QString candLeaf = truncateUtf8ByBytes(base, maxBaseBytes) + suffix;
        const QString candRel = parent + candLeaf;
        if (!usedPaths.contains(candRel))
            return candRel;
    }
    return relPath;
}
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
        if (seg.size() > 255 || seg.toUtf8().size() > 255) {
            if (errorOut) *errorOut = QStringLiteral("Filename component exceeds 255 UTF-8 bytes");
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

    // Default safe policy: keep_both -> "filename (1).ext" (with UTF-8 255-byte NAME_MAX safe truncation)
    const QFileInfo fi(targetPath);
    const QString dir = fi.absolutePath();
    const QString rawLeaf = fi.fileName();
    const QString base = fi.completeBaseName().isEmpty() ? rawLeaf : fi.completeBaseName();
    const QString ext = truncateUtf8ByBytes(fi.completeBaseName().isEmpty() ? QString() : fi.suffix(), 240);
    for (int i = 1; i <= 9999; ++i) {
        const QString suffix = ext.isEmpty()
            ? QStringLiteral(" (%1)").arg(i)
            : QStringLiteral(" (%1).%2").arg(i).arg(ext);
        const int maxBaseBytes = qMax(1, 255 - suffix.toUtf8().size());
        const QString safeBase = truncateUtf8ByBytes(base, maxBaseBytes);
        const QString candidate = QStringLiteral("%1/%2%3").arg(dir, safeBase, suffix);
        if (!QFileInfo::exists(candidate))
            return candidate;
    }
    return targetPath;
}

bool SafeFs::hasDestinationConflict(const QString& baseReceiveDir, const QStringList& relativePaths) {
    if (baseReceiveDir.isEmpty())
        return false;
    for (const QString& rawRel : relativePaths) {
        QString fullDest;
        if (resolveSafeDestination(baseReceiveDir, rawRel, &fullDest) && QFileInfo::exists(fullDest))
            return true;
    }
    return false;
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
    QSet<QString> usedRelPaths;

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
            clean = disambiguateRelativeName(clean, usedRelPaths);
            usedRelPaths.insert(clean);

            SafeFileCandidate c;
            c.absolutePath = fi.canonicalFilePath();
            c.relativePath = clean;
            c.size = static_cast<qint64>(st.st_size);
            c.isDirectory = false;
            outFiles->append(c);
            total += c.size;
            if (outFiles->size() > kMaxSelectionEntries) {
                if (errorOut) *errorOut = QStringLiteral("Selection exceeds 10,000 entries safety bound");
                return false;
            }
        } else if (S_ISDIR(st.st_mode)) {
            QString cleanRoot;
            if (!sanitizeRelativePath(fi.fileName(), &cleanRoot, errorOut))
                return false;
            cleanRoot = disambiguateRelativeName(cleanRoot, usedRelPaths);
            usedRelPaths.insert(cleanRoot);

            const QDir rootDir(fi.canonicalFilePath());
            int entriesUnderRoot = 0;
            QSet<QString> dirsWithChildren;

            // 1. Collect all regular files inside the directory hierarchy (including 0-byte files)
            QDirIterator fileIt(rootDir.absolutePath(),
                                QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                                QDirIterator::Subdirectories);
            while (fileIt.hasNext()) {
                const QString fpath = fileIt.next();
                struct stat fst{};
                if (::lstat(QFile::encodeName(fpath).constData(), &fst) != 0 ||
                    S_ISLNK(fst.st_mode) || !S_ISREG(fst.st_mode)) {
                    continue;
                }
                const QString subRel = rootDir.relativeFilePath(fpath);
                // refuses any file sitting behind an intermediate symlinked subdirectory
                if (hasSymlinkInChain(rootDir.absolutePath(), subRel))
                    continue;
                const QString rel = cleanRoot + QLatin1Char('/') + subRel;
                QString clean;
                if (!sanitizeRelativePath(rel, &clean, errorOut))
                    return false;

                // Mark ancestor subdirectories as non-empty
                QString anc = clean;
                while (true) {
                    const int sl = anc.lastIndexOf(QLatin1Char('/'));
                    if (sl <= 0) break;
                    anc = anc.left(sl);
                    dirsWithChildren.insert(anc);
                }

                SafeFileCandidate c;
                c.absolutePath = fpath;
                c.relativePath = clean;
                c.size = static_cast<qint64>(fst.st_size);
                c.isDirectory = false;
                usedRelPaths.insert(clean);
                outFiles->append(c);
                total += c.size;
                ++entriesUnderRoot;
                if (outFiles->size() > kMaxSelectionEntries) {
                    if (errorOut) *errorOut = QStringLiteral("Selection exceeds 10,000 entries safety bound");
                    return false;
                }
            }

            // 2. Collect empty nested subdirectories so folder trees preserve empty directories faithfully
            QList<QPair<QString, QString>> subDirs;
            QDirIterator dirIt(rootDir.absolutePath(),
                               QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot,
                               QDirIterator::Subdirectories);
            while (dirIt.hasNext()) {
                const QString dpath = dirIt.next();
                struct stat dst{};
                if (::lstat(QFile::encodeName(dpath).constData(), &dst) != 0 ||
                    S_ISLNK(dst.st_mode) || !S_ISDIR(dst.st_mode)) {
                    continue;
                }
                const QString subRel = rootDir.relativeFilePath(dpath);
                if (hasSymlinkInChain(rootDir.absolutePath(), subRel))
                    continue;
                const QString rel = cleanRoot + QLatin1Char('/') + subRel;
                QString clean;
                if (!sanitizeRelativePath(rel, &clean, errorOut))
                    return false;
                subDirs.append(qMakePair(dpath, clean));
                QString anc = clean;
                while (true) {
                    const int sl = anc.lastIndexOf(QLatin1Char('/'));
                    if (sl <= 0) break;
                    anc = anc.left(sl);
                    dirsWithChildren.insert(anc);
                }
            }
            for (const auto& dp : std::as_const(subDirs)) {
                if (!dirsWithChildren.contains(dp.second)) {
                    SafeFileCandidate dc;
                    dc.absolutePath = dp.first;
                    dc.relativePath = dp.second;
                    dc.size = 0;
                    dc.isDirectory = true;
                    usedRelPaths.insert(dp.second);
                    outFiles->append(dc);
                    ++entriesUnderRoot;
                    if (outFiles->size() > kMaxSelectionEntries) {
                        if (errorOut) *errorOut = QStringLiteral("Selection exceeds 10,000 entries safety bound");
                        return false;
                    }
                }
            }

            // 3. Preserve a completely empty selected root directory itself!
            if (entriesUnderRoot == 0) {
                SafeFileCandidate dc;
                dc.absolutePath = rootDir.absolutePath();
                dc.relativePath = cleanRoot;
                dc.size = 0;
                dc.isDirectory = true;
                outFiles->append(dc);
                if (outFiles->size() > kMaxSelectionEntries) {
                    if (errorOut) *errorOut = QStringLiteral("Selection exceeds 10,000 entries safety bound");
                    return false;
                }
            }
        }
    }

    if (outFiles->isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("No valid files or folders found in selection");
        return false;
    }
    if (totalBytesOut) *totalBytesOut = total;
    return true;
}

bool SafeFs::writeStagedTextNote(const QString& stagingDir,
                                 const QString& labelPrefix,
                                 const QString& textContent,
                                 QString* outPath,
                                 QString* errorOut) {
    const QByteArray utf8 = textContent.toUtf8();
    if (utf8.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Text content is empty");
        return false;
    }
    if (utf8.size() > kMaxTextShareBytes) {
        if (errorOut) *errorOut = QStringLiteral("Text snippet exceeds 1 MiB safety limit; save as a file instead");
        return false;
    }
    if (!QDir().mkpath(stagingDir)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to create local note staging directory");
        return false;
    }
    ::chmod(QFile::encodeName(stagingDir).constData(), 0700);

    QString cleanPrefix = labelPrefix.trimmed();
    if (cleanPrefix.isEmpty())
        cleanPrefix = QStringLiteral("ZenDrop-Note");
    for (QChar& c : cleanPrefix) {
        if (!c.isLetterOrNumber() && c != QLatin1Char('-') && c != QLatin1Char('_'))
            c = QLatin1Char('-');
    }

    unsigned char rnd[3]{};
    RAND_bytes(rnd, sizeof(rnd));
    const QString tag = QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(rnd), 3).toHex());
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString fileName = QStringLiteral("%1-%2-%3.txt").arg(cleanPrefix.left(24), ts, tag);
    const QString fullPath = QDir(stagingDir).filePath(fileName);

    const int fd = ::open(QFile::encodeName(fullPath).constData(),
                          O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        if (errorOut) *errorOut = QStringLiteral("Failed to create staged text file");
        return false;
    }
    qint64 written = 0;
    while (written < utf8.size()) {
        const ssize_t n = ::write(fd, utf8.constData() + written, static_cast<size_t>(utf8.size() - written));
        if (n <= 0) {
            ::close(fd);
            ::unlink(QFile::encodeName(fullPath).constData());
            if (errorOut) *errorOut = QStringLiteral("Failed to write staged text content");
            return false;
        }
        written += n;
    }
    ::fsync(fd);
    ::close(fd);
    if (outPath) *outPath = fullPath;
    return true;
}

} // namespace zendrop
