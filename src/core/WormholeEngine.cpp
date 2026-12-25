#include "WormholeEngine.h"
#include "SafeFs.h"
#include "WormholeWordlist.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QSet>
#include <QSslSocket>
#include <QUrl>
#include <QUuid>
#include <QtEndian>

#include <dlfcn.h>
#include <fcntl.h>
#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <cstring>

namespace zendrop {

namespace {

constexpr int kTransitChunkBytes = 64 * 1024;
constexpr qint64 kMaxSocketBackpressure = 512 * 1024;

// Dynamic libsodium binding (loaded lazily ONLY when Remote WormholeEngine is invoked!)
struct SodiumApi {
    void* handle = nullptr;
    int (*init)() = nullptr;
    int (*isValidPoint)(const unsigned char*) = nullptr;
    int (*scalarmultBaseNoclamp)(unsigned char*, const unsigned char*) = nullptr;
    int (*scalarmultNoclamp)(unsigned char*, const unsigned char*, const unsigned char*) = nullptr;
    int (*pointAdd)(unsigned char*, const unsigned char*, const unsigned char*) = nullptr;
    int (*pointSub)(unsigned char*, const unsigned char*, const unsigned char*) = nullptr;
    int (*secretboxEasy)(unsigned char*, const unsigned char*, unsigned long long,
                         const unsigned char*, const unsigned char*) = nullptr;
    int (*secretboxOpenEasy)(unsigned char*, const unsigned char*, unsigned long long,
                             const unsigned char*, const unsigned char*) = nullptr;

    bool ok() const {
        return isValidPoint && scalarmultBaseNoclamp && scalarmultNoclamp &&
               pointAdd && pointSub && secretboxEasy && secretboxOpenEasy;
    }
};

const SodiumApi& loadSodium() {
    static SodiumApi api = []() {
        SodiumApi a;
        const char* candidates[] = {"libsodium.so.28", "libsodium.so.27", "libsodium.so.26", "libsodium.so.24", "libsodium.so.23", "libsodium.so", nullptr};
        for (int i = 0; candidates[i]; ++i) {
            a.handle = ::dlopen(candidates[i], RTLD_LAZY);
            if (a.handle) break;
        }
        if (!a.handle) return a;
        a.init = reinterpret_cast<decltype(a.init)>(::dlsym(a.handle, "sodium_init"));
        a.isValidPoint = reinterpret_cast<decltype(a.isValidPoint)>(::dlsym(a.handle, "crypto_core_ed25519_is_valid_point"));
        a.scalarmultBaseNoclamp = reinterpret_cast<decltype(a.scalarmultBaseNoclamp)>(::dlsym(a.handle, "crypto_scalarmult_ed25519_base_noclamp"));
        a.scalarmultNoclamp = reinterpret_cast<decltype(a.scalarmultNoclamp)>(::dlsym(a.handle, "crypto_scalarmult_ed25519_noclamp"));
        a.pointAdd = reinterpret_cast<decltype(a.pointAdd)>(::dlsym(a.handle, "crypto_core_ed25519_add"));
        a.pointSub = reinterpret_cast<decltype(a.pointSub)>(::dlsym(a.handle, "crypto_core_ed25519_sub"));
        a.secretboxEasy = reinterpret_cast<decltype(a.secretboxEasy)>(::dlsym(a.handle, "crypto_secretbox_easy"));
        a.secretboxOpenEasy = reinterpret_cast<decltype(a.secretboxOpenEasy)>(::dlsym(a.handle, "crypto_secretbox_open_easy"));
        if (a.init) a.init();
        return a;
    }();
    return api;
}

// Upstream ParamsEd25519.S (derived from seed b"symmetric"):
// 6f00dae87c1be1a73b5922ef431cd8f57879569c222d22b1cd71e8546ab8e6f1
constexpr unsigned char kEd25519SymmetricS[32] = {
    0x6f, 0x00, 0xda, 0xe8, 0x7c, 0x1b, 0xe1, 0xa7,
    0x3b, 0x59, 0x22, 0xef, 0x43, 0x1c, 0xd8, 0xf5,
    0x78, 0x79, 0x56, 0x9c, 0x22, 0x2d, 0x22, 0xb1,
    0xcd, 0x71, 0xe8, 0x54, 0x6a, 0xb8, 0xe6, 0xf1
};

// Ed25519 prime subgroup order L = 2^252 + 27742317777372353535851937790883648493 (big-endian)
constexpr unsigned char kEd25519OrderLBe[32] = {
    0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x14, 0xde, 0xf9, 0xde, 0xa2, 0xf7, 0x9c, 0xd6,
    0x58, 0x12, 0x63, 0x1a, 0x5c, 0xf5, 0xd3, 0xed
};

QByteArray bigEndianModLToLittleEndian32(const QByteArray& bigEndianInt, bool ensureNonZero) {
    BN_CTX* ctx = BN_CTX_new();
    BIGNUM* bnVal = BN_bin2bn(reinterpret_cast<const unsigned char*>(bigEndianInt.constData()),
                              bigEndianInt.size(), nullptr);
    BIGNUM* bnL = BN_bin2bn(kEd25519OrderLBe, 32, nullptr);
    BIGNUM* bnRem = BN_new();
    BN_nnmod(bnRem, bnVal, bnL, ctx);
    if (ensureNonZero && BN_is_zero(bnRem))
        BN_one(bnRem);

    unsigned char be32[32];
    std::memset(be32, 0, sizeof(be32));
    BN_bn2binpad(bnRem, be32, 32);

    QByteArray le32(32, Qt::Uninitialized);
    for (int i = 0; i < 32; ++i)
        le32[i] = static_cast<char>(be32[31 - i]);

    OPENSSL_cleanse(be32, sizeof(be32));
    BN_clear_free(bnRem);
    BN_free(bnL);
    BN_clear_free(bnVal);
    BN_CTX_free(ctx);
    return le32;
}

QByteArray sha256Bytes(const QByteArray& in) {
    unsigned char out[32];
    SHA256(reinterpret_cast<const unsigned char*>(in.constData()), static_cast<size_t>(in.size()), out);
    return QByteArray(reinterpret_cast<const char*>(out), 32);
}

QByteArray randomBytes(int n) {
    QByteArray b(n, Qt::Uninitialized);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(b.data()), n) != 1)
        b.fill(0);
    return b;
}

QString sanitizeRelOrEmpty(const QString& raw) {
    QString clean;
    if (!SafeFs::sanitizeRelativePath(raw, &clean))
        return {};
    return clean;
}

// Standards-compliant ZIP Deflate writer/reader for directories & multi-file bundles
struct ZipEntryRecord {
    QByteArray nameUtf8;
    quint32 crc = 0;
    quint32 compSize = 0;
    quint32 uncompSize = 0;
    quint16 method = 8; // 8 = Deflate, 0 = Store
    quint32 localHeaderOffset = 0;
};

bool buildZipArchive(const QStringList& localPaths,
                     const QString& outZipPath,
                     int* fileCountOut,
                     qint64* rawBytesOut,
                     QStringList* previewOut,
                     QString* errOut) {
    struct InputItem {
        QString absPath;
        QString relArcPath;
        bool isDir = false;
    };
    QList<InputItem> items;
    QSet<QString> usedTopNames;
    const bool wrapRoot = localPaths.size() > 1;
    bool sawAnyValidDir = false;
    QString singleRootDirName;

    auto disambigTop = [&](const QString& rawName) {
        if (!usedTopNames.contains(rawName)) {
            usedTopNames.insert(rawName);
            return rawName;
        }
        const QFileInfo nfi(rawName);
        const QString b = nfi.completeBaseName().isEmpty() ? rawName : nfi.completeBaseName();
        const QString e = nfi.completeBaseName().isEmpty() ? QString() : nfi.suffix();
        for (int i = 1; i <= 9999; ++i) {
            const QString cand = e.isEmpty() ? QStringLiteral("%1 (%2)").arg(b).arg(i)
                                             : QStringLiteral("%1 (%2).%3").arg(b).arg(i).arg(e);
            if (!usedTopNames.contains(cand)) {
                usedTopNames.insert(cand);
                return cand;
            }
        }
        return rawName;
    };

    for (const QString& rawP : localPaths) {
        QFileInfo fi(rawP);
        if (!fi.exists() || fi.isSymLink()) continue;
        if (fi.isFile()) {
            QString rel = sanitizeRelOrEmpty(fi.fileName());
            if (!rel.isEmpty()) {
                rel = disambigTop(rel);
                items.append({fi.absoluteFilePath(), rel, false});
            }
        } else if (fi.isDir()) {
            sawAnyValidDir = true;
            const QDir baseDir(fi.absoluteFilePath());
            QString cleanDirName = sanitizeRelOrEmpty(fi.fileName());
            if (!cleanDirName.isEmpty())
                cleanDirName = disambigTop(cleanDirName);
            if (singleRootDirName.isEmpty())
                singleRootDirName = cleanDirName;
            const QString prefix = (wrapRoot && !cleanDirName.isEmpty()) ? (cleanDirName + QLatin1Char('/')) : QString();

            int addedInDir = 0;
            QSet<QString> nonEmptySubDirs;
            QDirIterator it(fi.absoluteFilePath(), QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                it.next();
                QFileInfo subFi = it.fileInfo();
                if (subFi.isSymLink() || !subFi.isFile()) continue;
                const QString subRelRaw = baseDir.relativeFilePath(subFi.absoluteFilePath());
                if (SafeFs::hasSymlinkInChain(baseDir.absolutePath(), subRelRaw)) continue;
                const QString rel = sanitizeRelOrEmpty(prefix + subRelRaw);
                if (!rel.isEmpty()) {
                    items.append({subFi.absoluteFilePath(), rel, false});
                    ++addedInDir;
                    QString anc = rel;
                    while (true) {
                        const int sl = anc.lastIndexOf(QLatin1Char('/'));
                        if (sl <= 0) break;
                        anc = anc.left(sl);
                        nonEmptySubDirs.insert(anc);
                    }
                }
            }

            // Preserve empty nested subdirectories inside ZIP archive
            QList<QString> candidateSubDirs;
            QDirIterator dit(fi.absoluteFilePath(), QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                             QDirIterator::Subdirectories);
            while (dit.hasNext()) {
                dit.next();
                QFileInfo dFi = dit.fileInfo();
                if (dFi.isSymLink() || !dFi.isDir()) continue;
                const QString subRelRaw = baseDir.relativeFilePath(dFi.absoluteFilePath());
                if (SafeFs::hasSymlinkInChain(baseDir.absolutePath(), subRelRaw)) continue;
                const QString rel = sanitizeRelOrEmpty(prefix + subRelRaw);
                if (!rel.isEmpty()) {
                    candidateSubDirs.append(rel);
                    QString anc = rel;
                    while (true) {
                        const int sl = anc.lastIndexOf(QLatin1Char('/'));
                        if (sl <= 0) break;
                        anc = anc.left(sl);
                        nonEmptySubDirs.insert(anc);
                    }
                }
            }
            for (const QString& dRel : std::as_const(candidateSubDirs)) {
                if (!nonEmptySubDirs.contains(dRel)) {
                    items.append({QString(), dRel + QLatin1Char('/'), true});
                    ++addedInDir;
                }
            }
            if (addedInDir == 0 && wrapRoot && !cleanDirName.isEmpty()) {
                items.append({QString(), cleanDirName + QLatin1Char('/'), true});
            }
        }
    }

    if (items.isEmpty() && !sawAnyValidDir) {
        if (errOut) *errOut = QStringLiteral("No readable regular files or folders selected for remote sharing");
        return false;
    }
    if (items.size() > SafeFs::kMaxSelectionEntries) {
        if (errOut) *errOut = QStringLiteral("Remote bundle exceeds 10,000 entries safety limit");
        return false;
    }

    const int outFd = ::open(QFile::encodeName(outZipPath).constData(),
                             O_CREAT | O_WRONLY | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (outFd < 0) {
        if (errOut) *errOut = QStringLiteral("Failed to create temporary staging archive");
        return false;
    }
    QFile out;
    if (!out.open(outFd, QIODevice::WriteOnly, QFileDevice::AutoCloseHandle)) {
        ::close(outFd);
        if (errOut) *errOut = QStringLiteral("Failed to open staging archive stream");
        return false;
    }

    QList<ZipEntryRecord> central;
    qint64 totalRaw = 0;

    auto writeU16 = [&](quint16 v) {
        quint16 le = qToLittleEndian<quint16>(v);
        out.write(reinterpret_cast<const char*>(&le), 2);
    };
    auto writeU32 = [&](quint32 v) {
        quint32 le = qToLittleEndian<quint32>(v);
        out.write(reinterpret_cast<const char*>(&le), 4);
    };

    for (const InputItem& item : std::as_const(items)) {
        if (item.isDir) {
            if (previewOut && previewOut->size() < 6)
                previewOut->append(item.relArcPath);
            ZipEntryRecord rec;
            rec.nameUtf8 = item.relArcPath.toUtf8();
            rec.crc = 0;
            rec.compSize = 0;
            rec.uncompSize = 0;
            rec.method = 0;
            rec.localHeaderOffset = static_cast<quint32>(out.pos());
            writeU32(0x04034b50U);
            writeU16(20);
            writeU16(0x0800U);
            writeU16(0);
            writeU16(0);
            writeU16(0);
            writeU32(0);
            writeU32(0);
            writeU32(0);
            writeU16(static_cast<quint16>(rec.nameUtf8.size()));
            writeU16(0);
            out.write(rec.nameUtf8);
            central.append(rec);
            continue;
        }
        QFile in(item.absPath);
        if (!in.open(QIODevice::ReadOnly)) {
            out.close();
            QFile::remove(outZipPath);
            if (errOut) *errOut = QStringLiteral("Cannot read file: ") + item.relArcPath;
            return false;
        }
        if (in.size() > 0x7FFFFFFFLL || out.pos() > 0x7FFFFFFFLL) {
            out.close();
            QFile::remove(outZipPath);
            if (errOut) *errOut = QStringLiteral("Bundle exceeds 2 GiB standard ZIP limit; send large files individually");
            return false;
        }

        if (previewOut && previewOut->size() < 6)
            previewOut->append(item.relArcPath);

        const QByteArray rawData = in.readAll();
        in.close();
        totalRaw += rawData.size();

        uLong crc = ::crc32(0L, Z_NULL, 0);
        if (!rawData.isEmpty()) {
            crc = ::crc32(crc, reinterpret_cast<const Bytef*>(rawData.constData()),
                          static_cast<uInt>(rawData.size()));
        }

        QByteArray compData;
        quint16 method = 0;
        if (!rawData.isEmpty()) {
            z_stream zs{};
            if (::deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK) {
                compData.resize(static_cast<int>(::deflateBound(&zs, static_cast<uLong>(rawData.size()))));
                zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(rawData.constData()));
                zs.avail_in = static_cast<uInt>(rawData.size());
                zs.next_out = reinterpret_cast<Bytef*>(compData.data());
                zs.avail_out = static_cast<uInt>(compData.size());
                const int rc = ::deflate(&zs, Z_FINISH);
                if (rc == Z_STREAM_END && static_cast<int>(zs.total_out) < rawData.size()) {
                    compData.resize(static_cast<int>(zs.total_out));
                    method = 8;
                } else {
                    compData = rawData;
                    method = 0;
                }
                ::deflateEnd(&zs);
            } else {
                compData = rawData;
            }
        }

        ZipEntryRecord rec;
        rec.nameUtf8 = item.relArcPath.toUtf8();
        rec.crc = static_cast<quint32>(crc);
        rec.compSize = static_cast<quint32>(compData.size());
        rec.uncompSize = static_cast<quint32>(rawData.size());
        rec.method = method;
        rec.localHeaderOffset = static_cast<quint32>(out.pos());

        // Local file header
        writeU32(0x04034b50U);
        writeU16(20);
        writeU16(0x0800U); // UTF-8 filename bit
        writeU16(rec.method);
        writeU16(0);
        writeU16(0);
        writeU32(rec.crc);
        writeU32(rec.compSize);
        writeU32(rec.uncompSize);
        writeU16(static_cast<quint16>(rec.nameUtf8.size()));
        writeU16(0);
        out.write(rec.nameUtf8);
        if (!compData.isEmpty())
            out.write(compData);

        central.append(rec);
    }

    const quint32 cdStart = static_cast<quint32>(out.pos());
    for (const ZipEntryRecord& rec : std::as_const(central)) {
        writeU32(0x02014b50U);
        writeU16(20);
        writeU16(20);
        writeU16(0x0800U);
        writeU16(rec.method);
        writeU16(0);
        writeU16(0);
        writeU32(rec.crc);
        writeU32(rec.compSize);
        writeU32(rec.uncompSize);
        writeU16(static_cast<quint16>(rec.nameUtf8.size()));
        writeU16(0);
        writeU16(0);
        writeU16(0);
        writeU16(0);
        writeU32(0);
        writeU32(rec.localHeaderOffset);
        out.write(rec.nameUtf8);
    }
    const quint32 cdSize = static_cast<quint32>(out.pos()) - cdStart;

    // End of Central Directory
    writeU32(0x06054b50U);
    writeU16(0);
    writeU16(0);
    writeU16(static_cast<quint16>(central.size()));
    writeU16(static_cast<quint16>(central.size()));
    writeU32(cdSize);
    writeU32(cdStart);
    writeU16(0);

    out.flush();
    out.close();

    if (previewOut && previewOut->isEmpty() && !singleRootDirName.isEmpty())
        previewOut->append(singleRootDirName + QLatin1Char('/'));
    if (fileCountOut) *fileCountOut = qMax<int>(1, central.size());
    if (rawBytesOut) *rawBytesOut = totalRaw;
    return true;
}

bool extractZipSafely(const QString& zipPath,
                      const QString& targetBaseDir,
                      const QString& rootFolderName,
                      const QString& conflictPolicy,
                      QString* finalDirOut,
                      QString* errOut) {
    QFile zf(zipPath);
    if (!zf.open(QIODevice::ReadOnly)) {
        if (errOut) *errOut = QStringLiteral("Cannot open received bundle archive");
        return false;
    }
    const qint64 totalLen = zf.size();
    constexpr qint64 kMaxZipFileBytes = 512LL * 1024 * 1024;
    constexpr qint64 kMaxExtractBytes = 2LL * 1024 * 1024 * 1024;
    constexpr int kMaxZipEntries = SafeFs::kMaxSelectionEntries;
    if (totalLen < 22 || totalLen > kMaxZipFileBytes) {
        if (errOut) *errOut = QStringLiteral("Bundle archive size invalid or exceeds 512 MiB limit");
        return false;
    }

    const QString cleanRoot = sanitizeRelOrEmpty(rootFolderName.isEmpty() ? QStringLiteral("Remote_Bundle") : rootFolderName);
    if (cleanRoot.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("Unsafe remote directory name rejected");
        return false;
    }

    QString rootRelUsed = cleanRoot;
    QString destFolder = QDir(targetBaseDir).filePath(rootRelUsed);
    if (QFileInfo::exists(destFolder) && conflictPolicy == QLatin1String("keep_both")) {
        for (int n = 1; n < 1000; ++n) {
            const QString candRel = QStringLiteral("%1 (%2)").arg(cleanRoot).arg(n);
            const QString cand = QDir(targetBaseDir).filePath(candRel);
            if (!QFileInfo::exists(cand)) {
                rootRelUsed = candRel;
                destFolder = cand;
                break;
            }
        }
    }
    if (!SafeFs::ensureSafeDirectoryNoSymlinks(targetBaseDir, rootRelUsed, errOut))
        return false;

    qint64 pos = 0;
    qint64 extractedTotal = 0;
    int entryCount = 0;

    while (pos + 4 <= totalLen) {
        if (!zf.seek(pos)) {
            if (errOut) *errOut = QStringLiteral("Seek failure while reading received bundle");
            return false;
        }
        uchar sigBuf[4]{};
        if (zf.read(reinterpret_cast<char*>(sigBuf), 4) != 4) {
            if (errOut) *errOut = QStringLiteral("Read failure while scanning received bundle");
            return false;
        }
        const quint32 sig = qFromLittleEndian<quint32>(sigBuf);
        if (sig == 0x02014b50U || sig == 0x06054b50U)
            break; // Reached central directory
        if (sig != 0x04034b50U || pos + 30 > totalLen) {
            if (errOut) *errOut = QStringLiteral("Malformed ZIP header in received bundle");
            return false;
        }
        if (++entryCount > kMaxZipEntries) {
            if (errOut) *errOut = QStringLiteral("Archive entry count exceeds 10,000-entry limit");
            return false;
        }

        uchar hdrBuf[26]{};
        if (zf.read(reinterpret_cast<char*>(hdrBuf), 26) != 26) {
            if (errOut) *errOut = QStringLiteral("Truncated ZIP entry header in received bundle");
            return false;
        }
        const quint16 flags = qFromLittleEndian<quint16>(hdrBuf + 2);
        if ((flags & 0x0008U) != 0) {
            if (errOut) *errOut = QStringLiteral("Streaming data-descriptor ZIP archives are rejected for safety");
            return false;
        }
        const quint16 method = qFromLittleEndian<quint16>(hdrBuf + 4);
        const quint32 expCrc = qFromLittleEndian<quint32>(hdrBuf + 10);
        const quint32 compSz = qFromLittleEndian<quint32>(hdrBuf + 14);
        const quint32 uncompSz = qFromLittleEndian<quint32>(hdrBuf + 18);
        const quint16 nameLen = qFromLittleEndian<quint16>(hdrBuf + 22);
        const quint16 extraLen = qFromLittleEndian<quint16>(hdrBuf + 24);

        const qint64 dataStart = pos + 30 + nameLen + extraLen;
        const qint64 nextPos = dataStart + compSz;
        if (dataStart > totalLen || nextPos > totalLen) {
            if (errOut) *errOut = QStringLiteral("Truncated ZIP entry in received bundle");
            return false;
        }
        if (uncompSz > 256U * 1024U * 1024U) {
            if (errOut) *errOut = QStringLiteral("Single bundle entry exceeds 256 MiB safety limit");
            return false;
        }
        extractedTotal += uncompSz;
        if (extractedTotal > kMaxExtractBytes) {
            if (errOut) *errOut = QStringLiteral("Archive decompression limit exceeded");
            return false;
        }

        const QByteArray nameBytes = zf.read(nameLen);
        if (nameBytes.size() != nameLen) {
            if (errOut) *errOut = QStringLiteral("Truncated entry filename in received bundle");
            return false;
        }
        const QString rawEntryName = QString::fromUtf8(nameBytes);
        pos = nextPos;
        if (rawEntryName.endsWith(QLatin1Char('/'))) {
            const QString rawDir = rawEntryName.chopped(1);
            if (!rawDir.isEmpty()) {
                const QString safeDir = sanitizeRelOrEmpty(rawDir);
                if (safeDir.isEmpty()) {
                    if (errOut) *errOut = QStringLiteral("Rejected unsafe directory path inside remote bundle");
                    return false;
                }
                if (!SafeFs::ensureSafeDirectoryNoSymlinks(destFolder, safeDir, errOut))
                    return false;
            }
            continue;
        }

        const QString safeRel = sanitizeRelOrEmpty(rawEntryName);
        if (safeRel.isEmpty()) {
            if (errOut) *errOut = QStringLiteral("Rejected unsafe path traversal inside remote bundle");
            return false;
        }

        if (!zf.seek(dataStart)) {
            if (errOut) *errOut = QStringLiteral("Failed to seek to compressed entry payload");
            return false;
        }
        const QByteArray compBytes = compSz > 0 ? zf.read(compSz) : QByteArray();
        if (static_cast<quint32>(compBytes.size()) != compSz) {
            if (errOut) *errOut = QStringLiteral("Truncated compressed payload in received bundle");
            return false;
        }

        QByteArray outBytes;
        if (method == 0) {
            if (compSz != uncompSz) {
                if (errOut) *errOut = QStringLiteral("Invalid stored entry length in archive");
                return false;
            }
            outBytes = compBytes;
        } else if (method == 8) {
            outBytes.resize(static_cast<int>(uncompSz));
            z_stream zs{};
            if (::inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
                if (errOut) *errOut = QStringLiteral("zlib inflateInit2 failed");
                return false;
            }
            zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(compBytes.constData()));
            zs.avail_in = compSz;
            zs.next_out = reinterpret_cast<Bytef*>(outBytes.data());
            zs.avail_out = uncompSz;
            const int rc = ::inflate(&zs, Z_FINISH);
            const uLong gotOut = zs.total_out;
            ::inflateEnd(&zs);
            if (rc != Z_STREAM_END || gotOut != uncompSz) {
                if (errOut) *errOut = QStringLiteral("Corrupted deflated entry in archive");
                return false;
            }
        } else {
            if (errOut) *errOut = QStringLiteral("Unsupported ZIP compression method");
            return false;
        }

        uLong crc = ::crc32(0L, Z_NULL, 0);
        if (!outBytes.isEmpty()) {
            crc = ::crc32(crc, reinterpret_cast<const Bytef*>(outBytes.constData()),
                          static_cast<uInt>(outBytes.size()));
        }
        if (static_cast<quint32>(crc) != expCrc) {
            if (errOut) *errOut = QStringLiteral("CRC-32 integrity mismatch in archive entry");
            return false;
        }

        const QString relParent = QFileInfo(safeRel).path();
        if (relParent != QLatin1String(".") && !relParent.isEmpty()) {
            if (!SafeFs::ensureSafeDirectoryNoSymlinks(destFolder, relParent, errOut))
                return false;
        }
        QString resolvedTarget;
        if (!SafeFs::resolveSafeDestination(destFolder, safeRel, &resolvedTarget, errOut))
            return false;
        bool skipped = false;
        const QString outFile = SafeFs::resolveConflictPath(resolvedTarget, conflictPolicy, &skipped);
        if (skipped) continue;
        if (outFile.isEmpty()) return false;
        if (SafeFs::hasSymlinkInChain(destFolder, QDir(destFolder).relativeFilePath(outFile), errOut))
            return false;

        const int fd = ::open(QFile::encodeName(outFile).constData(),
                              O_CREAT | O_WRONLY | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) {
            if (errOut) *errOut = QStringLiteral("Failed to write extracted file safely");
            return false;
        }
        qint64 written = 0;
        while (written < outBytes.size()) {
            const ssize_t w = ::write(fd, outBytes.constData() + written,
                                      static_cast<size_t>(outBytes.size() - written));
            if (w <= 0) {
                ::close(fd);
                ::unlink(QFile::encodeName(outFile).constData());
                if (errOut) *errOut = QStringLiteral("Disk write error while extracting bundle");
                return false;
            }
            written += w;
        }
        ::fchmod(fd, 0644);
        ::close(fd);
    }

    if (finalDirOut) *finalDirOut = destFolder;
    return true;
}

} // namespace

WormholeEngine::WormholeEngine(ConfigStore* config, QObject* parent)
    : QObject(parent), m_config(config), m_appId(QString::fromLatin1(kDefaultAppId)) {
    m_mailboxConnectTimer.setSingleShot(true);
    connect(&m_mailboxConnectTimer, &QTimer::timeout, this, [this]() {
        if ((m_state == State::ConnectingMailbox || m_state == State::JoiningCode) && !m_wsUpgraded) {
            transitionToTerminal(State::Failed,
                                 QStringLiteral("Timed out connecting to rendezvous mailbox server."),
                                 QStringLiteral("errory"));
        }
    });

    m_expiryTimer.setSingleShot(true);
    connect(&m_expiryTimer, &QTimer::timeout, this, [this]() {
        if (m_state == State::InvitationReady || m_state == State::ConnectingMailbox) {
            transitionToTerminal(State::Expired,
                                 QStringLiteral("One-time invitation expired before a recipient connected."),
                                 QStringLiteral("lonely"));
        }
    });

    m_relayDelayTimer.setSingleShot(true);
    connect(&m_relayDelayTimer, &QTimer::timeout, this, [this]() {
        if (m_state == State::EstablishingTransit && !m_winner)
            launchRelayTransitAttempts();
    });

    m_transitTimeoutTimer.setSingleShot(true);
    connect(&m_transitTimeoutTimer, &QTimer::timeout, this, [this]() {
        if (m_state == State::EstablishingTransit && !m_winner) {
            transitionToTerminal(State::Failed,
                                 QStringLiteral("Timed out establishing direct P2P or encrypted relay data channel."),
                                 QStringLiteral("errory"));
        }
    });
}

WormholeEngine::~WormholeEngine() {
    releaseAllResources();
}

bool WormholeEngine::isCryptoAvailable(QString* detailOut) {
    const SodiumApi& s = loadSodium();
    if (!s.ok()) {
        if (detailOut) *detailOut = QStringLiteral("libsodium shared library not found");
        return false;
    }
    if (detailOut) *detailOut = QStringLiteral("SPAKE2-Ed25519 + HKDF-SHA256 + XSalsa20-Poly1305 (libsodium + OpenSSL 3)");
    return true;
}

QString WormholeEngine::generateWordsForBytes(const QByteArray& entropyBytes) {
    QStringList words;
    for (int i = 0; i < entropyBytes.size(); ++i) {
        const uchar idx = static_cast<uchar>(entropyBytes[i]);
        const char* w = ((i % 2) == 0) ? kPgpWordList[idx].evenWord : kPgpWordList[idx].oddWord;
        words.append(QString::fromLatin1(w));
    }
    return words.join(QLatin1Char('-'));
}

QStringList WormholeEngine::suggestWords(const QString& prefix, bool oddPosition, int maxResults) {
    const QString p = prefix.trimmed().toLower();
    if (p.isEmpty()) return {};
    QStringList matches;
    for (const auto& pair : kPgpWordList) {
        const QString w = QString::fromLatin1(oddPosition ? pair.oddWord : pair.evenWord);
        if (w.startsWith(p)) {
            matches.append(w);
            if (matches.size() >= maxResults) break;
        }
    }
    return matches;
}

bool WormholeEngine::validateCodeSyntax(const QString& rawCode,
                                        QString* normalizedOut,
                                        QString* nameplateOut,
                                        QString* errorOut) {
    QString cleaned = rawCode.trimmed().toLower();
    cleaned.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral("-"));
    if (cleaned.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Enter a connection code such as 7-guitarist-revenge.");
        return false;
    }
    const QStringList parts = cleaned.split(QLatin1Char('-'), Qt::SkipEmptyParts);
    if (parts.size() < 3 || parts.size() > 8) {
        if (errorOut) *errorOut = QStringLiteral("Connection codes require a numeric channel and at least two words.");
        return false;
    }
    bool numOk = false;
    const int npInt = parts[0].toInt(&numOk);
    if (!numOk || npInt < 0 || npInt > 999999) {
        if (errorOut) *errorOut = QStringLiteral("Connection code must begin with a valid channel number.");
        return false;
    }
    for (int i = 1; i < parts.size(); ++i) {
        const QString& seg = parts[i];
        static const QRegularExpression wordRx(QStringLiteral("^[a-z0-9]{2,24}$"));
        if (!wordRx.match(seg).hasMatch()) {
            if (errorOut) *errorOut = QStringLiteral("Connection code contains invalid characters.");
            return false;
        }
    }
    if (normalizedOut) *normalizedOut = parts.join(QLatin1Char('-'));
    if (nameplateOut) *nameplateOut = parts[0];
    return true;
}

QByteArray WormholeEngine::hkdfSha256(const QByteArray& ikm,
                                      int outLen,
                                      const QByteArray& info,
                                      const QByteArray& salt) {
    if (outLen <= 0) return {};
    QByteArray out(outLen, Qt::Uninitialized);
    EVP_PKEY_CTX* pctx = EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr);
    if (!pctx) return {};

    static constexpr unsigned char kZeroSalt32[32] = {0};
    const unsigned char* saltPtr = salt.isEmpty()
        ? kZeroSalt32
        : reinterpret_cast<const unsigned char*>(salt.constData());
    const int saltLen = salt.isEmpty() ? 32 : salt.size();

    size_t len = static_cast<size_t>(outLen);
    bool ok = EVP_PKEY_derive_init(pctx) > 0 &&
              EVP_PKEY_CTX_set_hkdf_md(pctx, EVP_sha256()) > 0 &&
              EVP_PKEY_CTX_set1_hkdf_salt(pctx, saltPtr, saltLen) > 0 &&
              EVP_PKEY_CTX_set1_hkdf_key(pctx, reinterpret_cast<const unsigned char*>(ikm.constData()), ikm.size()) > 0 &&
              (info.isEmpty() || EVP_PKEY_CTX_add1_hkdf_info(pctx, reinterpret_cast<const unsigned char*>(info.constData()), info.size()) > 0) &&
              EVP_PKEY_derive(pctx, reinterpret_cast<unsigned char*>(out.data()), &len) > 0;
    EVP_PKEY_CTX_free(pctx);
    return ok ? out : QByteArray{};
}

QByteArray WormholeEngine::derivePhaseKey(const QByteArray& masterKey,
                                          const QString& sideHex,
                                          const QString& phase) {
    const QByteArray purpose = QByteArrayLiteral("wormhole:phase:") +
                               sha256Bytes(sideHex.toLatin1()) +
                               sha256Bytes(phase.toLatin1());
    return hkdfSha256(masterKey, 32, purpose);
}

bool WormholeEngine::secretBoxSeal(const QByteArray& key32,
                                   const QByteArray& nonce24,
                                   const QByteArray& plaintext,
                                   QByteArray* outNonceAndCipher) {
    const SodiumApi& s = loadSodium();
    if (!s.ok() || key32.size() != 32 || nonce24.size() != 24 || !outNonceAndCipher)
        return false;
    QByteArray cipher(plaintext.size() + 16, Qt::Uninitialized);
    if (s.secretboxEasy(reinterpret_cast<unsigned char*>(cipher.data()),
                        reinterpret_cast<const unsigned char*>(plaintext.constData()),
                        static_cast<unsigned long long>(plaintext.size()),
                        reinterpret_cast<const unsigned char*>(nonce24.constData()),
                        reinterpret_cast<const unsigned char*>(key32.constData())) != 0) {
        return false;
    }
    *outNonceAndCipher = nonce24 + cipher;
    return true;
}

bool WormholeEngine::secretBoxOpen(const QByteArray& key32,
                                   const QByteArray& nonceAndCipher,
                                   QByteArray* outPlaintext) {
    const SodiumApi& s = loadSodium();
    if (!s.ok() || key32.size() != 32 || nonceAndCipher.size() < 40 || !outPlaintext)
        return false;
    const QByteArray nonce24 = nonceAndCipher.left(24);
    const QByteArray cipher = nonceAndCipher.mid(24);
    QByteArray plain(cipher.size() - 16, Qt::Uninitialized);
    if (s.secretboxOpenEasy(reinterpret_cast<unsigned char*>(plain.data()),
                            reinterpret_cast<const unsigned char*>(cipher.constData()),
                            static_cast<unsigned long long>(cipher.size()),
                            reinterpret_cast<const unsigned char*>(nonce24.constData()),
                            reinterpret_cast<const unsigned char*>(key32.constData())) != 0) {
        return false;
    }
    *outPlaintext = plain;
    return true;
}

bool WormholeEngine::spake2SymmetricStart(const QByteArray& password,
                                          const QByteArray& appId,
                                          QByteArray* privScalarLe32Out,
                                          QByteArray* pubMsg33Out,
                                          QString* errOut) {
    Q_UNUSED(appId);
    const SodiumApi& s = loadSodium();
    if (!s.ok()) {
        if (errOut) *errOut = QStringLiteral("libsodium unavailable for SPAKE2");
        return false;
    }
    QByteArray pwExpanded = hkdfSha256(password, 48, QByteArrayLiteral("SPAKE2 pw"));
    QByteArray pwScalarLe = bigEndianModLToLittleEndian32(pwExpanded, false);
    QByteArray xyScalarLe = bigEndianModLToLittleEndian32(randomBytes(48), true);

    unsigned char xyElem[32];
    unsigned char pwBlinding[32];
    unsigned char outElem[32];
    const bool ok =
        s.scalarmultBaseNoclamp(xyElem, reinterpret_cast<const unsigned char*>(xyScalarLe.constData())) == 0 &&
        s.scalarmultNoclamp(pwBlinding, reinterpret_cast<const unsigned char*>(pwScalarLe.constData()), kEd25519SymmetricS) == 0 &&
        s.pointAdd(outElem, xyElem, pwBlinding) == 0;
    OPENSSL_cleanse(pwExpanded.data(), static_cast<size_t>(pwExpanded.size()));
    OPENSSL_cleanse(pwScalarLe.data(), static_cast<size_t>(pwScalarLe.size()));
    OPENSSL_cleanse(xyElem, sizeof(xyElem));
    OPENSSL_cleanse(pwBlinding, sizeof(pwBlinding));
    if (!ok) {
        OPENSSL_cleanse(xyScalarLe.data(), static_cast<size_t>(xyScalarLe.size()));
        if (errOut) *errOut = QStringLiteral("SPAKE2 scalar multiplication failed");
        return false;
    }
    if (privScalarLe32Out) *privScalarLe32Out = xyScalarLe;
    OPENSSL_cleanse(xyScalarLe.data(), static_cast<size_t>(xyScalarLe.size()));
    if (pubMsg33Out) *pubMsg33Out = QByteArrayLiteral("S") + QByteArray(reinterpret_cast<const char*>(outElem), 32);
    return true;
}

bool WormholeEngine::spake2SymmetricFinish(const QByteArray& password,
                                           const QByteArray& appId,
                                           const QByteArray& privScalarLe32,
                                           const QByteArray& ourPubMsg33,
                                           const QByteArray& peerPubMsg33,
                                           QByteArray* sharedKey32Out,
                                           QString* errOut) {
    const SodiumApi& s = loadSodium();
    if (!s.ok()) {
        if (errOut) *errOut = QStringLiteral("libsodium unavailable for SPAKE2");
        return false;
    }
    if (privScalarLe32.size() != 32 || ourPubMsg33.size() != 33 || peerPubMsg33.size() != 33 ||
        ourPubMsg33[0] != 'S' || peerPubMsg33[0] != 'S') {
        if (errOut) *errOut = QStringLiteral("Invalid SPAKE2 symmetric message header or size");
        return false;
    }
    const QByteArray ourElem = ourPubMsg33.mid(1);
    const QByteArray peerElem = peerPubMsg33.mid(1);
    if (ourElem == peerElem) {
        if (errOut) *errOut = QStringLiteral("SPAKE2 reflection attack detected and rejected");
        return false;
    }
    if (s.isValidPoint(reinterpret_cast<const unsigned char*>(peerElem.constData())) != 1) {
        if (errOut) *errOut = QStringLiteral("Invalid Ed25519 subgroup element rejected");
        return false;
    }

    QByteArray pwExpanded = hkdfSha256(password, 48, QByteArrayLiteral("SPAKE2 pw"));
    QByteArray pwScalarLe = bigEndianModLToLittleEndian32(pwExpanded, false);

    unsigned char pwBlinding[32];
    unsigned char unblinded[32];
    unsigned char sharedPoint[32];
    const bool ok =
        s.scalarmultNoclamp(pwBlinding, reinterpret_cast<const unsigned char*>(pwScalarLe.constData()), kEd25519SymmetricS) == 0 &&
        s.pointSub(unblinded, reinterpret_cast<const unsigned char*>(peerElem.constData()), pwBlinding) == 0 &&
        s.scalarmultNoclamp(sharedPoint, reinterpret_cast<const unsigned char*>(privScalarLe32.constData()), unblinded) == 0;
    OPENSSL_cleanse(pwExpanded.data(), static_cast<size_t>(pwExpanded.size()));
    OPENSSL_cleanse(pwScalarLe.data(), static_cast<size_t>(pwScalarLe.size()));
    if (!ok) {
        OPENSSL_cleanse(pwBlinding, sizeof(pwBlinding));
        OPENSSL_cleanse(unblinded, sizeof(unblinded));
        OPENSSL_cleanse(sharedPoint, sizeof(sharedPoint));
        if (errOut) *errOut = QStringLiteral("SPAKE2 shared point derivation failed");
        return false;
    }

    const QByteArray firstMsg = (ourElem < peerElem) ? ourElem : peerElem;
    const QByteArray secondMsg = (ourElem < peerElem) ? peerElem : ourElem;
    QByteArray transcript;
    transcript.reserve(32 * 5);
    transcript.append(sha256Bytes(password));
    transcript.append(sha256Bytes(appId));
    transcript.append(firstMsg);
    transcript.append(secondMsg);
    transcript.append(reinterpret_cast<const char*>(sharedPoint), 32);

    if (sharedKey32Out) *sharedKey32Out = sha256Bytes(transcript);
    OPENSSL_cleanse(pwBlinding, sizeof(pwBlinding));
    OPENSSL_cleanse(unblinded, sizeof(unblinded));
    OPENSSL_cleanse(sharedPoint, sizeof(sharedPoint));
    OPENSSL_cleanse(transcript.data(), static_cast<size_t>(transcript.size()));
    return true;
}

QString WormholeEngine::stateString() const {
    switch (m_state) {
    case State::Idle: return QStringLiteral("idle");
    case State::ConnectingMailbox: return QStringLiteral("connecting_mailbox");
    case State::InvitationReady: return QStringLiteral("invitation_ready");
    case State::JoiningCode: return QStringLiteral("joining_code");
    case State::PeerAuthenticatedPending: return QStringLiteral("peer_authenticated_pending");
    case State::EstablishingTransit: return QStringLiteral("establishing_transit");
    case State::ChannelConfirmed: return QStringLiteral("channel_confirmed");
    case State::Transferring: return QStringLiteral("transferring");
    case State::Completed: return QStringLiteral("completed");
    case State::Declined: return QStringLiteral("declined");
    case State::Expired: return QStringLiteral("expired");
    case State::Cancelled: return QStringLiteral("cancelled");
    case State::Failed: return QStringLiteral("failed");
    }
    return QStringLiteral("idle");
}

bool WormholeEngine::isActive() const {
    return m_state == State::ConnectingMailbox ||
           m_state == State::InvitationReady ||
           m_state == State::JoiningCode ||
           m_state == State::PeerAuthenticatedPending ||
           m_state == State::EstablishingTransit ||
           m_state == State::ChannelConfirmed ||
           m_state == State::Transferring;
}

int WormholeEngine::expiryRemainingSec() const {
    if (m_state != State::InvitationReady || !m_expiryElapsed.isValid())
        return 0;
    const int rem = m_expiryTotalSec - static_cast<int>(m_expiryElapsed.elapsed() / 1000);
    return qMax(0, rem);
}

double WormholeEngine::speedBytesPerSec() const {
    if (m_paused || !m_transferClock.isValid() || m_bytesDone <= m_speedBaseBytes)
        return 0.0;
    const double sec = static_cast<double>(m_transferClock.elapsed()) / 1000.0;
    return sec > 0.02 ? (static_cast<double>(m_bytesDone - m_speedBaseBytes) / sec) : 0.0;
}

bool WormholeEngine::prepareSendPayload(const QStringList& localPaths, QString* errorOut) {
    QStringList valid;
    for (const QString& p : localPaths) {
        QFileInfo fi(p);
        if (fi.exists() && !fi.isSymLink())
            valid.append(fi.absoluteFilePath());
    }
    if (valid.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Select at least one local file or folder first.");
        return false;
    }

    m_offer = RemoteOfferInfo{};
    m_offer.sessionId = m_sessionId;
    m_offer.senderName = m_config->settings().deviceName;

    if (valid.size() == 1 && QFileInfo(valid.first()).isFile()) {
        QFileInfo fi(valid.first());
        m_sendPayloadPath = fi.absoluteFilePath();
        m_sendPayloadIsTempZip = false;
        m_offer.isDirectoryBundle = false;
        m_offer.primaryName = sanitizeRelOrEmpty(fi.fileName());
        m_offer.fileCount = 1;
        m_offer.transferBytes = fi.size();
        m_offer.uncompressedBytes = fi.size();
        m_offer.previewFileNames = {m_offer.primaryName};
        m_bytesTotal = fi.size();
        return true;
    }

    // Multiple files or a directory -> stage a temporary non-world-readable ZIP bundle
    QDir().mkpath(m_config->cacheDir());
    const QString zipPath = m_config->cacheDir() + QStringLiteral("/remote-bundle-%1.zip")
                                .arg(QString::fromLatin1(randomBytes(6).toHex()));
    int fCount = 0;
    qint64 rawTotal = 0;
    QStringList previews;
    if (!buildZipArchive(valid, zipPath, &fCount, &rawTotal, &previews, errorOut))
        return false;

    m_sendPayloadPath = zipPath;
    m_sendPayloadIsTempZip = true;
    m_offer.isDirectoryBundle = true;
    if (valid.size() == 1)
        m_offer.primaryName = sanitizeRelOrEmpty(QFileInfo(valid.first()).fileName());
    else
        m_offer.primaryName = QStringLiteral("ZenDrop_Share");
    if (m_offer.primaryName.isEmpty())
        m_offer.primaryName = QStringLiteral("ZenDrop_Share");
    m_offer.fileCount = fCount;
    m_offer.transferBytes = QFileInfo(zipPath).size();
    m_offer.uncompressedBytes = rawTotal;
    m_offer.previewFileNames = previews;
    m_bytesTotal = m_offer.transferBytes;
    return true;
}

bool WormholeEngine::startSendInvitation(const QStringList& localPaths, QString* errorOut, bool isTextNote) {
    if (!m_config->settings().zendropEnabled) {
        if (errorOut) *errorOut = QStringLiteral("Turn on ZenDrop before creating a remote invitation.");
        return false;
    }
    QString cryptoErr;
    if (!isCryptoAvailable(&cryptoErr)) {
        if (errorOut) *errorOut = cryptoErr;
        return false;
    }
    releaseAllResources();

    m_isSender = true;
    m_sourcePaths = localPaths;
    m_isTextNote = isTextNote;
    m_sessionId = QStringLiteral("rm-") + QString::fromLatin1(randomBytes(6).toHex());
    m_ourSide = QString::fromLatin1(randomBytes(8).toHex());
    if (!prepareSendPayload(localPaths, errorOut)) {
        releaseAllResources();
        return false;
    }

    m_state = State::ConnectingMailbox;
    m_statusDetail = QStringLiteral("Connecting to rendezvous mailbox...");
    emit stateChanged();

    if (!connectMailboxSocket(m_config->settings().remoteMailboxUrl, errorOut)) {
        releaseAllResources();
        m_state = State::Failed;
        m_lastError = errorOut ? *errorOut : QStringLiteral("Unable to connect to mailbox server");
        emit stateChanged();
        return false;
    }
    return true;
}

bool WormholeEngine::startReceiveWithCode(const QString& rawCode, QString* errorOut) {
    if (!m_config->settings().zendropEnabled) {
        if (errorOut) *errorOut = QStringLiteral("Turn on ZenDrop before joining a remote connection.");
        return false;
    }
    QString cryptoErr;
    if (!isCryptoAvailable(&cryptoErr)) {
        if (errorOut) *errorOut = cryptoErr;
        return false;
    }
    QString normCode, np;
    if (!validateCodeSyntax(rawCode, &normCode, &np, errorOut))
        return false;

    releaseAllResources();
    m_isSender = false;
    m_sessionId = QStringLiteral("rm-") + QString::fromLatin1(randomBytes(6).toHex());
    m_ourSide = QString::fromLatin1(randomBytes(8).toHex());
    m_code = normCode;
    m_nameplate = np;

    if (!spake2SymmetricStart(m_code.toUtf8(), m_appId.toUtf8(), &m_spakePrivLe32, &m_spakeOurPub33, errorOut)) {
        releaseAllResources();
        return false;
    }

    m_state = State::JoiningCode;
    m_statusDetail = QStringLiteral("Authenticating one-time invitation code...");
    emit stateChanged();

    if (!connectMailboxSocket(m_config->settings().remoteMailboxUrl, errorOut)) {
        releaseAllResources();
        m_state = State::Failed;
        m_lastError = errorOut ? *errorOut : QStringLiteral("Unable to connect to mailbox server");
        emit stateChanged();
        return false;
    }
    return true;
}

bool WormholeEngine::connectMailboxSocket(const QString& urlStr, QString* errorOut) {
    const QUrl u(urlStr.trimmed());
    const QString scheme = u.scheme().toLower();
    if ((scheme != QLatin1String("ws") && scheme != QLatin1String("wss")) || u.host().isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Invalid mailbox URL (expected ws:// or wss://).");
        return false;
    }
    const bool useTls = (scheme == QLatin1String("wss"));
    m_wsHost = u.host();
    m_wsPort = static_cast<quint16>(u.port(useTls ? 443 : 4000));
    m_wsPath = u.path().isEmpty() ? QStringLiteral("/v1") : u.path();
    if (u.hasQuery())
        m_wsPath += QLatin1Char('?') + u.query();
    m_wsUpgraded = false;
    m_wsRecvBuf.clear();

    if (useTls) {
        auto* ssl = new QSslSocket(this);
        m_wsSocket = ssl;
        connect(ssl, &QSslSocket::encrypted, this, &WormholeEngine::onWsSocketConnected);
        connect(ssl, &QSslSocket::sslErrors, this, [this](const QList<QSslError>& errs) {
            const QString msg = errs.isEmpty() ? QStringLiteral("TLS certificate error") : errs.first().errorString();
            if (isActive())
                transitionToTerminal(State::Failed, QStringLiteral("Mailbox TLS failed: ") + msg, QStringLiteral("errory"));
        });
        ssl->connectToHostEncrypted(m_wsHost, m_wsPort);
    } else {
        auto* tcp = new QTcpSocket(this);
        m_wsSocket = tcp;
        connect(tcp, &QTcpSocket::connected, this, &WormholeEngine::onWsSocketConnected);
        tcp->connectToHost(m_wsHost, m_wsPort);
    }

    connect(m_wsSocket, &QTcpSocket::readyRead, this, &WormholeEngine::onWsSocketReadyRead);
    connect(m_wsSocket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (isActive() && m_state != State::Transferring && m_state != State::ChannelConfirmed) {
            const QString err = m_wsSocket ? m_wsSocket->errorString() : QStringLiteral("Connection error");
            transitionToTerminal(State::Failed, QStringLiteral("Mailbox connection error: ") + err, QStringLiteral("errory"));
        }
    });
    m_mailboxConnectTimer.start(12000);
    return true;
}

void WormholeEngine::onWsSocketConnected() {
    if (!m_wsSocket) return;
    const QByteArray wsKey = randomBytes(16).toBase64();
    const QByteArray req =
        "GET " + m_wsPath.toUtf8() + " HTTP/1.1\r\n"
        "Host: " + m_wsHost.toUtf8() + ":" + QByteArray::number(m_wsPort) + "\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: " + wsKey + "\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "User-Agent: ZenDrop/1.1\r\n\r\n";
    m_wsSocket->write(req);
}

void WormholeEngine::onWsSocketReadyRead() {
    if (!m_wsSocket) return;
    static constexpr qsizetype kMaxWsPreUpgradeBytes = 32 * 1024;
    static constexpr qsizetype kMaxWsPostUpgradeBytes = 1024 * 1024;
    const qsizetype cap = m_wsUpgraded ? kMaxWsPostUpgradeBytes : kMaxWsPreUpgradeBytes;
    if (m_wsRecvBuf.size() + m_wsSocket->bytesAvailable() > cap) {
        transitionToTerminal(State::Failed, QStringLiteral("Mailbox control frame exceeded safety size limit."), QStringLiteral("errory"));
        return;
    }
    m_wsRecvBuf.append(m_wsSocket->readAll());

    if (!m_wsUpgraded) {
        const int hdrEnd = m_wsRecvBuf.indexOf("\r\n\r\n");
        if (hdrEnd < 0) return;
        const QByteArray hdr = m_wsRecvBuf.left(hdrEnd);
        m_wsRecvBuf.remove(0, hdrEnd + 4);
        if (!hdr.startsWith("HTTP/1.1 101")) {
            transitionToTerminal(State::Failed, QStringLiteral("Mailbox server rejected WebSocket upgrade."), QStringLiteral("errory"));
            return;
        }
        m_wsUpgraded = true;
        m_mailboxConnectTimer.stop();

        // Bind session immediately
        QJsonObject bindObj;
        bindObj[QStringLiteral("type")] = QStringLiteral("bind");
        bindObj[QStringLiteral("appid")] = m_appId;
        bindObj[QStringLiteral("side")] = m_ourSide;
        bindObj[QStringLiteral("client_version")] = QJsonArray{QStringLiteral("zendrop"), QStringLiteral("1.1.0")};
        sendWsJson(bindObj);

        if (m_isSender) {
            QJsonObject allocObj;
            allocObj[QStringLiteral("type")] = QStringLiteral("allocate");
            sendWsJson(allocObj);
        } else {
            QJsonObject claimObj;
            claimObj[QStringLiteral("type")] = QStringLiteral("claim");
            claimObj[QStringLiteral("nameplate")] = m_nameplate;
            sendWsJson(claimObj);
        }
    }

    while (m_wsSocket && m_wsRecvBuf.size() >= 2) {
        const auto* b = reinterpret_cast<const uchar*>(m_wsRecvBuf.constData());
        const quint8 opcode = b[0] & 0x0F;
        const bool masked = (b[1] & 0x80) != 0;
        quint64 payloadLen = b[1] & 0x7F;
        int offset = 2;

        if (payloadLen == 126) {
            if (m_wsRecvBuf.size() < 4) return;
            payloadLen = qFromBigEndian<quint16>(b + 2);
            offset = 4;
        } else if (payloadLen == 127) {
            if (m_wsRecvBuf.size() < 10) return;
            payloadLen = qFromBigEndian<quint64>(b + 2);
            offset = 10;
        }
        if (payloadLen > (2 * 1024 * 1024)) {
            transitionToTerminal(State::Failed, QStringLiteral("Oversized mailbox message rejected."), QStringLiteral("scary"));
            return;
        }
        const int maskBytes = masked ? 4 : 0;
        if (static_cast<quint64>(m_wsRecvBuf.size()) < static_cast<quint64>(offset + maskBytes) + payloadLen)
            return;

        uchar mask[4] = {0, 0, 0, 0};
        if (masked) {
            for (int i = 0; i < 4; ++i) mask[i] = b[offset + i];
            offset += 4;
        }
        QByteArray payload = m_wsRecvBuf.mid(offset, static_cast<int>(payloadLen));
        m_wsRecvBuf.remove(0, offset + static_cast<int>(payloadLen));
        if (masked) {
            for (int i = 0; i < payload.size(); ++i)
                payload[i] = static_cast<char>(static_cast<uchar>(payload[i]) ^ mask[i & 3]);
        }

        if (opcode == 0x8) { // Close
            if (isActive() && m_state != State::Transferring && m_state != State::ChannelConfirmed)
                transitionToTerminal(State::Failed, QStringLiteral("Mailbox server closed connection."), QStringLiteral("errory"));
            return;
        } else if (opcode == 0x9) { // Ping -> Pong
            sendWsFrame(0xA, payload);
        } else if (opcode == 0x1) { // Text JSON
            QJsonParseError perr{};
            const QJsonDocument doc = QJsonDocument::fromJson(payload, &perr);
            if (perr.error == QJsonParseError::NoError && doc.isObject())
                handleMailboxJson(doc.object());
        }
    }
}

void WormholeEngine::sendWsFrame(quint8 opcode, const QByteArray& payload) {
    if (!m_wsSocket || m_wsSocket->state() != QAbstractSocket::ConnectedState) return;
    // RFC 6455 §5.3: Client-to-server frames MUST be masked with a fresh random 32-bit key
    const QByteArray mask = randomBytes(4);
    QByteArray frame;
    frame.append(static_cast<char>(0x80 | (opcode & 0x0F)));
    const int len = payload.size();
    if (len < 126) {
        frame.append(static_cast<char>(0x80 | len));
    } else if (len <= 65535) {
        frame.append(static_cast<char>(0x80 | 126));
        quint16 be = qToBigEndian<quint16>(static_cast<quint16>(len));
        frame.append(reinterpret_cast<const char*>(&be), 2);
    } else {
        frame.append(static_cast<char>(0x80 | 127));
        quint64 be = qToBigEndian<quint64>(static_cast<quint64>(len));
        frame.append(reinterpret_cast<const char*>(&be), 8);
    }
    frame.append(mask);
    QByteArray maskedPayload(payload);
    for (int i = 0; i < maskedPayload.size(); ++i) {
        maskedPayload[i] = static_cast<char>(static_cast<uchar>(maskedPayload[i]) ^ static_cast<uchar>(mask[i & 3]));
    }
    frame.append(maskedPayload);
    m_wsSocket->write(frame);
}

void WormholeEngine::sendWsJson(const QJsonObject& obj) {
    QJsonObject o = obj;
    o[QStringLiteral("id")] = QStringLiteral("m%1").arg(++m_wsMsgSeq);
    sendWsFrame(0x1, QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void WormholeEngine::sendMailboxAdd(const QString& phase, const QByteArray& rawBody) {
    QJsonObject o;
    o[QStringLiteral("type")] = QStringLiteral("add");
    o[QStringLiteral("phase")] = phase;
    o[QStringLiteral("body")] = QString::fromLatin1(rawBody.toHex());
    sendWsJson(o);
}

void WormholeEngine::sendEncryptedPhase(const QString& phase, const QJsonObject& obj) {
    const QByteArray plain = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (!m_keyConfirmed && phase != QLatin1String("version")) {
        m_outboundPreVerifyQueue.append({phase, plain});
        return;
    }
    const QByteArray pKey = derivePhaseKey(m_masterKey32, m_ourSide, phase);
    QByteArray sealed;
    if (!secretBoxSeal(pKey, randomBytes(24), plain, &sealed)) {
        transitionToTerminal(State::Failed, QStringLiteral("Mailbox phase encryption failed."), QStringLiteral("errory"));
        return;
    }
    sendMailboxAdd(phase, sealed);
}

void WormholeEngine::handleMailboxJson(const QJsonObject& m) {
    const QString type = m.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("ack") || type == QLatin1String("welcome") || type == QLatin1String("pong") ||
        type == QLatin1String("released") || type == QLatin1String("closed")) {
        return;
    }
    if (type == QLatin1String("error")) {
        const QString errStr = m.value(QStringLiteral("error")).toString();
        if (errStr == QLatin1String("crowded")) {
            transitionToTerminal(State::Failed,
                                 QStringLiteral("This one-time invitation code has already been used or expired."),
                                 QStringLiteral("crowded"));
        } else {
            transitionToTerminal(State::Failed,
                                 QStringLiteral("Mailbox error: ") + errStr,
                                 QStringLiteral("errory"));
        }
        return;
    }
    if (type == QLatin1String("allocated")) {
        m_nameplate = m.value(QStringLiteral("nameplate")).toString();
        const int nWords = qBound(2, m_config->settings().remoteCodeWords, 4);
        m_code = m_nameplate + QLatin1Char('-') + generateWordsForBytes(randomBytes(nWords));

        QString spErr;
        if (!spake2SymmetricStart(m_code.toUtf8(), m_appId.toUtf8(), &m_spakePrivLe32, &m_spakeOurPub33, &spErr)) {
            transitionToTerminal(State::Failed, spErr, QStringLiteral("errory"));
            return;
        }
        QJsonObject claimObj;
        claimObj[QStringLiteral("type")] = QStringLiteral("claim");
        claimObj[QStringLiteral("nameplate")] = m_nameplate;
        sendWsJson(claimObj);
        return;
    }
    if (type == QLatin1String("claimed")) {
        m_mailboxId = m.value(QStringLiteral("mailbox")).toString();
        QJsonObject openObj;
        openObj[QStringLiteral("type")] = QStringLiteral("open");
        openObj[QStringLiteral("mailbox")] = m_mailboxId;
        sendWsJson(openObj);

        // Immediately post our SPAKE2 pake_v1 message
        QJsonObject pakeObj;
        pakeObj[QStringLiteral("pake_v1")] = QString::fromLatin1(m_spakeOurPub33.toHex());
        sendMailboxAdd(QStringLiteral("pake"), QJsonDocument(pakeObj).toJson(QJsonDocument::Compact));

        if (m_isSender) {
            m_expiryTotalSec = qBound(5, m_config->settings().remoteInviteExpirySec, 1800);
            m_expiryElapsed.start();
            m_expiryTimer.start(m_expiryTotalSec * 1000);
            m_state = State::InvitationReady;
            m_statusDetail = QStringLiteral("Share this one-time code with the recipient.");
            emit stateChanged();
            emit invitationCreated(m_code, m_expiryTotalSec);
        } else {
            // Receiver releases nameplate right after opening mailbox (standard Magic Wormhole etiquette)
            if (!m_nameplateReleased && !m_nameplate.isEmpty()) {
                m_nameplateReleased = true;
                QJsonObject rel;
                rel[QStringLiteral("type")] = QStringLiteral("release");
                rel[QStringLiteral("nameplate")] = m_nameplate;
                sendWsJson(rel);
            }
        }
        return;
    }
    if (type == QLatin1String("message")) {
        const QString side = m.value(QStringLiteral("side")).toString();
        if (side == m_ourSide || side.isEmpty())
            return; // Ignore server echo of our own messages
        if (m_peerSide.isEmpty())
            m_peerSide = side;
        else if (m_peerSide != side)
            return; // Ignore unexpected third-party side

        const QString phase = m.value(QStringLiteral("phase")).toString();
        const QByteArray body = QByteArray::fromHex(m.value(QStringLiteral("body")).toString().toLatin1());
        processPeerMailboxMessage(side, phase, body);
    }
}

void WormholeEngine::processPeerMailboxMessage(const QString& peerSide,
                                               const QString& phase,
                                               const QByteArray& body) {
    if (phase == QLatin1String("pake")) {
        if (m_hasMasterKey) return;
        QJsonParseError perr{};
        const QJsonDocument doc = QJsonDocument::fromJson(body, &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject() || !doc.object().contains(QStringLiteral("pake_v1"))) {
            transitionToTerminal(State::Failed, QStringLiteral("Peer sent malformed PAKE message."), QStringLiteral("scary"));
            return;
        }
        const QByteArray peerPub33 = QByteArray::fromHex(doc.object().value(QStringLiteral("pake_v1")).toString().toLatin1());
        QString spErr;
        if (!spake2SymmetricFinish(m_code.toUtf8(), m_appId.toUtf8(),
                                   m_spakePrivLe32, m_spakeOurPub33, peerPub33,
                                   &m_masterKey32, &spErr)) {
            transitionToTerminal(State::Failed, spErr, QStringLiteral("scary"));
            return;
        }
        m_hasMasterKey = true;

        // One-time nameplate has now paired both sides -> release nameplate immediately!
        m_expiryTimer.stop();
        if (!m_nameplateReleased && !m_nameplate.isEmpty()) {
            m_nameplateReleased = true;
            QJsonObject rel;
            rel[QStringLiteral("type")] = QStringLiteral("release");
            rel[QStringLiteral("nameplate")] = m_nameplate;
            sendWsJson(rel);
        }

        // Send our encrypted "version" confirmation phase
        QJsonObject zdMeta;
        zdMeta[QStringLiteral("version")] = QStringLiteral("1.1.0");
        zdMeta[QStringLiteral("device_name")] = m_config->settings().deviceName;
        if (m_isSender) {
            zdMeta[QStringLiteral("file_count")] = m_offer.fileCount;
            zdMeta[QStringLiteral("raw_bytes")] = m_offer.uncompressedBytes;
            QJsonArray pArr;
            for (const QString& fn : std::as_const(m_offer.previewFileNames)) pArr.append(fn);
            zdMeta[QStringLiteral("preview_files")] = pArr;
        }
        QJsonObject appVers;
        appVers[QStringLiteral("zendrop")] = zdMeta;
        QJsonObject verRoot;
        verRoot[QStringLiteral("app_versions")] = appVers;
        sendEncryptedPhase(QStringLiteral("version"), verRoot);

        // Process any encrypted messages that arrived ahead of pake processing
        const auto stashed = m_stashedPreKeyPeerMsgs;
        m_stashedPreKeyPeerMsgs.clear();
        for (const auto& item : stashed)
            processPeerMailboxMessage(peerSide, item.first, item.second);
        return;
    }

    if (!m_hasMasterKey) {
        m_stashedPreKeyPeerMsgs.append({phase, body});
        return;
    }

    // Decrypt authenticated phase using peer's side & phase subkey!
    const QByteArray pKey = derivePhaseKey(m_masterKey32, peerSide, phase);
    QByteArray plain;
    if (!secretBoxOpen(pKey, body, &plain)) {
        // MAC verification failed => peer entered WRONG connection code or tampered payload!
        transitionToTerminal(State::Failed,
                             QStringLiteral("Authentication failed: invalid or mismatched connection code."),
                             QStringLiteral("scary"));
        return;
    }

    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(plain, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        transitionToTerminal(State::Failed, QStringLiteral("Invalid JSON inside encrypted mailbox phase."), QStringLiteral("errory"));
        return;
    }
    const QJsonObject obj = doc.object();

    if (phase == QLatin1String("version")) {
        if (!m_keyConfirmed) {
            m_keyConfirmed = true;
            const QByteArray verifierFull = hkdfSha256(m_masterKey32, 32, QByteArrayLiteral("wormhole:verifier"));
            const QString vHex = QString::fromLatin1(verifierFull.left(3).toHex()).toUpper();
            m_verifierShort = vHex.left(3) + QLatin1Char(' ') + vHex.mid(3, 3);

            // Derive upstream-compatible Transit master key (BUG339_APPID + "/transit-key")
            m_transitKey32 = hkdfSha256(
                m_masterKey32, 32,
                QByteArrayLiteral("lothar.com/wormhole/text-or-file-xfer/transit-key"));

            const QJsonObject zd = obj.value(QStringLiteral("app_versions")).toObject().value(QStringLiteral("zendrop")).toObject();
            m_peerName = zd.value(QStringLiteral("device_name")).toString().trimmed().left(48);
            if (m_peerName.isEmpty())
                m_peerName = QStringLiteral("Remote Wormhole Peer");

            if (!m_isSender) {
                m_offer.senderName = m_peerName;
                m_offer.verifierCode = m_verifierShort;
                if (zd.contains(QStringLiteral("preview_files"))) {
                    m_offer.previewFileNames.clear();
                    for (const QJsonValue& v : zd.value(QStringLiteral("preview_files")).toArray()) {
                        const QString clean = sanitizeRelOrEmpty(v.toString());
                        if (!clean.isEmpty()) m_offer.previewFileNames.append(clean);
                    }
                }
            }

            // Drain any queued outbound application messages
            const auto q = m_outboundPreVerifyQueue;
            m_outboundPreVerifyQueue.clear();
            for (const auto& item : q) {
                const QByteArray outKey = derivePhaseKey(m_masterKey32, m_ourSide, item.first);
                QByteArray sealed;
                if (secretBoxSeal(outKey, randomBytes(24), item.second, &sealed))
                    sendMailboxAdd(item.first, sealed);
            }

            if (m_isSender) {
                // Sender prepares local Direct P2P listener (if enabled) and sends encrypted "0" (transit) + "1" (offer)
                QJsonObject transitMsg;
                transitMsg[QStringLiteral("transit")] = buildOurTransitDict();
                sendEncryptedPhase(QString::number(m_nextTxAppPhase++), transitMsg);

                QJsonObject offerInner;
                if (!m_offer.isDirectoryBundle) {
                    QJsonObject fObj;
                    fObj[QStringLiteral("filename")] = m_offer.primaryName;
                    fObj[QStringLiteral("filesize")] = m_offer.transferBytes;
                    offerInner[QStringLiteral("file")] = fObj;
                } else {
                    QJsonObject dObj;
                    dObj[QStringLiteral("mode")] = QStringLiteral("zipfile/deflated");
                    dObj[QStringLiteral("dirname")] = m_offer.primaryName;
                    dObj[QStringLiteral("zipsize")] = m_offer.transferBytes;
                    dObj[QStringLiteral("numbytes")] = m_offer.uncompressedBytes;
                    dObj[QStringLiteral("numfiles")] = m_offer.fileCount;
                    offerInner[QStringLiteral("directory")] = dObj;
                }
                QJsonObject offerMsg;
                offerMsg[QStringLiteral("offer")] = offerInner;
                sendEncryptedPhase(QString::number(m_nextTxAppPhase++), offerMsg);

                // PROTOCOL EVENT 1 (SENDER): Mutual PAKE authentication succeeded -> trigger Sender frosted ripple & pending panel!
                m_state = State::PeerAuthenticatedPending;
                m_statusDetail = QStringLiteral("Authenticated with %1 · Waiting for recipient approval...").arg(m_peerName);
                emit stateChanged();
                if (!m_senderAuthEmitted) {
                    m_senderAuthEmitted = true;
                    emit senderPeerAuthenticated(m_sessionId, m_peerName, m_verifierShort,
                                                 m_offer.fileCount, m_offer.uncompressedBytes,
                                                 m_offer.previewFileNames);
                }
            }
        }
        drainOrderedPeerAppPhases();
        return;
    }

    bool numOk = false;
    const int phaseNum = phase.toInt(&numOk);
    if (numOk && phaseNum >= 0 && phaseNum < 64) {
        m_pendingRxAppPhases.insert(phaseNum, plain);
        if (m_keyConfirmed)
            drainOrderedPeerAppPhases();
    }
}

void WormholeEngine::drainOrderedPeerAppPhases() {
    while (m_pendingRxAppPhases.contains(m_nextRxAppPhase)) {
        const QByteArray plain = m_pendingRxAppPhases.take(m_nextRxAppPhase++);
        QJsonParseError perr{};
        const QJsonDocument doc = QJsonDocument::fromJson(plain, &perr);
        if (perr.error == QJsonParseError::NoError && doc.isObject())
            handleDecryptedPeerAppJson(doc.object());
    }
}

void WormholeEngine::handleDecryptedPeerAppJson(const QJsonObject& obj) {
    if (obj.contains(QStringLiteral("error"))) {
        const QString errMsg = obj.value(QStringLiteral("error")).toString();
        if (errMsg.contains(QLatin1String("declined"), Qt::CaseInsensitive) ||
            errMsg.contains(QLatin1String("rejected"), Qt::CaseInsensitive)) {
            transitionToTerminal(State::Declined, QStringLiteral("Recipient declined the transfer request."), QStringLiteral("lonely"));
        } else {
            transitionToTerminal(State::Failed, QStringLiteral("Remote peer error: ") + errMsg, QStringLiteral("errory"));
        }
        return;
    }

    if (obj.contains(QStringLiteral("transit"))) {
        parsePeerTransitDict(obj.value(QStringLiteral("transit")).toObject());
    }

    if (!m_isSender && obj.contains(QStringLiteral("offer"))) {
        const QJsonObject off = obj.value(QStringLiteral("offer")).toObject();
        m_offer.sessionId = m_sessionId;
        if (m_offer.senderName.isEmpty())
            m_offer.senderName = m_peerName.isEmpty() ? QStringLiteral("Remote Peer") : m_peerName;
        m_offer.verifierCode = m_verifierShort;

        if (off.contains(QStringLiteral("file"))) {
            const QJsonObject fo = off.value(QStringLiteral("file")).toObject();
            const QString cleanName = sanitizeRelOrEmpty(fo.value(QStringLiteral("filename")).toString());
            const qint64 fsz = static_cast<qint64>(fo.value(QStringLiteral("filesize")).toDouble(-1));
            static constexpr qint64 kMaxRemoteSingleBytes = 64LL * 1024 * 1024 * 1024;
            if (cleanName.isEmpty() || fsz < 0 || fsz > kMaxRemoteSingleBytes) {
                transitionToTerminal(State::Failed, QStringLiteral("Rejected unsafe or oversized remote file offer."), QStringLiteral("scary"));
                return;
            }
            m_offer.isDirectoryBundle = false;
            m_offer.primaryName = cleanName;
            m_offer.fileCount = 1;
            m_offer.transferBytes = fsz;
            m_offer.uncompressedBytes = fsz;
            if (m_offer.previewFileNames.isEmpty())
                m_offer.previewFileNames = {cleanName};
            m_bytesTotal = fsz;
        } else if (off.contains(QStringLiteral("directory"))) {
            const QJsonObject dObj = off.value(QStringLiteral("directory")).toObject();
            const QString cleanDir = sanitizeRelOrEmpty(dObj.value(QStringLiteral("dirname")).toString());
            const qint64 zsz = static_cast<qint64>(dObj.value(QStringLiteral("zipsize")).toDouble(-1));
            const qint64 rawSz = static_cast<qint64>(dObj.value(QStringLiteral("numbytes")).toDouble(zsz));
            const int nFiles = qMax(1, dObj.value(QStringLiteral("numfiles")).toInt(1));
            static constexpr qint64 kMaxRemoteBundleZipBytes = 512LL * 1024 * 1024;
            static constexpr qint64 kMaxRemoteBundleRawBytes = 2LL * 1024 * 1024 * 1024;
            if (cleanDir.isEmpty() || zsz < 0 || zsz > kMaxRemoteBundleZipBytes ||
                rawSz < 0 || rawSz > kMaxRemoteBundleRawBytes || nFiles > SafeFs::kMaxSelectionEntries) {
                transitionToTerminal(State::Failed, QStringLiteral("Rejected unsafe or oversized remote directory offer."), QStringLiteral("scary"));
                return;
            }
            m_offer.isDirectoryBundle = true;
            m_offer.primaryName = cleanDir;
            m_offer.fileCount = nFiles;
            m_offer.transferBytes = zsz;
            m_offer.uncompressedBytes = rawSz;
            if (m_offer.previewFileNames.isEmpty())
                m_offer.previewFileNames = {cleanDir + QStringLiteral("/")};
            m_bytesTotal = zsz;
        } else {
            transitionToTerminal(State::Failed, QStringLiteral("Unsupported remote offer payload (only file/directory transfers are permitted)."), QStringLiteral("errory"));
            return;
        }

        // PROTOCOL EVENT 1 (RECEIVER): PAKE + Offer authenticated -> trigger Receiver frosted ripple & Top-Center Acceptance Panel!
        m_state = State::PeerAuthenticatedPending;
        m_statusDetail = QStringLiteral("Incoming request from %1 · Review and accept to connect.").arg(m_offer.senderName);
        emit stateChanged();
        if (!m_offerEmittedToUi) {
            m_offerEmittedToUi = true;
            emit receiverOfferAuthenticated(m_offer);
        }
    }

    if (m_isSender && obj.contains(QStringLiteral("answer"))) {
        const QJsonObject ans = obj.value(QStringLiteral("answer")).toObject();
        if (ans.value(QStringLiteral("file_ack")).toString() == QLatin1String("ok")) {
            startTransitEstablishment();
        } else {
            transitionToTerminal(State::Declined, QStringLiteral("Recipient declined the file transfer."), QStringLiteral("lonely"));
        }
    }
}

QJsonObject WormholeEngine::buildOurTransitDict() {
    const AppSettings cfg = m_config->settings();
    QJsonArray abilities;
    QJsonArray hints;

    if (cfg.remoteAllowDirectP2p) {
        abilities.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("direct-tcp-v1")}});
        if (!m_directListener) {
            m_directListener = new QTcpServer(this);
            m_directListener->listen(QHostAddress::AnyIPv4, 0);
            connect(m_directListener, &QTcpServer::newConnection, this, [this]() {
                while (m_directListener && m_directListener->hasPendingConnections()) {
                    QTcpSocket* s = m_directListener->nextPendingConnection();
                    s->setParent(this); // Detach from QTcpServer lifetime so closing listener preserves winning socket!
                    if (m_winner) {
                        s->abort();
                        s->deleteLater();
                    } else {
                        attachTransitSocket(s, false, QStringLiteral("Direct P2P (inbound)"));
                    }
                }
            });
        }
        const int port = m_directListener->isListening() ? m_directListener->serverPort() : 0;
        if (port > 0) {
            const auto addrs = QNetworkInterface::allAddresses();
            for (const QHostAddress& a : addrs) {
                if (a.protocol() != QAbstractSocket::IPv4Protocol) continue;
                QJsonObject h;
                h[QStringLiteral("type")] = QStringLiteral("direct-tcp-v1");
                h[QStringLiteral("hostname")] = a.toString();
                h[QStringLiteral("port")] = port;
                h[QStringLiteral("priority")] = a.isLoopback() ? 0.5 : 2.0;
                hints.append(h);
            }
        }
    }

    if (cfg.remoteAllowRelayFallback && !cfg.remoteTransitRelay.trimmed().isEmpty()) {
        abilities.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("relay-v1")}});
        QString spec = cfg.remoteTransitRelay.trimmed();
        if (spec.startsWith(QLatin1String("tcp:")))
            spec.remove(0, 4);
        const int colon = spec.lastIndexOf(QLatin1Char(':'));
        if (colon > 0) {
            const QString rHost = spec.left(colon);
            const int rPort = spec.mid(colon + 1).toInt();
            if (!rHost.isEmpty() && rPort > 0 && rPort <= 65535) {
                m_relayHints.append(EndpointHint{rHost, static_cast<quint16>(rPort), true});
                QJsonObject rhInner;
                rhInner[QStringLiteral("type")] = QStringLiteral("direct-tcp-v1");
                rhInner[QStringLiteral("hostname")] = rHost;
                rhInner[QStringLiteral("port")] = rPort;
                rhInner[QStringLiteral("priority")] = 0.0;
                QJsonObject rh;
                rh[QStringLiteral("type")] = QStringLiteral("relay-v1");
                rh[QStringLiteral("hints")] = QJsonArray{rhInner};
                hints.append(rh);
            }
        }
    }

    QJsonObject t;
    t[QStringLiteral("abilities-v1")] = abilities;
    t[QStringLiteral("hints-v1")] = hints;
    return t;
}

void WormholeEngine::parsePeerTransitDict(const QJsonObject& transitObj) {
    const AppSettings cfg = m_config->settings();
    const QJsonArray hints = transitObj.value(QStringLiteral("hints-v1")).toArray();
    for (const QJsonValue& v : hints) {
        const QJsonObject h = v.toObject();
        const QString hType = h.value(QStringLiteral("type")).toString();
        if (hType == QLatin1String("direct-tcp-v1") && cfg.remoteAllowDirectP2p) {
            const QString host = h.value(QStringLiteral("hostname")).toString();
            const int port = h.value(QStringLiteral("port")).toInt();
            if (!host.isEmpty() && port > 0 && port <= 65535)
                m_peerDirectHints.append(EndpointHint{host, static_cast<quint16>(port), false});
        } else if (hType == QLatin1String("relay-v1") && cfg.remoteAllowRelayFallback) {
            for (const QJsonValue& rv : h.value(QStringLiteral("hints")).toArray()) {
                const QJsonObject ro = rv.toObject();
                const QString host = ro.value(QStringLiteral("hostname")).toString();
                const int port = ro.value(QStringLiteral("port")).toInt();
                if (!host.isEmpty() && port > 0 && port <= 65535) {
                    bool exists = false;
                    for (const auto& ex : std::as_const(m_relayHints)) {
                        if (ex.host == host && ex.port == port) { exists = true; break; }
                    }
                    if (!exists)
                        m_relayHints.append(EndpointHint{host, static_cast<quint16>(port), true});
                }
            }
        }
    }
}

void WormholeEngine::acceptIncomingOffer(const QString& conflictPolicy) {
    if (m_isSender || m_state != State::PeerAuthenticatedPending)
        return;

    m_conflictPolicy = conflictPolicy.isEmpty() ? m_config->settings().conflictPolicy : conflictPolicy;

    // Pre-check destination directory & free disk space before committing
    const QString recvBase = m_config->settings().receiveDir;
    QDir().mkpath(recvBase);
    qint64 availBytes = 0;
    if (!SafeFs::checkDiskSpace(recvBase, m_offer.uncompressedBytes + m_offer.transferBytes, &availBytes)) {
        QJsonObject errObj;
        errObj[QStringLiteral("error")] = QStringLiteral("Insufficient disk space on recipient");
        sendEncryptedPhase(QString::number(m_nextTxAppPhase++), errObj);
        transitionToTerminal(State::Failed, QStringLiteral("Insufficient disk space in Receive folder."), QStringLiteral("errory"));
        return;
    }

    QJsonObject transitMsg;
    transitMsg[QStringLiteral("transit")] = buildOurTransitDict();
    sendEncryptedPhase(QString::number(m_nextTxAppPhase++), transitMsg);

    QJsonObject ansInner;
    ansInner[QStringLiteral("file_ack")] = QStringLiteral("ok");
    QJsonObject ansMsg;
    ansMsg[QStringLiteral("answer")] = ansInner;
    sendEncryptedPhase(QString::number(m_nextTxAppPhase++), ansMsg);

    startTransitEstablishment();
}

void WormholeEngine::declineIncomingOffer() {
    if (m_isSender || m_state != State::PeerAuthenticatedPending)
        return;
    QJsonObject errObj;
    errObj[QStringLiteral("error")] = QStringLiteral("Transfer declined by recipient");
    sendEncryptedPhase(QString::number(m_nextTxAppPhase++), errObj);
    transitionToTerminal(State::Declined, QStringLiteral("Declined incoming remote transfer."), QStringLiteral("lonely"));
}

void WormholeEngine::startTransitEstablishment() {
    if (m_state == State::EstablishingTransit || m_winner)
        return;
    m_state = State::EstablishingTransit;
    m_statusDetail = QStringLiteral("Establishing encrypted data channel...");
    emit stateChanged();

    m_transitTimeoutTimer.start(15000);
    if (!m_peerDirectHints.isEmpty() && m_config->settings().remoteAllowDirectP2p) {
        launchDirectTransitAttempts();
        // Give Direct P2P a 180 ms head-start before firing the relay fallback
        if (!m_relayHints.isEmpty() && m_config->settings().remoteAllowRelayFallback)
            m_relayDelayTimer.start(180);
    } else if (!m_relayHints.isEmpty() && m_config->settings().remoteAllowRelayFallback) {
        launchRelayTransitAttempts();
    } else if (!m_directListener || !m_directListener->isListening()) {
        transitionToTerminal(State::Failed,
                             QStringLiteral("No direct P2P or transit relay endpoints available."),
                             QStringLiteral("errory"));
    }
}

void WormholeEngine::launchDirectTransitAttempts() {
    for (const EndpointHint& h : std::as_const(m_peerDirectHints)) {
        auto* s = new QTcpSocket(this);
        attachTransitSocket(s, false, QStringLiteral("Direct P2P"));
        s->connectToHost(h.host, h.port);
    }
}

void WormholeEngine::launchRelayTransitAttempts() {
    for (const EndpointHint& h : std::as_const(m_relayHints)) {
        auto* s = new QTcpSocket(this);
        attachTransitSocket(s, true, QStringLiteral("Encrypted Relay"));
        s->connectToHost(h.host, h.port);
    }
}

void WormholeEngine::attachTransitSocket(QTcpSocket* sock, bool isRelay, const QString& desc) {
    Q_UNUSED(desc);
    auto* cand = new TransitCandidate();
    cand->socket = sock;
    cand->isRelay = isRelay;
    cand->description = isRelay ? QStringLiteral("Encrypted Relay") : QStringLiteral("Direct P2P");
    cand->step = isRelay ? QStringLiteral("relay") : QStringLiteral("handshake");
    m_candidates.append(cand);

    auto sendInitialBytes = [this, cand]() {
        if (!cand->socket || m_winner) return;
        if (cand->isRelay) {
            const QByteArray tok = hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_relay_token")).toHex();
            const QByteArray cmd = "please relay " + tok + " for side " + m_ourSide.toLatin1() + "\n";
            cand->socket->write(cmd);
        } else {
            const QByteArray hs = m_isSender
                ? ("transit sender " + hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_sender")).toHex() + " ready\n\n")
                : ("transit receiver " + hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_receiver")).toHex() + " ready\n\n");
            cand->socket->write(hs);
        }
    };

    if (sock->state() == QAbstractSocket::ConnectedState) {
        sendInitialBytes();
    } else {
        connect(sock, &QTcpSocket::connected, this, sendInitialBytes);
    }

    connect(sock, &QTcpSocket::readyRead, this, [this, cand]() {
        if (cand == m_winner)
            onWinningTransitReadyRead();
        else
            onTransitCandidateReadyRead(cand);
    });

    if (sock->bytesAvailable() > 0) {
        QTimer::singleShot(0, this, [this, cand]() {
            if (!m_candidates.contains(cand) || !cand->socket)
                return;
            if (cand == m_winner)
                onWinningTransitReadyRead();
            else
                onTransitCandidateReadyRead(cand);
        });
    }

    connect(sock, &QTcpSocket::disconnected, this, [this, cand]() {
        if (cand == m_winner && (m_state == State::Transferring || m_state == State::ChannelConfirmed)) {
            if (!m_isSender && m_bytesDone < m_bytesTotal) {
                transitionToTerminal(State::Failed,
                                     QStringLiteral("Network connection interrupted during encrypted remote transfer."),
                                     QStringLiteral("errory"));
            } else if (m_isSender) {
                transitionToTerminal(State::Failed,
                                     QStringLiteral("Network connection lost before recipient SHA-256 verification completed."),
                                     QStringLiteral("errory"));
            }
        }
    });
}

void WormholeEngine::onTransitCandidateReadyRead(TransitCandidate* cand) {
    if (!cand || !cand->socket || m_winner) return;
    cand->recvBuf.append(cand->socket->readAll());

    if (cand->step == QLatin1String("relay")) {
        if (cand->recvBuf.size() < 3) return;
        if (!cand->recvBuf.startsWith("ok\n")) {
            cand->step = QStringLiteral("closed");
            cand->socket->abort();
            return;
        }
        cand->recvBuf.remove(0, 3);
        cand->step = QStringLiteral("handshake");
        const QByteArray hs = m_isSender
            ? ("transit sender " + hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_sender")).toHex() + " ready\n\n")
            : ("transit receiver " + hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_receiver")).toHex() + " ready\n\n");
        cand->socket->write(hs);
    }

    if (cand->step == QLatin1String("handshake")) {
        const QByteArray expectedPeerHs = m_isSender
            ? ("transit receiver " + hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_receiver")).toHex() + " ready\n\n")
            : ("transit sender " + hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_sender")).toHex() + " ready\n\n");

        const int cmpLen = qMin(cand->recvBuf.size(), expectedPeerHs.size());
        if (cand->recvBuf.left(cmpLen) != expectedPeerHs.left(cmpLen)) {
            cand->step = QStringLiteral("closed");
            cand->socket->abort();
            return;
        }
        if (cand->recvBuf.size() < expectedPeerHs.size())
            return;
        cand->recvBuf.remove(0, expectedPeerHs.size());

        if (m_isSender) {
            cand->socket->write("go\n");
            promoteWinningTransit(cand);
            return;
        } else {
            cand->step = QStringLiteral("wait_go");
        }
    }

    if (cand->step == QLatin1String("wait_go")) {
        if (cand->recvBuf.startsWith("nevermind\n")) {
            cand->step = QStringLiteral("closed");
            cand->socket->disconnectFromHost();
            return;
        }
        if (cand->recvBuf.size() < 3) return;
        if (!cand->recvBuf.startsWith("go\n")) {
            cand->step = QStringLiteral("closed");
            cand->socket->abort();
            return;
        }
        cand->recvBuf.remove(0, 3);
        promoteWinningTransit(cand);
    }
}

void WormholeEngine::promoteWinningTransit(TransitCandidate* winner) {
    if (m_winner || !winner || !winner->socket) return;
    m_winner = winner;
    m_winner->step = QStringLiteral("records");
    m_recordRecvBuf = m_winner->recvBuf;
    m_winner->recvBuf.clear();

    m_relayDelayTimer.stop();
    m_transitTimeoutTimer.stop();
    if (m_directListener) {
        m_directListener->close();
        m_directListener->deleteLater();
        m_directListener = nullptr;
    }

    // Politely close all losing parallel candidate sockets
    const QList<TransitCandidate*> allCands = m_candidates;
    for (TransitCandidate* c : allCands) {
        if (c && c != m_winner && c->socket) {
            if (m_isSender && c->step == QLatin1String("handshake"))
                c->socket->write("nevermind\n");
            c->socket->disconnect(this);
            c->socket->abort();
            c->socket->deleteLater();
            c->socket = nullptr;
        }
    }

    const QByteArray senderRecKey = hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_record_sender_key"));
    const QByteArray receiverRecKey = hkdfSha256(m_transitKey32, 32, QByteArrayLiteral("transit_record_receiver_key"));
    m_txRecordKey32 = m_isSender ? senderRecKey : receiverRecKey;
    m_rxRecordKey32 = m_isSender ? receiverRecKey : senderRecKey;
    m_txRecordNonce = 0;
    m_rxExpectedNonce = 0;

    m_transportMode = m_winner->description;
    m_state = State::ChannelConfirmed;
    m_statusDetail = QStringLiteral("Confirmed %1 channel with %2").arg(m_transportMode, m_peerName);
    emit stateChanged();

    // PROTOCOL EVENT 2 (BOTH ENDPOINTS): Authenticated transfer channel confirmed!
    // Triggers confirmation ripple + smooth upward panel retraction on BOTH sender and receiver,
    // and ONLY THEN begins authorized file streaming!
    emit connectionConfirmed(m_sessionId, m_peerName, m_transportMode);

    beginAuthenticatedDataStream();
}

void WormholeEngine::beginAuthenticatedDataStream() {
    if (!m_winner || !m_winner->socket) return;
    if (m_shaCtx) EVP_MD_CTX_free(m_shaCtx);
    m_shaCtx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(m_shaCtx, EVP_sha256(), nullptr);
    m_bytesDone = 0;
    m_speedBaseBytes = 0;
    m_paused = false;
    m_transferClock.start();
    m_state = State::Transferring;
    emit stateChanged();

    if (m_isSender) {
        m_streamFile.setFileName(m_sendPayloadPath);
        if (!m_streamFile.open(QIODevice::ReadOnly)) {
            transitionToTerminal(State::Failed, QStringLiteral("Cannot open staged source file for streaming."), QStringLiteral("errory"));
            return;
        }
        connect(m_winner->socket, &QTcpSocket::bytesWritten, this, [this](qint64) {
            if (m_state == State::Transferring && m_isSender && !m_waitingFinalAck)
                pumpNextSendRecord();
        });
        if (m_bytesTotal == 0) {
            unsigned char digest[32];
            unsigned int dlen = 0;
            EVP_DigestFinal_ex(m_shaCtx, digest, &dlen);
            m_computedStreamShaHex = QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(digest), 32).toHex());
            m_waitingFinalAck = true;
        } else {
            pumpNextSendRecord();
        }
    } else {
        const QString recvBase = m_config->settings().receiveDir;
        const QString tmpDir = recvBase + QStringLiteral("/.zendrop-tmp");
        QDir().mkpath(tmpDir);
        ::chmod(QFile::encodeName(tmpDir).constData(), 0700);
        m_recvPartPath = tmpDir + QStringLiteral("/%1.part").arg(m_sessionId);

        const int fd = ::open(QFile::encodeName(m_recvPartPath).constData(),
                              O_CREAT | O_WRONLY | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0 || !m_streamFile.open(fd, QIODevice::WriteOnly, QFileDevice::AutoCloseHandle)) {
            if (fd >= 0) ::close(fd);
            transitionToTerminal(State::Failed, QStringLiteral("Failed to create safe temporary receive file."), QStringLiteral("errory"));
            return;
        }
        if (m_bytesTotal == 0) {
            QString finalPath, shaHex, err;
            if (!finalizeReceivedPayload(&finalPath, &shaHex, &err)) {
                transitionToTerminal(State::Failed, err, QStringLiteral("errory"));
                return;
            }
            QJsonObject ack;
            ack[QStringLiteral("ack")] = QStringLiteral("ok");
            ack[QStringLiteral("sha256")] = shaHex;
            sendTransitRecord(QJsonDocument(ack).toJson(QJsonDocument::Compact));
            m_winner->socket->flush();
            emit transferSucceeded(m_sessionId, false, m_offer.senderName, m_offer.primaryName,
                                   m_offer.fileCount, m_offer.uncompressedBytes, shaHex, finalPath, m_transportMode);
            transitionToTerminal(State::Completed, QStringLiteral("Remote receive verified."), QStringLiteral("happy"));
            return;
        }
        if (!m_recordRecvBuf.isEmpty())
            onWinningTransitReadyRead();
    }
}

void WormholeEngine::sendTransitRecord(const QByteArray& plaintext) {
    if (!m_winner || !m_winner->socket) return;
    QByteArray nonce24(24, '\0');
    quint64 beNonce = qToBigEndian<quint64>(m_txRecordNonce++);
    std::memcpy(nonce24.data() + 16, &beNonce, 8);

    QByteArray sealed;
    if (!secretBoxSeal(m_txRecordKey32, nonce24, plaintext, &sealed)) {
        transitionToTerminal(State::Failed, QStringLiteral("Transit record encryption failed."), QStringLiteral("errory"));
        return;
    }
    if (m_testCorruptByte && sealed.size() > 30) {
        sealed[28] = static_cast<char>(sealed[28] ^ 0xFF); // Fault-injection test hook
    }
    const quint32 beLen = qToBigEndian<quint32>(static_cast<quint32>(sealed.size()));
    m_winner->socket->write(reinterpret_cast<const char*>(&beLen), 4);
    m_winner->socket->write(sealed);
}

void WormholeEngine::pumpNextSendRecord() {
    if (m_paused || !m_winner || !m_winner->socket || m_waitingFinalAck || m_state != State::Transferring)
        return;

    while (!m_paused && m_winner && m_winner->socket &&
           m_winner->socket->bytesToWrite() < kMaxSocketBackpressure &&
           m_streamFile.isOpen() && !m_streamFile.atEnd()) {
        const QByteArray chunk = m_streamFile.read(kTransitChunkBytes);
        if (chunk.isEmpty()) break;
        EVP_DigestUpdate(m_shaCtx, chunk.constData(), static_cast<size_t>(chunk.size()));
        sendTransitRecord(chunk);
        if (!m_winner || !m_winner->socket || m_state != State::Transferring) return;
        m_bytesDone += chunk.size();
        emit progressUpdated(m_bytesDone, m_bytesTotal, speedBytesPerSec());
        if (!m_winner || !m_winner->socket || m_state != State::Transferring) return;
    }

    if (!m_winner || !m_winner->socket || m_state != State::Transferring)
        return;

    if (m_streamFile.isOpen() && m_streamFile.atEnd() && !m_waitingFinalAck) {
        m_streamFile.close();
        unsigned char digest[32];
        unsigned int dlen = 0;
        EVP_DigestFinal_ex(m_shaCtx, digest, &dlen);
        m_computedStreamShaHex = QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(digest), 32).toHex());
        m_waitingFinalAck = true;
        m_statusDetail = QStringLiteral("Awaiting recipient SHA-256 verification...");
        emit stateChanged();
    }
}

void WormholeEngine::onWinningTransitReadyRead() {
    if (!m_winner || !m_winner->socket) return;
    if (!m_isSender && m_paused) return; // Hold unread ciphertext in bounded TCP receive window during live pause
    m_recordRecvBuf.append(m_winner->socket->readAll());

    while ((!m_paused || m_isSender) && m_winner && m_recordRecvBuf.size() >= 4) {
        const quint32 recLen = qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(m_recordRecvBuf.constData()));
        if (recLen < 40 || recLen > (512 * 1024)) {
            transitionToTerminal(State::Failed, QStringLiteral("Invalid or corrupted transit record frame length."), QStringLiteral("scary"));
            return;
        }
        if (static_cast<quint32>(m_recordRecvBuf.size()) < 4 + recLen)
            return;

        const QByteArray encrypted = m_recordRecvBuf.mid(4, static_cast<int>(recLen));
        m_recordRecvBuf.remove(0, 4 + static_cast<int>(recLen));

        // Verify strict sequential big-endian 24-byte nonce (first 16 bytes 0, last 8 bytes counter)
        bool prefixZero = true;
        for (int i = 0; i < 16; ++i) {
            if (encrypted[i] != '\0') { prefixZero = false; break; }
        }
        const quint64 gotNonce = qFromBigEndian<quint64>(reinterpret_cast<const uchar*>(encrypted.constData() + 16));
        if (!prefixZero || gotNonce != m_rxExpectedNonce) {
            transitionToTerminal(State::Failed, QStringLiteral("Out-of-order or replayed transit record rejected."), QStringLiteral("scary"));
            return;
        }
        ++m_rxExpectedNonce;

        QByteArray plain;
        if (!secretBoxOpen(m_rxRecordKey32, encrypted, &plain)) {
            const QString errMsg = QStringLiteral("Transit authenticated encryption MAC verification failed.");
            QTimer::singleShot(0, this, [this, errMsg]() {
                if (isActive())
                    transitionToTerminal(State::Failed, errMsg, QStringLiteral("scary"));
            });
            return;
        }
        handleInboundTransitRecord(plain);
        if (m_state != State::Transferring) return;
    }
}

void WormholeEngine::handleInboundTransitRecord(const QByteArray& plaintext) {
    if (m_isSender) {
        QJsonParseError perr{};
        const QJsonDocument doc = QJsonDocument::fromJson(plaintext, &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
            transitionToTerminal(State::Failed, QStringLiteral("Invalid final acknowledgment from recipient."), QStringLiteral("errory"));
            return;
        }
        const QJsonObject ack = doc.object();
        if (ack.value(QStringLiteral("ack")).toString() != QLatin1String("ok")) {
            transitionToTerminal(State::Failed, QStringLiteral("Recipient reported transfer failure."), QStringLiteral("errory"));
            return;
        }
        const QString remoteSha = ack.value(QStringLiteral("sha256")).toString().toLower();
        if (!remoteSha.isEmpty() && remoteSha != m_computedStreamShaHex) {
            transitionToTerminal(State::Failed, QStringLiteral("End-to-end SHA-256 verification mismatch reported by recipient!"), QStringLiteral("scary"));
            return;
        }
        emit transferSucceeded(m_sessionId, true, m_peerName, m_offer.primaryName,
                               m_offer.fileCount, m_offer.uncompressedBytes,
                               m_computedStreamShaHex, m_sendPayloadPath, m_transportMode);
        transitionToTerminal(State::Completed, QStringLiteral("Remote transfer verified end-to-end (SHA-256)."), QStringLiteral("happy"));
        return;
    }

    // Receiver streaming encrypted payload chunks
    if (m_bytesDone + plaintext.size() > m_bytesTotal) {
        transitionToTerminal(State::Failed, QStringLiteral("Remote sender exceeded declared payload size."), QStringLiteral("scary"));
        return;
    }
    if (m_streamFile.write(plaintext) != plaintext.size()) {
        transitionToTerminal(State::Failed, QStringLiteral("Local disk write failed during remote receive."), QStringLiteral("errory"));
        return;
    }
    EVP_DigestUpdate(m_shaCtx, plaintext.constData(), static_cast<size_t>(plaintext.size()));
    m_bytesDone += plaintext.size();
    emit progressUpdated(m_bytesDone, m_bytesTotal, speedBytesPerSec());

    if (m_bytesDone == m_bytesTotal) {
        QString finalPath, shaHex, err;
        if (!finalizeReceivedPayload(&finalPath, &shaHex, &err)) {
            QJsonObject nack;
            nack[QStringLiteral("ack")] = QStringLiteral("failed");
            nack[QStringLiteral("error")] = err;
            sendTransitRecord(QJsonDocument(nack).toJson(QJsonDocument::Compact));
            transitionToTerminal(State::Failed, err, QStringLiteral("errory"));
            return;
        }
        QJsonObject ack;
        ack[QStringLiteral("ack")] = QStringLiteral("ok");
        ack[QStringLiteral("sha256")] = shaHex;
        sendTransitRecord(QJsonDocument(ack).toJson(QJsonDocument::Compact));
        if (m_winner && m_winner->socket)
            m_winner->socket->flush();

        emit transferSucceeded(m_sessionId, false, m_offer.senderName, m_offer.primaryName,
                               m_offer.fileCount, m_offer.uncompressedBytes, shaHex, finalPath, m_transportMode);
        transitionToTerminal(State::Completed, QStringLiteral("Remote receive verified end-to-end (SHA-256)."), QStringLiteral("happy"));
    }
}

bool WormholeEngine::finalizeReceivedPayload(QString* finalDestOut, QString* shaHexOut, QString* errOut) {
    m_streamFile.flush();
    ::fsync(m_streamFile.handle());
    m_streamFile.close();

    unsigned char digest[32];
    unsigned int dlen = 0;
    EVP_DigestFinal_ex(m_shaCtx, digest, &dlen);
    const QString shaHex = QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(digest), 32).toHex());
    m_computedStreamShaHex = shaHex;
    if (shaHexOut) *shaHexOut = shaHex;

    const QString recvBase = m_config->settings().receiveDir;
    QDir().mkpath(recvBase);
    if (QFileInfo(recvBase).isSymLink()) {
        if (errOut) *errOut = QStringLiteral("Receive directory cannot be a symlink");
        return false;
    }

    if (!m_offer.isDirectoryBundle) {
        QString resolvedTarget;
        if (!SafeFs::resolveSafeDestination(recvBase, m_offer.primaryName, &resolvedTarget, errOut))
            return false;
        const QString relParent = QFileInfo(m_offer.primaryName).path();
        if (relParent != QLatin1String(".") && !relParent.isEmpty()) {
            if (!SafeFs::ensureSafeDirectoryNoSymlinks(recvBase, relParent, errOut))
                return false;
        }
        bool skipped = false;
        const QString finalFile = SafeFs::resolveConflictPath(resolvedTarget, m_conflictPolicy, &skipped);
        if (skipped) {
            QFile::remove(m_recvPartPath);
            m_recvPartPath.clear();
            if (finalDestOut) *finalDestOut = recvBase;
            return true;
        }
        if (finalFile.isEmpty()) return false;
        if (SafeFs::hasSymlinkInChain(recvBase, QDir(recvBase).relativeFilePath(finalFile), errOut))
            return false;
        ::chmod(QFile::encodeName(m_recvPartPath).constData(), 0644);
        if (::rename(QFile::encodeName(m_recvPartPath).constData(), QFile::encodeName(finalFile).constData()) != 0) {
            if (errOut) *errOut = QStringLiteral("Atomic commit into Receive folder failed.");
            return false;
        }
        m_recvPartPath.clear();
        if (finalDestOut) *finalDestOut = finalFile;
        return true;
    }

    QString extractedDir;
    const bool ok = extractZipSafely(m_recvPartPath, recvBase, m_offer.primaryName,
                                     m_conflictPolicy, &extractedDir, errOut);
    QFile::remove(m_recvPartPath);
    m_recvPartPath.clear();
    if (!ok) return false;
    if (finalDestOut) *finalDestOut = extractedDir;
    return true;
}

bool WormholeEngine::pauseTransfer() {
    if (m_state != State::Transferring || m_paused || m_waitingFinalAck || !m_winner || !m_winner->socket)
        return false;
    m_paused = true;
    if (!m_isSender)
        m_winner->socket->setReadBufferSize(65536);
    m_statusDetail = QStringLiteral("Paused (live %1 stream held)").arg(m_transportMode);
    emit stateChanged();
    emit progressUpdated(m_bytesDone, m_bytesTotal, 0.0);
    return true;
}

bool WormholeEngine::resumeTransfer() {
    if (m_state != State::Transferring || !m_paused || !m_winner || !m_winner->socket)
        return false;
    m_paused = false;
    m_speedBaseBytes = m_bytesDone;
    m_transferClock.restart();
    m_statusDetail = QStringLiteral("Streaming via %1").arg(m_transportMode);
    if (!m_isSender) {
        m_winner->socket->setReadBufferSize(0);
        onWinningTransitReadyRead();
    } else {
        pumpNextSendRecord();
    }
    emit stateChanged();
    return true;
}

void WormholeEngine::cancelActiveSession() {
    if (!isActive()) {
        releaseAllResources();
        m_state = State::Idle;
        emit stateChanged();
        return;
    }
    if (m_keyConfirmed && m_wsSocket && m_wsSocket->state() == QAbstractSocket::ConnectedState) {
        QJsonObject errObj;
        errObj[QStringLiteral("error")] = QStringLiteral("Transfer cancelled by peer");
        sendEncryptedPhase(QString::number(m_nextTxAppPhase++), errObj);
    }
    transitionToTerminal(State::Cancelled, QStringLiteral("Remote session cancelled."), QStringLiteral("lonely"));
}

void WormholeEngine::closeMailboxGracefully(const QString& mood) {
    if (!m_wsSocket || m_wsSocket->state() != QAbstractSocket::ConnectedState || !m_wsUpgraded)
        return;
    if (!m_nameplateReleased && !m_nameplate.isEmpty()) {
        m_nameplateReleased = true;
        QJsonObject rel;
        rel[QStringLiteral("type")] = QStringLiteral("release");
        rel[QStringLiteral("nameplate")] = m_nameplate;
        sendWsJson(rel);
    }
    if (!m_mailboxClosed && !m_mailboxId.isEmpty()) {
        m_mailboxClosed = true;
        QJsonObject cl;
        cl[QStringLiteral("type")] = QStringLiteral("close");
        cl[QStringLiteral("mailbox")] = m_mailboxId;
        cl[QStringLiteral("mood")] = mood;
        sendWsJson(cl);
    }
    sendWsFrame(0x8, QByteArray());
    m_wsSocket->flush();
}

void WormholeEngine::transitionToTerminal(State termState, const QString& reason, const QString& mood) {
    if (m_state == termState) return;
    closeMailboxGracefully(mood);
    m_state = termState;
    m_statusDetail = reason;
    if (termState == State::Failed || termState == State::Expired)
        m_lastError = reason;
    else
        m_lastError.clear();

    releaseAllResources();
    emit stateChanged();
    emit sessionEnded(termState, reason);
}

void WormholeEngine::wipeSensitiveKeys() {
    auto cleanse = [](QByteArray& b) {
        if (!b.isEmpty()) {
            OPENSSL_cleanse(b.data(), static_cast<size_t>(b.size()));
            b.clear();
        }
    };
    cleanse(m_spakePrivLe32);
    cleanse(m_spakeOurPub33);
    cleanse(m_masterKey32);
    cleanse(m_transitKey32);
    cleanse(m_txRecordKey32);
    cleanse(m_rxRecordKey32);
    m_hasMasterKey = false;
    m_keyConfirmed = false;
}

void WormholeEngine::releaseAllResources() {
    m_mailboxConnectTimer.stop();
    m_expiryTimer.stop();
    m_relayDelayTimer.stop();
    m_transitTimeoutTimer.stop();
    m_paused = false;
    m_speedBaseBytes = 0;

    if (m_streamFile.isOpen())
        m_streamFile.close();
    if (!m_recvPartPath.isEmpty()) {
        QFile::remove(m_recvPartPath);
        m_recvPartPath.clear();
    }
    if (m_sendPayloadIsTempZip && !m_sendPayloadPath.isEmpty()) {
        QFile::remove(m_sendPayloadPath);
        m_sendPayloadPath.clear();
        m_sendPayloadIsTempZip = false;
    }
    if (m_shaCtx) {
        EVP_MD_CTX_free(m_shaCtx);
        m_shaCtx = nullptr;
    }

    if (m_directListener) {
        m_directListener->close();
        m_directListener->deleteLater();
        m_directListener = nullptr;
    }
    for (TransitCandidate* c : std::as_const(m_candidates)) {
        if (c && c->socket) {
            c->socket->disconnect(this);
            if (m_state == State::Completed && c == m_winner && c->socket->state() == QAbstractSocket::ConnectedState) {
                c->socket->flush();
                QTcpSocket* s = c->socket;
                QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                s->disconnectFromHost();
            } else {
                c->socket->abort();
                c->socket->deleteLater();
            }
        }
        // Defer struct deletion to next event-loop tick so active readyRead lambdas never dangle!
        TransitCandidate* doomed = c;
        QTimer::singleShot(0, [doomed]() { delete doomed; });
    }
    m_candidates.clear();
    m_winner = nullptr;
    m_recordRecvBuf.clear();
    m_peerDirectHints.clear();
    m_relayHints.clear();

    if (m_wsSocket) {
        m_wsSocket->disconnect(this);
        m_wsSocket->abort();
        m_wsSocket->deleteLater();
        m_wsSocket = nullptr;
    }
    m_wsRecvBuf.clear();
    m_wsUpgraded = false;
    m_outboundPreVerifyQueue.clear();
    m_stashedPreKeyPeerMsgs.clear();
    m_pendingRxAppPhases.clear();
    m_nextTxAppPhase = 0;
    m_nextRxAppPhase = 0;
    m_waitingFinalAck = false;

    wipeSensitiveKeys();
}

} // namespace zendrop
