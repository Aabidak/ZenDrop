#include "FileManagerAdapter.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVariantMap>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zendrop {

namespace {

struct FmSpec {
    const char* id;
    const char* displayName;
    const char* binary;
    const char* altBinary;
    const char* mechanism;
};

constexpr FmSpec kSpecs[] = {
    {"thunar",       "Thunar (Xfce)",                  "thunar",       nullptr,                     "Thunar UCA XML (~/.config/Thunar/uca.xml)"},
    {"dolphin",      "Dolphin (KDE Plasma)",           "dolphin",      nullptr,                     "KDE KIO ServiceMenu (~/.local/share/kio/servicemenus/)"},
    {"nautilus",     "Nautilus (GNOME Files)",         "nautilus",     nullptr,                     "Nautilus Executable Script (~/.local/share/nautilus/scripts/)"},
    {"caja",         "Caja (MATE)",                    "caja",         nullptr,                     "Caja Executable Script (~/.config/caja/scripts/)"},
    {"nemo",         "Nemo (Cinnamon)",                "nemo",         nullptr,                     "Nemo Action (~/.local/share/nemo/actions/)"},
    {"pcmanfm",      "PCManFM (LXDE)",                 "pcmanfm",      nullptr,                     "DES-EMA FileManager Action (~/.local/share/file-manager/actions/)"},
    {"pcmanfm-qt",   "PCManFM-Qt (LXQt)",              "pcmanfm-qt",   nullptr,                     "DES-EMA FileManager Action (~/.local/share/file-manager/actions/)"},
    {"cosmic-files", "COSMIC Files",                   "cosmic-files", nullptr,                     "COSMIC RON Context Actions (~/.config/cosmic/.../context_actions)"},
    {"efm",          "Enlightenment File Manager",     "enlightenment_filemanager", "enlightenment_start", "XDG File Action Entry (~/.local/share/applications/)"},
};

QString xdgConfigBase(const QString& homeDir) {
    if (!qEnvironmentVariableIsEmpty("ZENDROP_HOME") && homeDir == qEnvironmentVariable("ZENDROP_HOME"))
        return homeDir + QStringLiteral("/.config");
    if (!homeDir.isEmpty() && homeDir != QDir::homePath())
        return homeDir + QStringLiteral("/.config");
    return qEnvironmentVariable("XDG_CONFIG_HOME", homeDir + QStringLiteral("/.config"));
}

QString xdgDataBase(const QString& homeDir) {
    if (!qEnvironmentVariableIsEmpty("ZENDROP_HOME") && homeDir == qEnvironmentVariable("ZENDROP_HOME"))
        return homeDir + QStringLiteral("/.local/share");
    if (!homeDir.isEmpty() && homeDir != QDir::homePath())
        return homeDir + QStringLiteral("/.local/share");
    return qEnvironmentVariable("XDG_DATA_HOME", homeDir + QStringLiteral("/.local/share"));
}

QString targetPathForFm(const QString& fmId, const QString& homeDir) {
    const QString cfg = xdgConfigBase(homeDir);
    const QString dat = xdgDataBase(homeDir);
    if (fmId == QLatin1String("thunar"))
        return cfg + QStringLiteral("/Thunar/uca.xml");
    if (fmId == QLatin1String("dolphin"))
        return dat + QStringLiteral("/kio/servicemenus/zendrop-share.desktop");
    if (fmId == QLatin1String("nautilus"))
        return dat + QStringLiteral("/nautilus/scripts/Share with ZenDrop");
    if (fmId == QLatin1String("caja"))
        return cfg + QStringLiteral("/caja/scripts/Share with ZenDrop");
    if (fmId == QLatin1String("nemo"))
        return dat + QStringLiteral("/nemo/actions/zendrop-share.nemo_action");
    if (fmId == QLatin1String("pcmanfm") || fmId == QLatin1String("pcmanfm-qt"))
        return dat + QStringLiteral("/file-manager/actions/zendrop-share.desktop");
    if (fmId == QLatin1String("cosmic-files"))
        return cfg + QStringLiteral("/cosmic/com.system76.CosmicFiles/v1/context_actions");
    if (fmId == QLatin1String("efm"))
        return dat + QStringLiteral("/applications/io.github.zendrop.ZenDrop-share.desktop");
    return {};
}

bool atomicWriteFileSafe(const QString& finalPath, const QByteArray& content, mode_t mode, QString* errorOut) {
    const QFileInfo fi(finalPath);
    if (fi.isSymLink()) {
        if (errorOut) *errorOut = QStringLiteral("Refusing to overwrite symlink at ") + finalPath;
        return false;
    }
    const QString parentDir = fi.absolutePath();
    if (!QDir().mkpath(parentDir)) {
        if (errorOut) *errorOut = QStringLiteral("Cannot create parent directory: ") + parentDir;
        return false;
    }
    const QString tmpPath = finalPath + QStringLiteral(".zendrop-tmp-") + QString::number(QCoreApplication::applicationPid());
    QFile::remove(tmpPath);
    const int fd = ::open(QFile::encodeName(tmpPath).constData(),
                          O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC,
                          mode);
    if (fd < 0) {
        if (errorOut) *errorOut = QStringLiteral("Failed to create temporary integration file: ") + tmpPath;
        return false;
    }
    ssize_t off = 0;
    while (off < content.size()) {
        const ssize_t n = ::write(fd, content.constData() + off, static_cast<size_t>(content.size() - off));
        if (n <= 0) {
            ::close(fd);
            QFile::remove(tmpPath);
            if (errorOut) *errorOut = QStringLiteral("Write error updating ") + finalPath;
            return false;
        }
        off += n;
    }
    ::fchmod(fd, mode);
    ::fsync(fd);
    ::close(fd);

    if (::rename(QFile::encodeName(tmpPath).constData(), QFile::encodeName(finalPath).constData()) != 0) {
        QFile::remove(tmpPath);
        if (errorOut) *errorOut = QStringLiteral("Atomic rename failed for ") + finalPath;
        return false;
    }
    return true;
}

QString xmlEscape(const QString& s) {
    QString out = s;
    out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    out.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    return out;
}

// Safe POSIX sh script for Nautilus & Caja:
//   - Prefers direct positional "$@" passed by Nautilus/Caja (handles spaces, Unicode, quotes, globs, AND newlines!).
//   - Fallback splits SELECTED_FILE_PATHS strictly on '\n' with `set -f` (noglob!) so '*', '?', '[a-z]' are NEVER glob-expanded!
//   - Uses `exec` directly with POSIX `--` end-of-options so leading-dash filenames (-rf) are never parsed as flags.
QByteArray buildSafeScriptPayload(const QString& zendropBin, const char* envVarName) {
    QString escapedBin = zendropBin;
    escapedBin.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    const QString script = QStringLiteral(
        "#!/bin/sh\n"
        "# Managed by ZenDrop FileManagerAdapter — safe structured argv handoff (zero eval / zero glob)\n"
        "set -ef\n"
        "ZENDROP_BIN='%1'\n"
        "if [ ! -x \"$ZENDROP_BIN\" ]; then\n"
        "    ZENDROP_BIN=\"$(command -v zendrop 2>/dev/null || printf '/usr/bin/zendrop')\"\n"
        "fi\n"
        "if [ -n \"${%2:-}\" ]; then\n"
        "    OLD_IFS=\"$IFS\"\n"
        "    IFS='\n'\n"
        "    set -- $%2\n"
        "    IFS=\"$OLD_IFS\"\n"
        "    if [ \"$#\" -gt 0 ]; then\n"
        "        exec \"$ZENDROP_BIN\" send -- \"$@\"\n"
        "    fi\n"
        "fi\n"
        "if [ \"$#\" -gt 0 ]; then\n"
        "    exec \"$ZENDROP_BIN\" send -- \"$@\"\n"
        "fi\n"
        "exec \"$ZENDROP_BIN\"\n"
    ).arg(escapedBin, QLatin1String(envVarName));
    return script.toUtf8();
}

// Extract top-level balanced `( ... )` tuples from a COSMIC RON `[ ( ... ), ( ... ) ]` list
// Safely skips `//...\n` line comments and `/*...*/` block comments outside string literals,
// and reports syntax validity via `*validOut` so unbalanced files are never clobbered.
QStringList extractCosmicRonTuples(const QString& rawRon, bool* validOut = nullptr) {
    QStringList tuples;
    bool inStr = false;
    bool esc = false;
    bool inLineComment = false;
    bool inBlockComment = false;
    int depth = 0;
    int startIdx = -1;

    for (int i = 0; i < rawRon.size(); ++i) {
        const QChar c = rawRon[i];
        const QChar next = (i + 1 < rawRon.size()) ? rawRon[i + 1] : QChar();

        if (inLineComment) {
            if (c == QLatin1Char('\n'))
                inLineComment = false;
            continue;
        }
        if (inBlockComment) {
            if (c == QLatin1Char('*') && next == QLatin1Char('/')) {
                inBlockComment = false;
                ++i;
            }
            continue;
        }
        if (inStr) {
            if (esc) {
                esc = false;
            } else if (c == QLatin1Char('\\')) {
                esc = true;
            } else if (c == QLatin1Char('"')) {
                inStr = false;
            }
            continue;
        }
        if (c == QLatin1Char('/') && next == QLatin1Char('/')) {
            inLineComment = true;
            ++i;
            continue;
        }
        if (c == QLatin1Char('/') && next == QLatin1Char('*')) {
            inBlockComment = true;
            ++i;
            continue;
        }
        if (c == QLatin1Char('"')) {
            inStr = true;
        } else if (c == QLatin1Char('(')) {
            if (depth == 0)
                startIdx = i;
            ++depth;
        } else if (c == QLatin1Char(')')) {
            --depth;
            if (depth < 0) {
                if (validOut) *validOut = false;
                return {};
            }
            if (depth == 0 && startIdx >= 0) {
                tuples.append(rawRon.mid(startIdx, i - startIdx + 1).trimmed());
                startIdx = -1;
            }
        }
    }
    const bool ok = (!inStr && !inBlockComment && depth == 0);
    if (validOut) *validOut = ok;
    return ok ? tuples : QStringList{};
}

bool isZenDropRonTuple(const QString& tupleText) {
    return tupleText.contains(QLatin1String("Share with ZenDrop")) ||
           tupleText.contains(QLatin1String("zendrop-share")) ||
           (tupleText.contains(QLatin1String("zendrop")) && tupleText.contains(QLatin1String("send -- %F")));
}

QString probeBinaryVersionFast(const QString& exePath) {
    if (exePath.isEmpty())
        return {};
    static QHash<QString, QString> s_cache;
    if (s_cache.contains(exePath))
        return s_cache.value(exePath);

    QProcess p;
    p.start(exePath, {QStringLiteral("--version")});
    if (!p.waitForFinished(600)) {
        p.kill();
        p.waitForFinished(100);
        s_cache.insert(exePath, QStringLiteral("installed"));
        return QStringLiteral("installed");
    }
    QString out = QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError()).trimmed();
    static const QRegularExpression ansiRx(QStringLiteral("\\x1b\\[[0-9;]*[A-Za-z]"));
    out.remove(ansiRx);
    QString firstLine = out.section(QLatin1Char('\n'), 0, 0).trimmed().left(64);
    if (p.exitCode() != 0 ||
        firstLine.contains(QLatin1String("unknown option"), Qt::CaseInsensitive) ||
        firstLine.contains(QLatin1String("invalid option"), Qt::CaseInsensitive) ||
        firstLine.contains(QLatin1String(" ERROR "), Qt::CaseInsensitive) ||
        firstLine.startsWith(QLatin1String("error"), Qt::CaseInsensitive) ||
        firstLine.startsWith(QLatin1String("usage:"), Qt::CaseInsensitive)) {
        firstLine.clear();
        const QString pkgName = QFileInfo(exePath).fileName();
        const QString dpkgQ = QStandardPaths::findExecutable(QStringLiteral("dpkg-query"));
        if (!dpkgQ.isEmpty()) {
            QProcess dq;
            dq.start(dpkgQ, {QStringLiteral("-W"), QStringLiteral("-f=${Package} ${Version}"), pkgName});
            if (dq.waitForFinished(400) && dq.exitCode() == 0)
                firstLine = QString::fromUtf8(dq.readAllStandardOutput()).trimmed().left(64);
        }
        if (firstLine.isEmpty()) {
            const QString rpmQ = QStandardPaths::findExecutable(QStringLiteral("rpm"));
            if (!rpmQ.isEmpty()) {
                QProcess rq;
                rq.start(rpmQ, {QStringLiteral("-q"), QStringLiteral("--qf"), QStringLiteral("%{NAME} %{VERSION}"), pkgName});
                if (rq.waitForFinished(400) && rq.exitCode() == 0)
                    firstLine = QString::fromUtf8(rq.readAllStandardOutput()).trimmed().left(64);
            }
        }
    }
    const QString ver = firstLine.isEmpty() ? QStringLiteral("installed") : firstLine;
    s_cache.insert(exePath, ver);
    return ver;
}

} // namespace

QString FileManagerAdapter::resolveZendropBinaryPath() {
    const QString inPath = QStandardPaths::findExecutable(QStringLiteral("zendrop"));
    if (!inPath.isEmpty())
        return inPath;
    const QString appExe = QCoreApplication::applicationFilePath();
    if (!appExe.isEmpty() && QFileInfo(appExe).fileName().startsWith(QLatin1String("zendrop")))
        return appExe;
    return QStringLiteral("/usr/bin/zendrop");
}

QString FileManagerAdapter::resolveUserHomeDir() {
    const QString ov = qEnvironmentVariable("ZENDROP_HOME");
    return ov.isEmpty() ? QDir::homePath() : ov;
}

bool FileManagerAdapter::isInstalled(const QString& fmId, const QString& customHomeDir) {
    const QString home = customHomeDir.isEmpty() ? resolveUserHomeDir() : customHomeDir;
    const QString path = targetPathForFm(fmId, home);
    const QFileInfo fi(path);
    if (path.isEmpty() || !fi.exists())
        return false;
    // KDE Plasma 6 Dolphin KIO ServiceMenus, Nautilus scripts & Caja scripts MUST have +x (0755) to function!
    if ((fmId == QLatin1String("dolphin") || fmId == QLatin1String("nautilus") || fmId == QLatin1String("caja")) &&
        !fi.isExecutable()) {
        return false;
    }

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = f.readAll();

    if (fmId == QLatin1String("thunar")) {
        return data.contains("zendrop-share") || data.contains("zendrop-send-nearby");
    }
    if (fmId == QLatin1String("cosmic-files")) {
        return isZenDropRonTuple(QString::fromUtf8(data));
    }
    return data.contains("Share with ZenDrop") || data.contains("zendrop");
}

QList<FileManagerStatus> FileManagerAdapter::listAll(const QString& customHomeDir,
                                                     const QString& /*zendropBinOverride*/) {
    const QString home = customHomeDir.isEmpty() ? resolveUserHomeDir() : customHomeDir;
    QList<FileManagerStatus> out;
    for (const auto& sp : kSpecs) {
        FileManagerStatus st;
        st.id = QLatin1String(sp.id);
        st.displayName = QLatin1String(sp.displayName);
        st.binaryName = QLatin1String(sp.binary);
        st.mechanism = QLatin1String(sp.mechanism);
        st.targetPath = targetPathForFm(st.id, home);

        QString exe = QStandardPaths::findExecutable(st.binaryName);
        if (exe.isEmpty() && sp.altBinary)
            exe = QStandardPaths::findExecutable(QLatin1String(sp.altBinary));
        st.binaryPresent = !exe.isEmpty();
        if (st.binaryPresent)
            st.binaryVersion = probeBinaryVersionFast(exe);
        st.actionInstalled = isInstalled(st.id, home);
        out.append(st);
    }
    return out;
}

QVariantList FileManagerAdapter::toVariantList(const QList<FileManagerStatus>& list) {
    QVariantList out;
    for (const auto& s : list) {
        QVariantMap m;
        m[QStringLiteral("id")] = s.id;
        m[QStringLiteral("displayName")] = s.displayName;
        m[QStringLiteral("binaryName")] = s.binaryName;
        m[QStringLiteral("binaryVersion")] = s.binaryVersion;
        m[QStringLiteral("mechanism")] = s.mechanism;
        m[QStringLiteral("targetPath")] = s.targetPath;
        m[QStringLiteral("binaryPresent")] = s.binaryPresent;
        m[QStringLiteral("detected")] = s.binaryPresent;
        m[QStringLiteral("version")] = s.binaryVersion;
        m[QStringLiteral("actionInstalled")] = s.actionInstalled;
        m[QStringLiteral("installed")] = s.actionInstalled;
        out.append(m);
    }
    return out;
}

QJsonArray FileManagerAdapter::toJsonArray(const QList<FileManagerStatus>& list) {
    QJsonArray arr;
    for (const auto& s : list) {
        arr.append(QJsonObject{
            {QStringLiteral("id"), s.id},
            {QStringLiteral("displayName"), s.displayName},
            {QStringLiteral("binaryName"), s.binaryName},
            {QStringLiteral("binaryVersion"), s.binaryVersion},
            {QStringLiteral("mechanism"), s.mechanism},
            {QStringLiteral("targetPath"), s.targetPath},
            {QStringLiteral("binaryPresent"), s.binaryPresent},
            {QStringLiteral("actionInstalled"), s.actionInstalled}
        });
    }
    return arr;
}

bool FileManagerAdapter::install(const QString& fmId,
                                 QString* errorOut,
                                 const QString& customHomeDir,
                                 const QString& zendropBinOverride) {
    const QString home = customHomeDir.isEmpty() ? resolveUserHomeDir() : customHomeDir;
    const QString bin = zendropBinOverride.isEmpty() ? resolveZendropBinaryPath() : zendropBinOverride;
    const QString path = targetPathForFm(fmId, home);
    if (path.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Unsupported file manager identifier: ") + fmId;
        return false;
    }

    const QString quotedBin = bin.contains(QLatin1Char(' '))
        ? (QLatin1Char('"') + bin + QLatin1Char('"'))
        : bin;

    // 1. Thunar (~/.config/Thunar/uca.xml) — preserves all unrelated user <action> blocks!
    if (fmId == QLatin1String("thunar")) {
        QString existingXml;
        if (QFileInfo::exists(path)) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                if (errorOut) *errorOut = QStringLiteral("Cannot read existing Thunar uca.xml");
                return false;
            }
            existingXml = QString::fromUtf8(f.readAll());
        }

        // Remove any prior ZenDrop <action> block (both zendrop-share and legacy zendrop-send-nearby)
        static const QRegularExpression actRx(
            QStringLiteral("\\s*<action>.*?</action>"),
            QRegularExpression::DotMatchesEverythingOption);
        QString cleaned;
        if (existingXml.contains(QLatin1String("<actions"))) {
            cleaned = existingXml;
            QList<QPair<qsizetype, qsizetype>> toErase;
            auto it = actRx.globalMatch(cleaned);
            while (it.hasNext()) {
                const auto m = it.next();
                const QString blk = m.captured(0);
                if (blk.contains(QLatin1String("<unique-id>zendrop-share</unique-id>")) ||
                    blk.contains(QLatin1String("<unique-id>zendrop-send-nearby</unique-id>"))) {
                    toErase.append({m.capturedStart(0), m.capturedLength(0)});
                }
            }
            for (int k = toErase.size() - 1; k >= 0; --k)
                cleaned.remove(toErase[k].first, toErase[k].second);
        } else {
            cleaned = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<actions>\n</actions>\n");
        }

        const QString newAction = QStringLiteral(
            "\n  <action>\n"
            "    <icon>io.github.zendrop.ZenDrop</icon>\n"
            "    <name>Share with ZenDrop</name>\n"
            "    <submenu></submenu>\n"
            "    <unique-id>zendrop-share</unique-id>\n"
            "    <command>%1 send -- %F</command>\n"
            "    <description>Share selected files or folders securely via ZenDrop (Nearby or Remote)</description>\n"
            "    <range>*</range>\n"
            "    <patterns>*</patterns>\n"
            "    <directories/>\n"
            "    <audio-files/>\n"
            "    <image-files/>\n"
            "    <other-files/>\n"
            "    <text-files/>\n"
            "    <video-files/>\n"
            "  </action>\n"
        ).arg(xmlEscape(quotedBin));

        const int closeTag = cleaned.lastIndexOf(QLatin1String("</actions>"));
        if (closeTag < 0) {
            if (errorOut) *errorOut = QStringLiteral("Malformed Thunar uca.xml (missing </actions>)");
            return false;
        }
        cleaned.insert(closeTag, newAction);
        return atomicWriteFileSafe(path, cleaned.toUtf8(), 0644, errorOut);
    }

    // 2. KDE Dolphin (~/.local/share/kio/servicemenus/zendrop-share.desktop — 0755 required by Plasma 6!)
    if (fmId == QLatin1String("dolphin")) {
        const QString payload = QStringLiteral(
            "[Desktop Entry]\n"
            "Type=Service\n"
            "X-KDE-ServiceTypes=KonqPopupMenu/Plugin\n"
            "MimeType=all/all;inode/directory;\n"
            "Actions=ShareWithZenDrop;\n"
            "X-KDE-Priority=TopLevel\n\n"
            "[Desktop Action ShareWithZenDrop]\n"
            "Name=Share with ZenDrop\n"
            "Icon=io.github.zendrop.ZenDrop\n"
            "Exec=%1 send -- %%F\n"
        ).arg(quotedBin);
        // Note: QStringLiteral::arg replaces %1; keep single %F in final output!
        QString fixed = payload;
        fixed.replace(QLatin1String("%%F"), QLatin1String("%F"));
        return atomicWriteFileSafe(path, fixed.toUtf8(), 0755, errorOut);
    }

    // 3. GNOME Nautilus (~/.local/share/nautilus/scripts/Share with ZenDrop — 0755 executable)
    if (fmId == QLatin1String("nautilus")) {
        return atomicWriteFileSafe(path, buildSafeScriptPayload(bin, "NAUTILUS_SCRIPT_SELECTED_FILE_PATHS"), 0755, errorOut);
    }

    // 4. MATE Caja (~/.config/caja/scripts/Share with ZenDrop — 0755 executable)
    if (fmId == QLatin1String("caja")) {
        return atomicWriteFileSafe(path, buildSafeScriptPayload(bin, "CAJA_SCRIPT_SELECTED_FILE_PATHS"), 0755, errorOut);
    }

    // 5. Cinnamon Nemo (~/.local/share/nemo/actions/zendrop-share.nemo_action)
    if (fmId == QLatin1String("nemo")) {
        const QString payload = QStringLiteral(
            "[Nemo Action]\n"
            "Active=true\n"
            "Name=Share with ZenDrop\n"
            "Comment=Share selected files or folders securely via ZenDrop (Nearby or Remote)\n"
            "Exec=%1 send -- %F\n"
            "Icon-Name=io.github.zendrop.ZenDrop\n"
            "Selection=notnone\n"
            "Extensions=any;\n"
            "Quote=double\n"
            "EscapeSpaces=false\n"
        ).arg(quotedBin);
        return atomicWriteFileSafe(path, payload.toUtf8(), 0644, errorOut);
    }

    // 6 & 7. PCManFM (LXDE) & PCManFM-Qt (LXQt) — DES-EMA standard (~/.local/share/file-manager/actions/zendrop-share.desktop)
    if (fmId == QLatin1String("pcmanfm") || fmId == QLatin1String("pcmanfm-qt")) {
        const QString payload = QStringLiteral(
            "[Desktop Entry]\n"
            "Type=Action\n"
            "Name=Share with ZenDrop\n"
            "Tooltip=Share selected files or folders securely via ZenDrop\n"
            "Icon=io.github.zendrop.ZenDrop\n"
            "Profiles=zendrop-any;\n\n"
            "[X-Action-Profile zendrop-any]\n"
            "Name=Share with ZenDrop\n"
            "MimeTypes=all/all;inode/directory;\n"
            "SelectionCount=>0\n"
            "Exec=%1 send -- %F\n"
        ).arg(quotedBin);
        return atomicWriteFileSafe(path, payload.toUtf8(), 0644, errorOut);
    }

    // 8. COSMIC Files (~/.config/cosmic/com.system76.CosmicFiles/v1/context_actions — RON list preserving user tuples!)
    if (fmId == QLatin1String("cosmic-files")) {
        QStringList keptTuples;
        if (QFileInfo::exists(path)) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                if (errorOut) *errorOut = QStringLiteral("Cannot read existing COSMIC Files context_actions");
                return false;
            }
            const QString rawRon = QString::fromUtf8(f.readAll());
            if (!rawRon.trimmed().isEmpty()) {
                bool ronValid = false;
                const QStringList parsed = extractCosmicRonTuples(rawRon, &ronValid);
                if (!ronValid) {
                    if (errorOut) *errorOut = QStringLiteral("Refusing to modify malformed COSMIC Files context_actions (unbalanced RON syntax)");
                    return false;
                }
                for (const QString& tup : parsed) {
                    if (!isZenDropRonTuple(tup))
                        keptTuples.append(tup);
                }
            }
        }
        QString ronEscBin = bin;
        ronEscBin.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        ronEscBin.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        const QString zdTuple = QStringLiteral(
            "(\n"
            "        name: \"Share with ZenDrop\",\n"
            "        confirm: false,\n"
            "        selection: Any,\n"
            "        steps: [\n"
            "            \"%1 send -- %F\",\n"
            "        ],\n"
            "    )"
        ).arg(ronEscBin);
        keptTuples.append(zdTuple);

        QString outRon = QStringLiteral("[\n");
        for (const QString& t : keptTuples)
            outRon += QStringLiteral("    ") + t + QStringLiteral(",\n");
        outRon += QStringLiteral("]\n");
        return atomicWriteFileSafe(path, outRon.toUtf8(), 0644, errorOut);
    }

    // 9. Enlightenment File Manager (~/.local/share/applications/io.github.zendrop.ZenDrop-share.desktop)
    if (fmId == QLatin1String("efm")) {
        const QString payload = QStringLiteral(
            "[Desktop Entry]\n"
            "Version=1.0\n"
            "Type=Application\n"
            "Name=Share with ZenDrop\n"
            "Comment=Share selected files or folders securely via ZenDrop\n"
            "Exec=%1 send -- %F\n"
            "Icon=io.github.zendrop.ZenDrop\n"
            "Terminal=false\n"
            "NoDisplay=true\n"
            "MimeType=inode/directory;application/octet-stream;text/plain;application/pdf;application/zip;image/png;image/jpeg;image/webp;audio/mpeg;video/mp4;\n"
            "Categories=Network;FileTransfer;\n"
        ).arg(quotedBin);
        return atomicWriteFileSafe(path, payload.toUtf8(), 0644, errorOut);
    }

    if (errorOut) *errorOut = QStringLiteral("Unhandled file manager ID: ") + fmId;
    return false;
}

bool FileManagerAdapter::uninstall(const QString& fmId,
                                   QString* errorOut,
                                   const QString& customHomeDir) {
    const QString home = customHomeDir.isEmpty() ? resolveUserHomeDir() : customHomeDir;
    const QString path = targetPathForFm(fmId, home);
    if (path.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Unsupported file manager identifier: ") + fmId;
        return false;
    }
    if (!QFileInfo::exists(path))
        return true;

    if (fmId == QLatin1String("thunar")) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            if (errorOut) *errorOut = QStringLiteral("Cannot read Thunar uca.xml");
            return false;
        }
        QString xml = QString::fromUtf8(f.readAll());
        f.close();
        static const QRegularExpression actRx(
            QStringLiteral("\\s*<action>.*?</action>"),
            QRegularExpression::DotMatchesEverythingOption);
        QList<QPair<qsizetype, qsizetype>> toErase;
        auto it = actRx.globalMatch(xml);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString blk = m.captured(0);
            if (blk.contains(QLatin1String("<unique-id>zendrop-share</unique-id>")) ||
                blk.contains(QLatin1String("<unique-id>zendrop-send-nearby</unique-id>"))) {
                toErase.append({m.capturedStart(0), m.capturedLength(0)});
            }
        }
        for (int k = toErase.size() - 1; k >= 0; --k)
            xml.remove(toErase[k].first, toErase[k].second);
        return atomicWriteFileSafe(path, xml.toUtf8(), 0644, errorOut);
    }

    if (fmId == QLatin1String("cosmic-files")) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            if (errorOut) *errorOut = QStringLiteral("Cannot read COSMIC Files context_actions");
            return false;
        }
        const QString rawRon = QString::fromUtf8(f.readAll());
        f.close();
        bool ronValid = false;
        const QStringList parsed = extractCosmicRonTuples(rawRon, &ronValid);
        if (!rawRon.trimmed().isEmpty() && !ronValid) {
            if (errorOut) *errorOut = QStringLiteral("Refusing to modify malformed COSMIC Files context_actions");
            return false;
        }
        QStringList kept;
        for (const QString& tup : parsed) {
            if (!isZenDropRonTuple(tup))
                kept.append(tup);
        }
        if (kept.isEmpty()) {
            return QFile::remove(path);
        }
        QString outRon = QStringLiteral("[\n");
        for (const QString& t : kept)
            outRon += QStringLiteral("    ") + t + QStringLiteral(",\n");
        outRon += QStringLiteral("]\n");
        return atomicWriteFileSafe(path, outRon.toUtf8(), 0644, errorOut);
    }

    // Dedicated ZenDrop-owned integration files: unlink cleanly without touching sibling user files!
    if (!QFile::remove(path)) {
        if (errorOut) *errorOut = QStringLiteral("Failed to remove ") + path;
        return false;
    }
    return true;
}

int FileManagerAdapter::installDetected(QStringList* installedIdsOut,
                                        QString* errorOut,
                                        const QString& customHomeDir,
                                        const QString& zendropBinOverride) {
    int count = 0;
    const auto all = listAll(customHomeDir, zendropBinOverride);
    for (const auto& st : all) {
        if (!st.binaryPresent)
            continue;
        if (install(st.id, errorOut, customHomeDir, zendropBinOverride)) {
            ++count;
            if (installedIdsOut)
                installedIdsOut->append(st.id);
        }
    }
    return count;
}

int FileManagerAdapter::uninstallAll(QStringList* removedIdsOut,
                                     const QString& customHomeDir) {
    int count = 0;
    const auto all = listAll(customHomeDir);
    for (const auto& st : all) {
        if (!st.actionInstalled)
            continue;
        if (uninstall(st.id, nullptr, customHomeDir)) {
            ++count;
            if (removedIdsOut)
                removedIdsOut->append(st.id);
        }
    }
    return count;
}

} // namespace zendrop
