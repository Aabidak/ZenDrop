#include "CliHandler.h"

#include "../core/Config.h"
#include "../core/Discovery.h"
#include "../core/Environment.h"
#include "../core/Identity.h"
#include "../core/Protocol.h"
#include "../core/SafeFs.h"
#include "../core/SingleInstance.h"
#include "../core/TransferEngine.h"
#include "../core/WormholeEngine.h"
#include "../desktop/FileManagerAdapter.h"
#include "../ui/QrSvg.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <iostream>

namespace zendrop {

namespace {

void printHelp() {
    std::cout
        << "ZenDrop v1.1.0 — Share seamlessly.\n\n"
        << "Usage:\n"
        << "  zendrop                                  Launch ZenDrop desktop application\n"
        << "  zendrop --background                     Start in opt-in background receiving mode\n"
        << "  zendrop discover [--timeout 4] [--json]  Discover nearby ZenDrop devices on LAN\n"
        << "  zendrop devices [--json]                 List currently discovered devices\n"
        << "  zendrop send [--to HOST:PORT]... [--qr URI] [--text STR | --clipboard] [--] [paths...]\n"
        << "                                           Send files, folders, text, or explicit clipboard\n"
        << "  zendrop receive [--port N] [--auto-accept-trusted]\n"
        << "                                           Listen for encrypted nearby transfers\n"
        << "  zendrop remote send [--text STR | --clipboard | [--] <paths...>] [--json]\n"
        << "                                           Create one-time Magic Wormhole remote invitation\n"
        << "  zendrop remote receive <CODE> [--yes] [--conflict keep_both|skip|replace] [--json]\n"
        << "                                           Receive encrypted remote transfer with code\n"
        << "  zendrop pair [<URI>] [--qr] [--json]     Display QR pairing URI or pair with a peer URI\n"
        << "  zendrop trust [list|rename <id> <name>|revoke <id>] [--json]\n"
        << "                                           Manage pinned trusted peer identities\n"
        << "  zendrop transfers [--json]               Show active, paused & queued transfers\n"
        << "  zendrop pause <transfer-id>              Pause an active transfer\n"
        << "  zendrop resume <transfer-id>             Resume a paused transfer\n"
        << "  zendrop cancel <transfer-id>             Cancel an active, paused, or queued transfer\n"
        << "  zendrop retry <transfer-id>              Retry a failed or cancelled outgoing transfer\n"
        << "  zendrop history [--clear] [--filter TAG] [--search Q] [--json]\n"
        << "                                           View, search, filter, or clear transfer history\n"
        << "  zendrop status [--json]                  Show device identity, environment & status\n"
        << "  zendrop integrate [status|install|uninstall] [--fm <auto|all|id>] [--json]\n"
        << "                                           Manage 'Share with ZenDrop' file-manager menus\n"
        << "  zendrop settings [get|set <key> <val>]   View or update local XDG settings\n"
        << "  zendrop --help | --version               Show help or version\n";
}

// Explicit one-shot headless clipboard reader (invoked ONLY when user passes --clipboard;
// zero QGuiApplication/GPU initialization and zero background clipboard monitoring).
bool readExplicitClipboardOnce(QString* textOut, QString* errOut) {
    auto runHelper = [](const QString& prog, const QStringList& args, QString* out) -> bool {
        const QString exe = QStandardPaths::findExecutable(prog);
        if (exe.isEmpty())
            return false;
        QProcess p;
        p.start(exe, args);
        if (!p.waitForFinished(2000) || p.exitCode() != 0)
            return false;
        *out = QString::fromUtf8(p.readAllStandardOutput());
        return true;
    };

    QString txt;
    const bool isWayland = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
    bool ok = false;
    if (isWayland)
        ok = runHelper(QStringLiteral("wl-paste"), {QStringLiteral("--no-newline")}, &txt);
    if (!ok && !qEnvironmentVariableIsEmpty("DISPLAY"))
        ok = runHelper(QStringLiteral("xclip"), {QStringLiteral("-o"), QStringLiteral("-selection"), QStringLiteral("clipboard")}, &txt);
    if (!ok && !qEnvironmentVariableIsEmpty("DISPLAY"))
        ok = runHelper(QStringLiteral("xsel"), {QStringLiteral("-ob")}, &txt);

    if (!ok) {
        if (errOut) *errOut = QStringLiteral("Unable to read clipboard (install wl-clipboard on Wayland or xclip on X11)");
        return false;
    }
    if (txt.trimmed().isEmpty()) {
        if (errOut) *errOut = QStringLiteral("Clipboard is currently empty");
        return false;
    }
    if (txt.toUtf8().size() > SafeFs::kMaxTextShareBytes) {
        if (errOut) *errOut = QStringLiteral("Clipboard text exceeds 1 MiB safety limit");
        return false;
    }
    if (textOut) *textOut = txt;
    return true;
}

QString renderTerminalQrFromSvgUri(const QString& uri) {
    const QString dataUri = QrSvg::encodeToSvgDataUri(uri);
    const int comma = dataUri.indexOf(QLatin1Char(','));
    if (comma < 0)
        return {};
    const QString svg = QUrl::fromPercentEncoding(dataUri.mid(comma + 1).toUtf8());
    static const QRegularExpression vbRx(QStringLiteral("viewBox=['\"]0 0 (\\d+) (\\d+)['\"]"));
    const auto vbm = vbRx.match(svg);
    if (!vbm.hasMatch())
        return {};
    const int dim = vbm.captured(1).toInt();
    if (dim <= 0 || dim > 128)
        return {};

    QVector<QVector<bool>> grid(dim, QVector<bool>(dim, false));
    static const QRegularExpression cellRx(QStringLiteral("M(\\d+) (\\d+)h1v1h-1z|<rect x=['\"](\\d+)['\"] y=['\"](\\d+)['\"]"));
    auto it = cellRx.globalMatch(svg);
    while (it.hasNext()) {
        const auto m = it.next();
        const int x = !m.captured(1).isEmpty() ? m.captured(1).toInt() : m.captured(3).toInt();
        const int y = !m.captured(2).isEmpty() ? m.captured(2).toInt() : m.captured(4).toInt();
        if (x >= 0 && x < dim && y >= 0 && y < dim)
            grid[y][x] = true;
    }

    QString out;
    for (int y = 0; y < dim; y += 2) {
        out += QStringLiteral("  ");
        for (int x = 0; x < dim; ++x) {
            const bool top = grid[y][x];
            const bool bot = (y + 1 < dim) ? grid[y + 1][x] : false;
            if (top && bot) out += QStringLiteral("█");
            else if (top && !bot) out += QStringLiteral("▀");
            else if (!top && bot) out += QStringLiteral("▄");
            else out += QStringLiteral(" ");
        }
        out += QLatin1Char('\n');
    }
    return out;
}

} // namespace

bool CliHandler::isCliCommand(const QStringList& args) {
    if (args.size() < 2) return false;
    const QString a1 = args[1];
    if (a1 == QLatin1String("--") ||
        a1 == QLatin1String("--background") ||
        a1 == QLatin1String("--preview-wave") ||
        a1 == QLatin1String("--overlay-worker") ||
        a1 == QLatin1String("--ipc-cmd")) {
        return false; // GUI / internal worker flags
    }
    static const QStringList cliCmds{
        QStringLiteral("--help"), QStringLiteral("-h"),
        QStringLiteral("--version"), QStringLiteral("-v"),
        QStringLiteral("discover"), QStringLiteral("devices"),
        QStringLiteral("send"), QStringLiteral("receive"),
        QStringLiteral("remote"), QStringLiteral("pair"),
        QStringLiteral("transfers"), QStringLiteral("pause"),
        QStringLiteral("resume"), QStringLiteral("cancel"),
        QStringLiteral("retry"), QStringLiteral("status"),
        QStringLiteral("history"), QStringLiteral("trust"),
        QStringLiteral("integrate"), QStringLiteral("settings")
    };
    if (cliCmds.contains(a1)) {
        if (a1 == QLatin1String("send")) {
            // Only treat `--to` / `--qr` BEFORE `--` as CLI headless send flags!
            // Without `--to`/`--qr` (e.g. Thunar `zendrop send -- %F`), forward to desktop GUI.
            const int dd = args.indexOf(QStringLiteral("--"));
            const QStringList opts = (dd > 0) ? args.mid(0, dd) : args;
            if (!opts.contains(QStringLiteral("--to")) && !opts.contains(QStringLiteral("--qr")))
                return false;
        }
        return true;
    }
    return false;
}

int CliHandler::run(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("ZenDrop"));
    app.setApplicationVersion(QStringLiteral("1.1.0"));

    const QStringList args = app.arguments();
    const int endOfOptsIdx = args.indexOf(QStringLiteral("--"));
    // Strict POSIX `--` end-of-options boundary (CWE-88): never interpret filenames after `--` as CLI flags!
    const QStringList optArgs = (endOfOptsIdx > 0) ? args.mid(0, endOfOptsIdx) : args;
    const QString cmd = optArgs.size() >= 2 ? optArgs[1] : QStringLiteral("--help");
    const bool jsonMode = optArgs.contains(QStringLiteral("--json"));

    if (cmd == QLatin1String("--help") || cmd == QLatin1String("-h") ||
        optArgs.contains(QStringLiteral("--help")) || optArgs.contains(QStringLiteral("-h"))) {
        printHelp();
        return 0;
    }
    if (cmd == QLatin1String("--version") || cmd == QLatin1String("-v")) {
        std::cout << "ZenDrop 1.1.0 (Protocol v" << static_cast<int>(kProtocolVersion) << ")\n";
        return 0;
    }

    ConfigStore cfg;
    QString err;
    if (!cfg.init({}, &err)) {
        std::cerr << "zendrop: config error: " << err.toStdString() << "\n";
        return 1;
    }
    Identity ident;
    if (!ident.loadOrGenerate(cfg.identityDir(), &err)) {
        std::cerr << "zendrop: identity error: " << err.toStdString() << "\n";
        return 1;
    }

    // -------------------------------------------------------------------------
    // STATUS
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("status")) {
        QJsonObject liveResp;
        const bool guiRunning = SingleInstance::sendCommand(
            QJsonObject{{QStringLiteral("action"), QStringLiteral("status")}}, &liveResp, 300);
        const auto env = EnvironmentDetector::detect(false);
        QJsonObject out;
        out[QStringLiteral("version")] = QStringLiteral("1.1.0");
        out[QStringLiteral("deviceId")] = ident.deviceId();
        out[QStringLiteral("shortFingerprint")] = ident.shortFingerprint();
        out[QStringLiteral("deviceName")] = cfg.settings().deviceName;
        out[QStringLiteral("receiveDir")] = cfg.settings().receiveDir;
        out[QStringLiteral("discoverable")] = cfg.settings().discoverable;
        out[QStringLiteral("localAddress")] = EnvironmentDetector::primaryLanAddress(cfg.settings().preferredInterface);
        out[QStringLiteral("guiInstanceRunning")] = guiRunning;
        if (guiRunning) out[QStringLiteral("live")] = liveResp;
        out[QStringLiteral("environment")] = EnvironmentDetector::toJson(env);
        if (jsonMode) {
            std::cout << QJsonDocument(out).toJson(QJsonDocument::Indented).toStdString();
        } else {
            std::cout << "ZenDrop v1.1.0\n"
                      << "  Device      : " << cfg.settings().deviceName.toStdString() << " (" << ident.shortFingerprint().toStdString() << ")\n"
                      << "  LAN Address : " << out[QStringLiteral("localAddress")].toString().toStdString() << "\n"
                      << "  Receive Dir : " << cfg.settings().receiveDir.toStdString() << "\n"
                      << "  Desktop     : " << env.desktopEnvironment.toStdString() << " [" << env.desktopId.toStdString() << "] / "
                      << env.displayServer.toStdString() << " (" << env.compositor.toStdString() << ")\n"
                      << "  Visual Tier : " << env.visualTier.toStdString() << " (" << env.overlayMode.toStdString() << ")\n"
                      << "  Running GUI : " << (guiRunning ? "yes" : "no") << "\n";
        }
        return 0;
    }

    // -------------------------------------------------------------------------
    // INTEGRATE (status | install | uninstall) [--fm auto|all|thunar|dolphin|...]
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("integrate")) {
        QString sub = QStringLiteral("status");
        if (args.size() >= 3 && !args[2].startsWith(QLatin1String("--")))
            sub = args[2].trimmed().toLower();

        QString targetFm = QStringLiteral("auto");
        const int fmi = optArgs.indexOf(QStringLiteral("--fm"));
        if (fmi > 0 && fmi + 1 < optArgs.size())
            targetFm = optArgs[fmi + 1].trimmed().toLower();

        if (sub == QLatin1String("install")) {
            QStringList changed;
            QString fmErr;
            bool ok = true;
            if (targetFm == QLatin1String("auto")) {
                FileManagerAdapter::installDetected(&changed, &fmErr);
                ok = fmErr.isEmpty() || !changed.isEmpty();
            } else if (targetFm == QLatin1String("all")) {
                for (const auto& st : FileManagerAdapter::listAll()) {
                    if (FileManagerAdapter::install(st.id, &fmErr))
                        changed.append(st.id);
                    else
                        ok = false;
                }
            } else {
                ok = FileManagerAdapter::install(targetFm, &fmErr);
                if (ok) changed.append(targetFm);
            }
            SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("reload_settings")}}, nullptr, 150);
            if (jsonMode) {
                QJsonArray arr;
                for (const QString& id : changed) arr.append(id);
                QJsonObject o{{QStringLiteral("ok"), ok}, {QStringLiteral("action"), QStringLiteral("install")}, {QStringLiteral("installed"), arr}};
                if (!fmErr.isEmpty()) o[QStringLiteral("error")] = fmErr;
                std::cout << QJsonDocument(o).toJson(QJsonDocument::Indented).toStdString();
            } else if (ok) {
                std::cout << "Enabled 'Share with ZenDrop' for: "
                          << (changed.isEmpty() ? "(none detected)" : changed.join(QStringLiteral(", ")).toStdString()) << "\n";
            } else {
                std::cerr << "zendrop integrate: " << fmErr.toStdString() << "\n";
            }
            return ok ? 0 : 1;
        }

        if (sub == QLatin1String("uninstall") || sub == QLatin1String("remove")) {
            QStringList removed;
            QString fmErr;
            bool ok = true;
            if (targetFm == QLatin1String("auto") || targetFm == QLatin1String("all")) {
                for (const auto& st : FileManagerAdapter::listAll()) {
                    if (st.actionInstalled) {
                        if (FileManagerAdapter::uninstall(st.id, &fmErr))
                            removed.append(st.id);
                        else
                            ok = false;
                    }
                }
            } else {
                ok = FileManagerAdapter::uninstall(targetFm, &fmErr);
                if (ok) removed.append(targetFm);
            }
            SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("reload_settings")}}, nullptr, 150);
            if (jsonMode) {
                QJsonArray arr;
                for (const QString& id : removed) arr.append(id);
                QJsonObject o{{QStringLiteral("ok"), ok}, {QStringLiteral("action"), QStringLiteral("uninstall")}, {QStringLiteral("removed"), arr}};
                if (!fmErr.isEmpty()) o[QStringLiteral("error")] = fmErr;
                std::cout << QJsonDocument(o).toJson(QJsonDocument::Indented).toStdString();
            } else if (ok) {
                std::cout << "Removed 'Share with ZenDrop' from: "
                          << (removed.isEmpty() ? "(none installed)" : removed.join(QStringLiteral(", ")).toStdString()) << "\n";
            } else {
                std::cerr << "zendrop integrate: " << fmErr.toStdString() << "\n";
            }
            return ok ? 0 : 1;
        }

        // Default: status
        const auto list = FileManagerAdapter::listAll();
        if (jsonMode) {
            std::cout << QJsonDocument(FileManagerAdapter::toJsonArray(list)).toJson(QJsonDocument::Indented).toStdString();
        } else {
            std::cout << "ZenDrop File Manager Context-Menu Integrations (\"Share with ZenDrop\"):\n";
            for (const auto& st : list) {
                std::cout << "  - " << st.id.leftJustified(13).toStdString()
                          << " [" << (st.actionInstalled ? "ENABLED " : "disabled") << "] "
                          << (st.binaryPresent
                              ? ("detected (" + (st.binaryVersion.isEmpty() ? st.binaryName : st.binaryVersion).toStdString() + ")")
                              : "not found on PATH")
                          << " -> " << st.targetPath.toStdString() << "\n";
            }
        }
        return 0;
    }

    // -------------------------------------------------------------------------
    // HISTORY (with --clear, --filter, --search, --json)
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("history")) {
        if (optArgs.contains(QStringLiteral("--clear"))) {
            cfg.clearHistory();
            std::cout << (jsonMode ? "{\"ok\":true,\"cleared\":true}\n" : "Transfer history cleared.\n");
            return 0;
        }
        QString filterTag = QStringLiteral("all");
        QString searchQuery;
        const int fi = optArgs.indexOf(QStringLiteral("--filter"));
        if (fi > 0 && fi + 1 < optArgs.size())
            filterTag = optArgs[fi + 1].trimmed().toLower();
        const int si = optArgs.indexOf(QStringLiteral("--search"));
        if (si > 0 && si + 1 < optArgs.size())
            searchQuery = optArgs[si + 1].trimmed().toLower();

        const auto rawList = cfg.listHistory(200);
        QList<HistoryEntry> list;
        for (const auto& h : rawList) {
            if (filterTag == QLatin1String("send") && h.direction != QLatin1String("send")) continue;
            if (filterTag == QLatin1String("receive") && h.direction != QLatin1String("receive")) continue;
            if (filterTag == QLatin1String("nearby") && h.transport != QLatin1String("nearby")) continue;
            if (filterTag == QLatin1String("remote") && h.transport != QLatin1String("remote")) continue;
            if (filterTag == QLatin1String("completed") && h.status != QLatin1String("completed")) continue;
            if (filterTag == QLatin1String("failed") &&
                h.status != QLatin1String("failed") &&
                h.status != QLatin1String("cancelled") &&
                h.status != QLatin1String("rejected")) continue;
            if (!searchQuery.isEmpty()) {
                const QString hay = (h.fileSummary + QLatin1Char(' ') + h.peerName + QLatin1Char(' ') +
                                     h.transport + QLatin1Char(' ') + h.routeMode + QLatin1Char(' ') + h.status).toLower();
                if (!hay.contains(searchQuery)) continue;
            }
            list.append(h);
        }

        if (jsonMode) {
            QJsonArray arr;
            for (const auto& h : list) {
                arr.append(QJsonObject{
                    {QStringLiteral("transferId"), h.transferId},
                    {QStringLiteral("direction"), h.direction},
                    {QStringLiteral("transport"), h.transport},
                    {QStringLiteral("routeMode"), h.routeMode},
                    {QStringLiteral("peerName"), h.peerName},
                    {QStringLiteral("fileSummary"), h.fileSummary},
                    {QStringLiteral("fileCount"), h.fileCount},
                    {QStringLiteral("totalBytes"), h.totalBytes},
                    {QStringLiteral("status"), h.status},
                    {QStringLiteral("verified"), h.verified},
                    {QStringLiteral("isTextNote"), h.isTextNote},
                    {QStringLiteral("sha256"), h.sha256},
                    {QStringLiteral("destPath"), h.destPath},
                    {QStringLiteral("finishedAt"), h.finishedAt}
                });
            }
            std::cout << QJsonDocument(arr).toJson(QJsonDocument::Indented).toStdString();
        } else if (list.isEmpty()) {
            std::cout << "No matching transfer history.\n";
        } else {
            for (const auto& h : list) {
                std::cout << "[" << h.status.toStdString() << (h.verified ? " · SHA-256" : "") << "] "
                          << h.direction.toStdString() << " (" << h.transport.toStdString() << " / " << h.routeMode.toStdString() << ") "
                          << h.fileSummary.toStdString()
                          << " (" << h.totalBytes << " B) peer=" << h.peerName.toStdString() << "\n";
            }
        }
        return 0;
    }

    // -------------------------------------------------------------------------
    // TRUST (list | rename <id> <name> | revoke <id>)
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("trust")) {
        const QString sub = args.size() >= 3 ? args[2] : QStringLiteral("list");
        if (sub == QLatin1String("revoke") && args.size() >= 4) {
            const bool ok = cfg.revokeTrustedPeer(args[3]);
            if (ok) SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("reload_settings")}}, nullptr, 150);
            if (jsonMode)
                std::cout << (ok ? "{\"ok\":true,\"revoked\":true}\n" : "{\"ok\":false,\"error\":\"not_found\"}\n");
            else
                std::cout << (ok ? "Revoked trusted peer.\n" : "Trusted peer not found.\n");
            return ok ? 0 : 1;
        }
        if (sub == QLatin1String("rename") && args.size() >= 5) {
            const QString id = args[3];
            QStringList nameParts;
            for (int i = 4; i < args.size(); ++i) {
                if (args[i] != QLatin1String("--json"))
                    nameParts.append(args[i]);
            }
            const QString newAlias = nameParts.join(QLatin1Char(' ')).trimmed();
            const bool ok = cfg.renameTrustedPeer(id, newAlias);
            if (ok) SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("reload_settings")}}, nullptr, 150);
            if (jsonMode) {
                std::cout << QJsonDocument(QJsonObject{{QStringLiteral("ok"), ok}, {QStringLiteral("deviceId"), id}, {QStringLiteral("customAlias"), newAlias}})
                                 .toJson(QJsonDocument::Compact).toStdString() << "\n";
            } else {
                std::cout << (ok ? ("Renamed trusted peer to \"" + newAlias.toStdString() + "\".\n") : "Trusted peer not found.\n");
            }
            return ok ? 0 : 1;
        }
        const auto list = cfg.listTrustedPeers();
        if (jsonMode) {
            QJsonArray arr;
            for (const auto& p : list) {
                arr.append(QJsonObject{
                    {QStringLiteral("deviceId"), p.deviceId},
                    {QStringLiteral("displayName"), p.effectiveName()},
                    {QStringLiteral("rawDisplayName"), p.displayName},
                    {QStringLiteral("customAlias"), p.customAlias},
                    {QStringLiteral("fingerprint"), p.fingerprint},
                    {QStringLiteral("autoAccept"), p.autoAcceptTransfers},
                    {QStringLiteral("lastSeen"), p.lastSeen}
                });
            }
            std::cout << QJsonDocument(arr).toJson(QJsonDocument::Indented).toStdString();
        } else if (list.isEmpty()) {
            std::cout << "No trusted devices pinned.\n";
        } else {
            for (const auto& p : list) {
                std::cout << p.deviceId.toStdString() << "  " << p.effectiveName().toStdString()
                          << "  fp=" << p.fingerprint.left(16).toStdString()
                          << "...  last_seen=" << QDateTime::fromSecsSinceEpoch(p.lastSeen).toString(Qt::ISODate).toStdString() << "\n";
            }
        }
        return 0;
    }

    // -------------------------------------------------------------------------
    // TRANSFERS / PAUSE / RESUME / CANCEL / RETRY (authenticated local IPC)
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("transfers")) {
        QJsonObject resp;
        if (!SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("list_transfers")}}, &resp, 500)) {
            if (jsonMode) std::cout << "[]\n";
            else std::cout << "No running ZenDrop instance (0 active transfers).\n";
            return 0;
        }
        const QJsonArray arr = resp.value(QStringLiteral("transfers")).toArray();
        if (jsonMode) {
            std::cout << QJsonDocument(arr).toJson(QJsonDocument::Indented).toStdString();
        } else if (arr.isEmpty()) {
            std::cout << "No active or queued transfers.\n";
        } else {
            for (const QJsonValue& v : arr) {
                const QJsonObject t = v.toObject();
                const int pct = static_cast<int>(t.value(QStringLiteral("progress")).toDouble() * 100.0);
                std::cout << t.value(QStringLiteral("transferId")).toString().toStdString()
                          << "  [" << t.value(QStringLiteral("status")).toString().toStdString() << "] "
                          << pct << "%  "
                          << t.value(QStringLiteral("fileSummary")).toString().toStdString()
                          << " -> " << t.value(QStringLiteral("peerName")).toString().toStdString()
                          << " (" << t.value(QStringLiteral("speedText")).toString().toStdString() << ")\n";
            }
        }
        return 0;
    }

    if (cmd == QLatin1String("pause") || cmd == QLatin1String("resume") ||
        cmd == QLatin1String("cancel") || cmd == QLatin1String("retry")) {
        if (args.size() < 3 || args[2].startsWith(QLatin1String("--"))) {
            std::cerr << "Usage: zendrop " << cmd.toStdString() << " <transfer-id>\n";
            return 2;
        }
        const QString tid = args[2];
        const QString ipcAct = cmd + QStringLiteral("_transfer");
        QJsonObject resp;
        if (!SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), ipcAct}, {QStringLiteral("transferId"), tid}}, &resp, 800)) {
            std::cerr << "zendrop: no running ZenDrop instance found.\n";
            return 1;
        }
        const bool ok = resp.value(QStringLiteral("ok")).toBool(false);
        if (jsonMode) {
            std::cout << QJsonDocument(QJsonObject{{QStringLiteral("ok"), ok}, {QStringLiteral("action"), cmd}, {QStringLiteral("transferId"), tid}})
                             .toJson(QJsonDocument::Compact).toStdString() << "\n";
        } else {
            std::cout << (ok ? ("Transfer " + tid.toStdString() + ": " + cmd.toStdString() + " OK.\n")
                             : ("Unable to " + cmd.toStdString() + " transfer " + tid.toStdString() + ".\n"));
        }
        return ok ? 0 : 1;
    }

    // -------------------------------------------------------------------------
    // PAIR ([<zendrop://pair/v1?...>] [--qr] [--json])
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("pair")) {
        QString targetUri;
        const bool showQr = args.contains(QStringLiteral("--qr"));
        for (int i = 2; i < args.size(); ++i) {
            if (!args[i].startsWith(QLatin1String("--"))) {
                targetUri = args[i];
                break;
            }
        }

        if (targetUri.isEmpty()) {
            QJsonObject resp;
            QString uri;
            QString addr = EnvironmentDetector::primaryLanAddress(cfg.settings().preferredInterface);
            int port = 0;
            if (SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("pair_info")}}, &resp, 400) &&
                resp.value(QStringLiteral("ok")).toBool()) {
                uri = resp.value(QStringLiteral("pairUri")).toString();
                addr = resp.value(QStringLiteral("localAddress")).toString(addr);
                port = resp.value(QStringLiteral("listenPort")).toInt();
            } else {
                TransferEngine tmpEng(&ident, &cfg);
                if (!tmpEng.startListening(cfg.settings().listenPort, &err)) {
                    std::cerr << "zendrop pair: " << err.toStdString() << "\n";
                    return 1;
                }
                port = tmpEng.listenPort();
                uri = tmpEng.buildLocalPairQrUri(addr);
            }
            if (jsonMode) {
                std::cout << QJsonDocument(QJsonObject{
                    {QStringLiteral("pairUri"), uri},
                    {QStringLiteral("localAddress"), addr},
                    {QStringLiteral("listenPort"), port},
                    {QStringLiteral("shortFingerprint"), ident.shortFingerprint()}
                }).toJson(QJsonDocument::Indented).toStdString();
            } else {
                std::cout << "ZenDrop Pairing URI (" << ident.shortFingerprint().toStdString() << "):\n  " << uri.toStdString() << "\n";
                if (showQr) {
                    const QString qrAscii = renderTerminalQrFromSvgUri(uri);
                    if (!qrAscii.isEmpty())
                        std::cout << "\n" << qrAscii.toStdString() << "\n";
                }
            }
            return 0;
        }

        const PairQrPayload qr = Protocol::decodePairQrUri(targetUri);
        if (!qr.valid) {
            std::cerr << "zendrop pair: invalid or incompatible pairing URI.\n";
            return 2;
        }

        TransferEngine engine(&ident, &cfg);
        int exitCode = 1;
        QObject::connect(&engine, &TransferEngine::connectionConfirmed, &app, [&](const PeerSessionInfo& s) {
            TrustedPeer tp;
            cfg.findTrustedById(s.peerDeviceId, &tp);
            tp.deviceId = s.peerDeviceId;
            tp.fingerprint = s.peerFingerprint;
            tp.displayName = s.peerDisplayName;
            tp.avatarId = s.peerAvatarId;
            if (tp.addedAt <= 0) tp.addedAt = QDateTime::currentSecsSinceEpoch();
            tp.lastSeen = QDateTime::currentSecsSinceEpoch();
            cfg.upsertTrustedPeer(tp);
            SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("reload_settings")}}, nullptr, 150);

            if (jsonMode) {
                std::cout << QJsonDocument(QJsonObject{
                    {QStringLiteral("ok"), true},
                    {QStringLiteral("deviceId"), s.peerDeviceId},
                    {QStringLiteral("peerName"), s.peerDisplayName},
                    {QStringLiteral("sasCode"), s.sasCode}
                }).toJson(QJsonDocument::Compact).toStdString() << "\n";
            } else {
                std::cout << "Paired & pinned trusted device " << s.peerDisplayName.toStdString()
                          << " (" << s.peerShortFingerprint.toStdString() << ", SAS " << s.sasCode.toStdString() << ").\n";
            }
            engine.disconnectSession(s.sessionId);
            exitCode = 0;
            app.quit();
        });
        QObject::connect(&engine, &TransferEngine::connectionRejected, &app, [&](const QString&, const QString&, const QString& reason) {
            std::cerr << "Pairing declined: " << reason.toStdString() << "\n";
            exitCode = 2;
            app.quit();
        });
        QObject::connect(&engine, &TransferEngine::connectionFailed, &app, [&](const QString&, const QString& reason) {
            std::cerr << "Pairing failed: " << reason.toStdString() << "\n";
            exitCode = 1;
            app.quit();
        });
        engine.connectToPeer(qr.host, qr.port, qr.deviceId, qr.fingerprint, qr.token);
        app.exec();
        return exitCode;
    }

    // -------------------------------------------------------------------------
    // SETTINGS
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("settings")) {
        const QString sub = args.size() >= 3 ? args[2] : QStringLiteral("get");
        if (sub == QLatin1String("set") && args.size() >= 5) {
            const QString key = args[3];
            const QString raw = args[4];
            QJsonValue v(raw);
            if (raw == QLatin1String("true")) v = true;
            else if (raw == QLatin1String("false")) v = false;
            else {
                bool okInt = false;
                const int iv = raw.toInt(&okInt);
                if (okInt) {
                    v = iv;
                } else {
                    bool okDbl = false;
                    const double dv = raw.toDouble(&okDbl);
                    if (okDbl) v = dv;
                }
            }
            QString serr;
            if (!cfg.updateSettingFromJson(key, v, &serr)) {
                std::cerr << "zendrop settings error: " << serr.toStdString() << "\n";
                return 2;
            }
            SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("reload_settings")}}, nullptr, 150);
            std::cout << "Updated " << key.toStdString() << "\n";
            return 0;
        }
        std::cout << QJsonDocument(cfg.settingsToJson()).toJson(QJsonDocument::Indented).toStdString();
        return 0;
    }

    // -------------------------------------------------------------------------
    // DISCOVER / DEVICES
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("discover") || cmd == QLatin1String("devices")) {
        int timeoutSec = 3;
        const int ti = args.indexOf(QStringLiteral("--timeout"));
        if (ti > 0 && ti + 1 < args.size())
            timeoutSec = qBound(1, args[ti + 1].toInt(), 20);

        DiscoveryService disc;
        QHash<QString, bool> tmap;
        QHash<QString, QString> amap;
        for (const auto& tp : cfg.listTrustedPeers()) {
            tmap.insert(tp.deviceId, true);
            if (!tp.customAlias.trimmed().isEmpty())
                amap.insert(tp.deviceId, tp.customAlias.trimmed());
        }
        disc.markTrustedState(tmap, amap);
        disc.configure(ident.deviceId(), cfg.settings().deviceName, cfg.settings().avatarId, 0, cfg.settings().preferredInterface);
        disc.startBrowsing();

        QTimer::singleShot(timeoutSec * 1000, &app, &QCoreApplication::quit);
        app.exec();
        disc.stopAll();

        const auto peers = disc.peers();
        if (jsonMode) {
            QJsonArray arr;
            for (const auto& p : peers) {
                arr.append(QJsonObject{
                    {QStringLiteral("deviceId"), p.deviceId},
                    {QStringLiteral("displayName"), p.disambiguatedName},
                    {QStringLiteral("host"), p.host},
                    {QStringLiteral("port"), p.port},
                    {QStringLiteral("trusted"), p.trusted},
                    {QStringLiteral("compatible"), p.compatible},
                    {QStringLiteral("source"), p.source}
                });
            }
            std::cout << QJsonDocument(arr).toJson(QJsonDocument::Indented).toStdString();
        } else if (peers.isEmpty()) {
            std::cout << "No nearby ZenDrop devices found within " << timeoutSec << "s.\n";
        } else {
            for (const auto& p : peers) {
                std::cout << p.disambiguatedName.toStdString() << "  "
                          << p.host.toStdString() << ":" << p.port
                          << (p.trusted ? "  [trusted]" : "")
                          << "  [" << p.source.toStdString() << "]\n";
            }
        }
        return 0;
    }

    // -------------------------------------------------------------------------
    // REMOTE (Magic Wormhole headless send & receive)
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("remote")) {
        const QString sub = optArgs.size() >= 3 ? optArgs[2] : QString();
        QString mailboxOverride, relayOverride;
        const int mbi = optArgs.indexOf(QStringLiteral("--mailbox"));
        if (mbi > 0 && mbi + 1 < optArgs.size())
            mailboxOverride = optArgs[mbi + 1];
        const int rli = optArgs.indexOf(QStringLiteral("--relay"));
        if (rli > 0 && rli + 1 < optArgs.size())
            relayOverride = optArgs[rli + 1];
        if (!mailboxOverride.isEmpty() || !relayOverride.isEmpty()) {
            // Apply strictly as transient session overrides — never persist temporary CLI flags into settings.json!
            AppSettings s = cfg.settings();
            if (!mailboxOverride.isEmpty()) s.remoteMailboxUrl = mailboxOverride;
            if (!relayOverride.isEmpty()) s.remoteTransitRelay = relayOverride;
            cfg.setTransientSettings(s);
        }

        if (sub == QLatin1String("send")) {
            QStringList filePaths;
            QString stagedTempNote;
            bool isTextNote = false;
            bool afterDd = false;

            for (int i = 3; i < args.size(); ++i) {
                if (afterDd) {
                    if (!args[i].isEmpty()) filePaths.append(args[i]);
                    continue;
                }
                if (args[i] == QLatin1String("--")) {
                    afterDd = true;
                } else if ((args[i] == QLatin1String("--mailbox") || args[i] == QLatin1String("--relay")) && i + 1 < args.size()) {
                    ++i;
                } else if (args[i] == QLatin1String("--text") && i + 1 < args.size()) {
                    const QString txt = args[++i];
                    if (!SafeFs::writeStagedTextNote(cfg.cacheDir() + QStringLiteral("/staged-notes"),
                                                     QStringLiteral("ZenDrop-Note"), txt, &stagedTempNote, &err)) {
                        std::cerr << "zendrop remote send: " << err.toStdString() << "\n";
                        return 2;
                    }
                    filePaths.append(stagedTempNote);
                    isTextNote = true;
                } else if (args[i] == QLatin1String("--clipboard")) {
                    QString cbTxt;
                    if (!readExplicitClipboardOnce(&cbTxt, &err) ||
                        !SafeFs::writeStagedTextNote(cfg.cacheDir() + QStringLiteral("/staged-notes"),
                                                     QStringLiteral("ZenDrop-Clipboard"), cbTxt, &stagedTempNote, &err)) {
                        std::cerr << "zendrop remote send: " << err.toStdString() << "\n";
                        return 2;
                    }
                    filePaths.append(stagedTempNote);
                    isTextNote = true;
                } else if (!args[i].startsWith(QLatin1String("--"))) {
                    filePaths.append(args[i]);
                }
            }

            if (filePaths.isEmpty()) {
                std::cerr << "Usage: zendrop remote send [--text <str> | --clipboard | [--] <paths...>]\n";
                return 2;
            }

            WormholeEngine wh(&cfg);
            int exitCode = 1;
            QObject::connect(&wh, &WormholeEngine::invitationCreated, &app, [&](const QString& code, int expirySec) {
                if (jsonMode) {
                    std::cout << QJsonDocument(QJsonObject{
                        {QStringLiteral("event"), QStringLiteral("invitation_ready")},
                        {QStringLiteral("code"), code},
                        {QStringLiteral("expiresInSec"), expirySec}
                    }).toJson(QJsonDocument::Compact).toStdString() << "\n" << std::flush;
                } else {
                    std::cout << "One-Time Connection Code: " << code.toStdString()
                              << "  (expires in " << expirySec << "s)\n"
                              << "Waiting for recipient to enter code...\n" << std::flush;
                }
            });
            QObject::connect(&wh, &WormholeEngine::senderPeerAuthenticated, &app,
                             [&](const QString&, const QString& peerName, const QString& verifier, int, qint64, const QStringList&) {
                if (!jsonMode) {
                    std::cout << "Authenticated with " << peerName.toStdString()
                              << " (Verifier " << verifier.toStdString() << ") — awaiting recipient approval...\n" << std::flush;
                }
            });
            QObject::connect(&wh, &WormholeEngine::transferSucceeded, &app,
                             [&](const QString& sid, bool, const QString& peerName, const QString& summary,
                                 int fCount, qint64 totBytes, const QString& shaHex, const QString&, const QString& transportMode) {
                const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
                HistoryEntry h;
                h.transferId = sid;
                h.direction = QStringLiteral("send");
                h.transport = QStringLiteral("remote");
                h.routeMode = transportMode;
                h.peerId = QStringLiteral("wormhole");
                h.peerName = peerName;
                h.fileSummary = summary;
                h.fileCount = fCount;
                h.totalBytes = totBytes;
                h.transferredBytes = totBytes;
                h.status = QStringLiteral("completed");
                h.verified = true;
                h.isTextNote = isTextNote;
                h.sha256 = shaHex;
                if (!isTextNote) h.sourcePaths = filePaths;
                h.createdAt = nowSec;
                h.finishedAt = nowSec;
                cfg.recordHistory(h);

                if (jsonMode) {
                    std::cout << QJsonDocument(QJsonObject{
                        {QStringLiteral("ok"), true},
                        {QStringLiteral("transportMode"), transportMode},
                        {QStringLiteral("sha256"), shaHex},
                        {QStringLiteral("bytes"), totBytes}
                    }).toJson(QJsonDocument::Compact).toStdString() << "\n" << std::flush;
                } else {
                    std::cout << "Remote transfer verified (SHA-256) via " << transportMode.toStdString() << ".\n";
                }
                exitCode = 0;
                app.quit();
            });
            QObject::connect(&wh, &WormholeEngine::sessionEnded, &app, [&](WormholeEngine::State st, const QString& reason) {
                if (st != WormholeEngine::State::Completed) {
                    std::cerr << "Remote transfer ended: " << reason.toStdString() << "\n";
                    exitCode = (st == WormholeEngine::State::Declined) ? 2 : 1;
                    app.quit();
                }
            });

            if (!wh.startSendInvitation(filePaths, &err, isTextNote)) {
                if (!stagedTempNote.isEmpty()) QFile::remove(stagedTempNote);
                std::cerr << "zendrop remote send: " << err.toStdString() << "\n";
                return 1;
            }
            app.exec();
            if (!stagedTempNote.isEmpty()) QFile::remove(stagedTempNote);
            return exitCode;
        }

        if (sub == QLatin1String("receive")) {
            QString code;
            QString conflictPolicy = cfg.settings().conflictPolicy;
            const bool autoYes = optArgs.contains(QStringLiteral("--yes"));
            const int ci = optArgs.indexOf(QStringLiteral("--conflict"));
            if (ci > 0 && ci + 1 < optArgs.size())
                conflictPolicy = optArgs[ci + 1].trimmed().toLower();
            for (int i = 3; i < args.size(); ++i) {
                if ((args[i] == QLatin1String("--conflict") || args[i] == QLatin1String("--mailbox") || args[i] == QLatin1String("--relay")) && i + 1 < args.size()) {
                    ++i;
                    continue;
                }
                if (!args[i].startsWith(QLatin1String("--"))) {
                    code = args[i];
                    break;
                }
            }
            if (code.isEmpty()) {
                std::cerr << "Usage: zendrop remote receive <code-words> [--yes] [--conflict keep_both|skip|replace]\n";
                return 2;
            }

            WormholeEngine wh(&cfg);
            int exitCode = 1;
            QObject::connect(&wh, &WormholeEngine::receiverOfferAuthenticated, &app, [&](const RemoteOfferInfo& offer) {
                const bool hasConflict = SafeFs::hasDestinationConflict(cfg.settings().receiveDir, {offer.primaryName});
                if (autoYes && !(conflictPolicy == QLatin1String("replace") && hasConflict && !args.contains(QStringLiteral("--confirm-replace")))) {
                    wh.acceptIncomingOffer(conflictPolicy);
                    return;
                }
                std::cout << "Authenticated remote offer from " << offer.senderName.toStdString()
                          << " (Verifier " << offer.verifierCode.toStdString() << "):\n"
                          << "  Payload: " << offer.primaryName.toStdString()
                          << " (" << offer.fileCount << " item(s), " << offer.uncompressedBytes << " bytes)\n";
                if (conflictPolicy == QLatin1String("replace") && hasConflict) {
                    std::cout << "  WARNING: Existing file(s) in " << cfg.settings().receiveDir.toStdString()
                              << " will be OVERWRITTEN!\n";
                }
                std::cout << "Accept incoming transfer? [y/N]: " << std::flush;
                std::string ans;
                if (std::getline(std::cin, ans) && !ans.empty() && (ans[0] == 'y' || ans[0] == 'Y'))
                    wh.acceptIncomingOffer(conflictPolicy);
                else
                    wh.declineIncomingOffer();
            });
            QObject::connect(&wh, &WormholeEngine::transferSucceeded, &app,
                             [&](const QString& sid, bool, const QString& peerName, const QString& summary,
                                 int fCount, qint64 totBytes, const QString& shaHex, const QString& savedPath, const QString& transportMode) {
                const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
                HistoryEntry h;
                h.transferId = sid;
                h.direction = QStringLiteral("receive");
                h.transport = QStringLiteral("remote");
                h.routeMode = transportMode;
                h.peerId = QStringLiteral("wormhole");
                h.peerName = peerName;
                h.fileSummary = summary;
                h.fileCount = fCount;
                h.totalBytes = totBytes;
                h.transferredBytes = totBytes;
                h.status = QStringLiteral("completed");
                h.verified = true;
                h.sha256 = shaHex;
                h.destPath = savedPath;
                h.createdAt = nowSec;
                h.finishedAt = nowSec;
                cfg.recordHistory(h);

                if (jsonMode) {
                    std::cout << QJsonDocument(QJsonObject{
                        {QStringLiteral("ok"), true},
                        {QStringLiteral("savedPath"), savedPath},
                        {QStringLiteral("transportMode"), transportMode},
                        {QStringLiteral("sha256"), shaHex}
                    }).toJson(QJsonDocument::Compact).toStdString() << "\n" << std::flush;
                } else {
                    std::cout << "Verified SHA-256 remote transfer saved -> " << savedPath.toStdString() << "\n";
                }
                exitCode = 0;
                app.quit();
            });
            QObject::connect(&wh, &WormholeEngine::sessionEnded, &app, [&](WormholeEngine::State st, const QString& reason) {
                if (st != WormholeEngine::State::Completed) {
                    std::cerr << "Remote receive ended: " << reason.toStdString() << "\n";
                    exitCode = (st == WormholeEngine::State::Declined) ? 2 : 1;
                    app.quit();
                }
            });

            if (!wh.startReceiveWithCode(code, &err)) {
                std::cerr << "zendrop remote receive: " << err.toStdString() << "\n";
                return 1;
            }
            app.exec();
            return exitCode;
        }

        std::cerr << "Usage: zendrop remote <send|receive> ...\n";
        return 2;
    }

    // -------------------------------------------------------------------------
    // RECEIVE (headless nearby TLS 1.3 receiver)
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("receive")) {
        QJsonObject liveResp;
        if (SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("status")}}, &liveResp, 200)) {
            std::cerr << "ZenDrop is already listening (port " << liveResp.value(QStringLiteral("listenPort")).toInt() << "). Use the running instance.\n";
            return 3;
        }
        quint16 port = cfg.settings().listenPort;
        const int pi = args.indexOf(QStringLiteral("--port"));
        if (pi > 0 && pi + 1 < args.size())
            port = static_cast<quint16>(qBound(0, args[pi + 1].toInt(), 65535));

        TransferEngine engine(&ident, &cfg);
        if (!engine.startListening(port, &err)) {
            std::cerr << "Failed to bind receiver: " << err.toStdString() << "\n";
            return 1;
        }
        DiscoveryService disc;
        disc.configure(ident.deviceId(), cfg.settings().deviceName, cfg.settings().avatarId, engine.listenPort(), cfg.settings().preferredInterface);
        disc.setDiscoverable(true);

        const QString addr = EnvironmentDetector::primaryLanAddress(cfg.settings().preferredInterface);
        std::cout << "ZenDrop listening on " << addr.toStdString() << ":" << engine.listenPort()
                  << " (fp " << ident.shortFingerprint().toStdString() << ")\n"
                  << "Pair URI: " << engine.buildLocalPairQrUri(addr).toStdString() << "\n"
                  << "Waiting for authenticated connection requests (Ctrl+C to stop)...\n" << std::flush;

        const bool autoAcceptTrusted = args.contains(QStringLiteral("--auto-accept-trusted"));

        QObject::connect(&engine, &TransferEngine::incomingConnectionRequest, &app, [&](const PeerSessionInfo& s) {
            if (autoAcceptTrusted && s.trusted) {
                std::cout << "\nAuto-accepted pinned trusted peer " << s.peerDisplayName.toStdString()
                          << " (SAS: " << s.sasCode.toStdString() << ")\n" << std::flush;
                engine.acceptConnection(s.sessionId, true, true);
                return;
            }
            std::cout << "\nIncoming connection from " << s.peerDisplayName.toStdString()
                      << " (" << (s.trusted ? "TRUSTED" : "UNVERIFIED") << ") SAS: " << s.sasCode.toStdString()
                      << "\nAccept? [y/N]: " << std::flush;
            std::string ans;
            if (std::getline(std::cin, ans) && (!ans.empty() && (ans[0] == 'y' || ans[0] == 'Y'))) {
                engine.acceptConnection(s.sessionId, false, true);
            } else {
                engine.declineConnection(s.sessionId);
            }
        });
        QObject::connect(&engine, &TransferEngine::incomingTransferOffer, &app, [&](const TransferState& ts) {
            QStringList rels;
            for (const auto& f : ts.files) rels.append(f.relativePath);
            const bool replaceConflict = (cfg.settings().conflictPolicy == QLatin1String("replace") &&
                                          SafeFs::hasDestinationConflict(cfg.settings().receiveDir, rels));
            if (autoAcceptTrusted && !replaceConflict) {
                TrustedPeer tp;
                if (cfg.findTrustedById(ts.peerDeviceId, &tp)) {
                    engine.acceptTransfer(ts.transferId);
                    return;
                }
            }
            std::cout << "Incoming transfer: " << ts.files.size() << " item(s), " << ts.totalBytes
                      << " bytes from " << ts.peerName.toStdString() << ".\n";
            if (replaceConflict) {
                std::cout << "  WARNING: Existing file(s) in " << cfg.settings().receiveDir.toStdString()
                          << " will be OVERWRITTEN (conflictPolicy=replace)!\n";
            }
            std::cout << "Accept? [y/N]: " << std::flush;
            std::string ans;
            if (std::getline(std::cin, ans) && (!ans.empty() && (ans[0] == 'y' || ans[0] == 'Y')))
                engine.acceptTransfer(ts.transferId);
            else
                engine.declineTransfer(ts.transferId);
        });
        QObject::connect(&engine, &TransferEngine::transferCompleted, &app, [&](const TransferState& ts) {
            std::cout << "Verified SHA-256 transfer complete -> " << ts.primaryDestPath.toStdString() << "\n" << std::flush;
        });
        return app.exec();
    }

    // -------------------------------------------------------------------------
    // SEND (files, folders, --text, --clipboard, single or multiple --to recipients!)
    // -------------------------------------------------------------------------
    if (cmd == QLatin1String("send")) {
        struct TargetSpec {
            QString host;
            quint16 port = 0;
            QString expectedId;
            QString expectedFp;
            QString pairTok;
        };
        QList<TargetSpec> targets;
        QStringList filePaths;
        QString stagedTempNote;
        bool isTextNote = false;
        bool afterDashDash = false;

        for (int i = 2; i < args.size(); ++i) {
            if (afterDashDash) {
                if (!args[i].isEmpty())
                    filePaths.append(args[i]);
                continue;
            }
            if (args[i] == QLatin1String("--")) {
                afterDashDash = true;
            } else if (args[i] == QLatin1String("--to") && i + 1 < args.size()) {
                const QString hp = args[++i];
                const int col = hp.lastIndexOf(QLatin1Char(':'));
                if (col > 0) {
                    TargetSpec ts;
                    ts.host = hp.left(col);
                    ts.port = static_cast<quint16>(hp.mid(col + 1).toUInt());
                    if (!ts.host.isEmpty() && ts.port > 0)
                        targets.append(ts);
                }
            } else if (args[i] == QLatin1String("--qr") && i + 1 < args.size()) {
                const PairQrPayload qr = Protocol::decodePairQrUri(args[++i]);
                if (!qr.valid) {
                    std::cerr << "Invalid ZenDrop QR pairing URI.\n";
                    return 2;
                }
                TargetSpec ts;
                ts.host = qr.host;
                ts.port = qr.port;
                ts.expectedId = qr.deviceId;
                ts.expectedFp = qr.fingerprint;
                ts.pairTok = qr.token;
                targets.append(ts);
            } else if (args[i] == QLatin1String("--text") && i + 1 < args.size()) {
                const QString txt = args[++i];
                if (!SafeFs::writeStagedTextNote(cfg.cacheDir() + QStringLiteral("/staged-notes"),
                                                 QStringLiteral("ZenDrop-Note"), txt, &stagedTempNote, &err)) {
                    std::cerr << "zendrop send: " << err.toStdString() << "\n";
                    return 2;
                }
                filePaths.append(stagedTempNote);
                isTextNote = true;
            } else if (args[i] == QLatin1String("--clipboard")) {
                QString cbTxt;
                if (!readExplicitClipboardOnce(&cbTxt, &err) ||
                    !SafeFs::writeStagedTextNote(cfg.cacheDir() + QStringLiteral("/staged-notes"),
                                                 QStringLiteral("ZenDrop-Clipboard"), cbTxt, &stagedTempNote, &err)) {
                    std::cerr << "zendrop send: " << err.toStdString() << "\n";
                    return 2;
                }
                filePaths.append(stagedTempNote);
                isTextNote = true;
            } else if (!args[i].startsWith(QLatin1String("--"))) {
                filePaths.append(args[i]);
            }
        }

        if (filePaths.isEmpty() || targets.isEmpty()) {
            if (!stagedTempNote.isEmpty()) QFile::remove(stagedTempNote);
            std::cerr << "Usage: zendrop send [--to <host:port>]... [--qr <uri>] [--text <str> | --clipboard] [--] [file-or-folder...]\n";
            return 2;
        }

        QList<SafeFileCandidate> previewCandidates;
        qint64 previewBytes = 0;
        QStringList previewNames;
        if (SafeFs::collectLocalSelection(filePaths, &previewCandidates, &previewBytes, &err)) {
            for (int i = 0; i < qMin<qsizetype>(8, previewCandidates.size()); ++i)
                previewNames.append(previewCandidates[i].relativePath.left(96));
        } else {
            if (!stagedTempNote.isEmpty()) QFile::remove(stagedTempNote);
            std::cerr << "zendrop send: " << err.toStdString() << "\n";
            return 2;
        }

        TransferEngine engine(&ident, &cfg);
        int remainingTargets = targets.size();
        int succeededTargets = 0;
        int lastFailCode = 1;

        auto checkAllDone = [&]() {
            if (remainingTargets <= 0)
                app.quit();
        };

        QObject::connect(&engine, &TransferEngine::connectionConfirmed, &app, [&](const PeerSessionInfo& s) {
            if (!jsonMode) {
                std::cout << "Authenticated TLS 1.3 session confirmed with " << s.peerDisplayName.toStdString()
                          << " (SAS " << s.sasCode.toStdString() << ")\n" << std::flush;
            }
            QString sendErr;
            if (engine.sendFiles(s.sessionId, filePaths, &sendErr, isTextNote).isEmpty()) {
                std::cerr << "Send failed (" << s.peerDisplayName.toStdString() << "): " << sendErr.toStdString() << "\n";
                --remainingTargets;
                checkAllDone();
            }
        });
        QObject::connect(&engine, &TransferEngine::transferUpdated, &app, [&](const TransferState& ts) {
            if (!jsonMode && targets.size() == 1 && ts.status == QLatin1String("active") && ts.totalBytes > 0) {
                const int pct = static_cast<int>((ts.transferredBytes * 100) / ts.totalBytes);
                std::cout << "\rSending: " << pct << "% (" << ts.transferredBytes << "/" << ts.totalBytes << " B)   " << std::flush;
            }
        });
        QObject::connect(&engine, &TransferEngine::transferCompleted, &app, [&](const TransferState& ts) {
            ++succeededTargets;
            --remainingTargets;
            if (!jsonMode)
                std::cout << "\nTransfer completed & SHA-256 verified (" << ts.peerName.toStdString() << ").\n";
            checkAllDone();
        });
        QObject::connect(&engine, &TransferEngine::transferFailed, &app, [&](const TransferState& ts) {
            std::cerr << "\nTransfer failed (" << ts.peerName.toStdString() << "): " << ts.errorMessage.toStdString() << "\n";
            --remainingTargets;
            checkAllDone();
        });
        QObject::connect(&engine, &TransferEngine::connectionRejected, &app, [&](const QString&, const QString& pname, const QString& reason) {
            std::cerr << "Connection rejected (" << pname.toStdString() << "): " << reason.toStdString() << "\n";
            lastFailCode = 2;
            --remainingTargets;
            checkAllDone();
        });
        QObject::connect(&engine, &TransferEngine::connectionFailed, &app, [&](const QString&, const QString& reason) {
            std::cerr << "Connection failed: " << reason.toStdString() << "\n";
            --remainingTargets;
            checkAllDone();
        });

        for (const TargetSpec& t : std::as_const(targets)) {
            engine.connectToPeer(t.host, t.port, t.expectedId, t.expectedFp, t.pairTok,
                                 previewCandidates.size(), previewBytes, previewNames);
        }
        app.exec();
        if (!stagedTempNote.isEmpty()) QFile::remove(stagedTempNote);
        if (jsonMode) {
            std::cout << QJsonDocument(QJsonObject{
                {QStringLiteral("ok"), succeededTargets == targets.size()},
                {QStringLiteral("targets"), targets.size()},
                {QStringLiteral("succeeded"), succeededTargets}
            }).toJson(QJsonDocument::Compact).toStdString() << "\n";
        }
        return (succeededTargets == targets.size()) ? 0 : lastFailCode;
    }

    printHelp();
    return 2;
}

} // namespace zendrop
