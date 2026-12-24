#include "CliHandler.h"

#include "../core/Config.h"
#include "../core/Discovery.h"
#include "../core/Environment.h"
#include "../core/Identity.h"
#include "../core/Protocol.h"
#include "../core/SingleInstance.h"
#include "../core/TransferEngine.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QTimer>
#include <iostream>

namespace zendrop {

namespace {
void printHelp() {
    std::cout
        << "ZenDrop v1.0.0 — Share seamlessly.\n\n"
        << "Usage:\n"
        << "  zendrop                                  Launch ZenDrop desktop application\n"
        << "  zendrop --background                     Start in opt-in background receiving mode\n"
        << "  zendrop discover [--timeout 4] [--json]  Discover nearby ZenDrop devices on LAN\n"
        << "  zendrop devices [--json]                 List currently discovered devices\n"
        << "  zendrop send <paths...> [--to HOST:PORT] [--qr URI] [--gui]\n"
        << "                                           Send files/folders (opens GUI if no --to/--qr)\n"
        << "  zendrop receive [--port N] [--auto-accept-trusted]\n"
        << "                                           Listen for encrypted incoming transfers\n"
        << "  zendrop status [--json]                  Show device identity, environment & status\n"
        << "  zendrop history [--clear] [--json]       View or clear transfer history\n"
        << "  zendrop trust [list|revoke <id>] [--json]Manage pinned trusted peer identities\n"
        << "  zendrop settings [get|set <key> <val>]   View or update local XDG settings\n"
        << "  zendrop --help | --version               Show help or version\n";
}
} // namespace

bool CliHandler::isCliCommand(const QStringList& args) {
    if (args.size() < 2) return false;
    const QString a1 = args[1];
    if (a1 == QLatin1String("--") || a1 == QLatin1String("--background") || a1 == QLatin1String("--preview-wave"))
        return false; // GUI flags
    static const QStringList cliCmds{
        QStringLiteral("--help"), QStringLiteral("-h"),
        QStringLiteral("--version"), QStringLiteral("-v"),
        QStringLiteral("discover"), QStringLiteral("devices"),
        QStringLiteral("send"), QStringLiteral("receive"),
        QStringLiteral("status"), QStringLiteral("history"),
        QStringLiteral("trust"), QStringLiteral("settings")
    };
    if (cliCmds.contains(a1)) {
        if (a1 == QLatin1String("send")) {
            // Only treat `--to` / `--qr` BEFORE `--` as CLI headless send flags!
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
    app.setApplicationVersion(QStringLiteral("1.0.0"));

    const QStringList args = app.arguments();
    const QString cmd = args.size() >= 2 ? args[1] : QStringLiteral("--help");
    const bool jsonMode = args.contains(QStringLiteral("--json"));

    if (cmd == QLatin1String("--help") || cmd == QLatin1String("-h") ||
        args.contains(QStringLiteral("--help")) || args.contains(QStringLiteral("-h"))) {
        printHelp();
        return 0;
    }
    if (cmd == QLatin1String("--version") || cmd == QLatin1String("-v")) {
        std::cout << "ZenDrop 1.0.0 (Protocol v" << static_cast<int>(kProtocolVersion) << ")\n";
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

    if (cmd == QLatin1String("status")) {
        QJsonObject liveResp;
        const bool guiRunning = SingleInstance::sendCommand(
            QJsonObject{{QStringLiteral("action"), QStringLiteral("status")}}, &liveResp, 300);
        const auto env = EnvironmentDetector::detect(false);
        QJsonObject out;
        out[QStringLiteral("version")] = QStringLiteral("1.0.0");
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
            std::cout << "ZenDrop v1.0.0\n"
                      << "  Device      : " << cfg.settings().deviceName.toStdString() << " (" << ident.shortFingerprint().toStdString() << ")\n"
                      << "  LAN Address : " << out[QStringLiteral("localAddress")].toString().toStdString() << "\n"
                      << "  Receive Dir : " << cfg.settings().receiveDir.toStdString() << "\n"
                      << "  Desktop     : " << env.desktopEnvironment.toStdString() << " / " << env.displayServer.toStdString()
                      << " (" << env.overlayMode.toStdString() << ")\n"
                      << "  Running GUI : " << (guiRunning ? "yes" : "no") << "\n";
        }
        return 0;
    }

    if (cmd == QLatin1String("history")) {
        if (args.contains(QStringLiteral("--clear"))) {
            cfg.clearHistory();
            std::cout << (jsonMode ? "{\"ok\":true,\"cleared\":true}\n" : "Transfer history cleared.\n");
            return 0;
        }
        const auto list = cfg.listHistory(50);
        if (jsonMode) {
            QJsonArray arr;
            for (const auto& h : list) {
                arr.append(QJsonObject{
                    {QStringLiteral("transferId"), h.transferId},
                    {QStringLiteral("direction"), h.direction},
                    {QStringLiteral("peerName"), h.peerName},
                    {QStringLiteral("fileSummary"), h.fileSummary},
                    {QStringLiteral("totalBytes"), h.totalBytes},
                    {QStringLiteral("status"), h.status},
                    {QStringLiteral("sha256"), h.sha256},
                    {QStringLiteral("destPath"), h.destPath}
                });
            }
            std::cout << QJsonDocument(arr).toJson(QJsonDocument::Indented).toStdString();
        } else if (list.isEmpty()) {
            std::cout << "No transfer history.\n";
        } else {
            for (const auto& h : list) {
                std::cout << "[" << h.status.toStdString() << "] "
                          << h.direction.toStdString() << " " << h.fileSummary.toStdString()
                          << " (" << h.totalBytes << " B) peer=" << h.peerName.toStdString() << "\n";
            }
        }
        return 0;
    }

    if (cmd == QLatin1String("trust")) {
        const QString sub = args.size() >= 3 ? args[2] : QStringLiteral("list");
        if (sub == QLatin1String("revoke") && args.size() >= 4) {
            const bool ok = cfg.revokeTrustedPeer(args[3]);
            std::cout << (ok ? "Revoked trusted peer.\n" : "Trusted peer not found.\n");
            return ok ? 0 : 1;
        }
        const auto list = cfg.listTrustedPeers();
        if (jsonMode) {
            QJsonArray arr;
            for (const auto& p : list) {
                arr.append(QJsonObject{
                    {QStringLiteral("deviceId"), p.deviceId},
                    {QStringLiteral("displayName"), p.displayName},
                    {QStringLiteral("fingerprint"), p.fingerprint},
                    {QStringLiteral("autoAccept"), p.autoAcceptTransfers}
                });
            }
            std::cout << QJsonDocument(arr).toJson(QJsonDocument::Indented).toStdString();
        } else if (list.isEmpty()) {
            std::cout << "No trusted devices pinned.\n";
        } else {
            for (const auto& p : list) {
                std::cout << p.deviceId.toStdString() << "  " << p.displayName.toStdString()
                          << "  fp=" << p.fingerprint.left(16).toStdString() << "...\n";
            }
        }
        return 0;
    }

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

    if (cmd == QLatin1String("discover") || cmd == QLatin1String("devices")) {
        int timeoutSec = 3;
        const int ti = args.indexOf(QStringLiteral("--timeout"));
        if (ti > 0 && ti + 1 < args.size())
            timeoutSec = qBound(1, args[ti + 1].toInt(), 20);

        DiscoveryService disc;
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
                          << "  [" << p.source.toStdString() << "]\n";
            }
        }
        return 0;
    }

    if (cmd == QLatin1String("receive")) {
        // Avoid duplicate receiving listener when GUI is already running!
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
            if (autoAcceptTrusted) {
                TrustedPeer tp;
                if (cfg.findTrustedById(ts.peerDeviceId, &tp)) {
                    engine.acceptTransfer(ts.transferId);
                    return;
                }
            }
            std::cout << "Incoming transfer: " << ts.files.size() << " file(s), " << ts.totalBytes
                      << " bytes from " << ts.peerName.toStdString() << ". Accept? [y/N]: " << std::flush;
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

    if (cmd == QLatin1String("send")) {
        QString targetHost;
        quint16 targetPort = 0;
        QString expectedId, expectedFp, pairTok;
        QStringList filePaths;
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
                    targetHost = hp.left(col);
                    targetPort = static_cast<quint16>(hp.mid(col + 1).toUInt());
                }
            } else if (args[i] == QLatin1String("--qr") && i + 1 < args.size()) {
                const PairQrPayload qr = Protocol::decodePairQrUri(args[++i]);
                if (!qr.valid) {
                    std::cerr << "Invalid ZenDrop QR pairing URI.\n";
                    return 2;
                }
                targetHost = qr.host;
                targetPort = qr.port;
                expectedId = qr.deviceId;
                expectedFp = qr.fingerprint;
                pairTok = qr.token;
            } else if (!args[i].startsWith(QLatin1String("--"))) {
                filePaths.append(args[i]);
            }
        }

        if (filePaths.isEmpty() || targetHost.isEmpty() || targetPort == 0) {
            std::cerr << "Usage: zendrop send [--to <host:port> | --qr <uri>] [--] <file-or-folder...>\n";
            return 2;
        }

        QList<SafeFileCandidate> previewCandidates;
        qint64 previewBytes = 0;
        QStringList previewNames;
        if (SafeFs::collectLocalSelection(filePaths, &previewCandidates, &previewBytes)) {
            for (int i = 0; i < qMin<qsizetype>(8, previewCandidates.size()); ++i)
                previewNames.append(previewCandidates[i].relativePath.left(96));
        }

        TransferEngine engine(&ident, &cfg);
        int exitCode = 1;
        QObject::connect(&engine, &TransferEngine::connectionConfirmed, &app, [&](const PeerSessionInfo& s) {
            std::cout << "Authenticated TLS 1.3 session confirmed with " << s.peerDisplayName.toStdString()
                      << " (SAS " << s.sasCode.toStdString() << ")\n" << std::flush;
            QString sendErr;
            if (engine.sendFiles(s.sessionId, filePaths, &sendErr).isEmpty()) {
                std::cerr << "Send failed: " << sendErr.toStdString() << "\n";
                exitCode = 1;
                app.quit();
            }
        });
        QObject::connect(&engine, &TransferEngine::transferUpdated, &app, [&](const TransferState& ts) {
            if (ts.status == QLatin1String("active") && ts.totalBytes > 0) {
                const int pct = static_cast<int>((ts.transferredBytes * 100) / ts.totalBytes);
                std::cout << "\rSending: " << pct << "% (" << ts.transferredBytes << "/" << ts.totalBytes << " B)   " << std::flush;
            }
        });
        QObject::connect(&engine, &TransferEngine::transferCompleted, &app, [&](const TransferState&) {
            std::cout << "\nTransfer completed & SHA-256 verified.\n";
            exitCode = 0;
            app.quit();
        });
        QObject::connect(&engine, &TransferEngine::transferFailed, &app, [&](const TransferState& ts) {
            std::cerr << "\nTransfer failed: " << ts.errorMessage.toStdString() << "\n";
            exitCode = 1;
            app.quit();
        });
        QObject::connect(&engine, &TransferEngine::connectionRejected, &app, [&](const QString&, const QString&, const QString& reason) {
            std::cerr << "Connection rejected: " << reason.toStdString() << "\n";
            exitCode = 2;
            app.quit();
        });
        QObject::connect(&engine, &TransferEngine::connectionFailed, &app, [&](const QString&, const QString& reason) {
            std::cerr << "Connection failed: " << reason.toStdString() << "\n";
            exitCode = 1;
            app.quit();
        });

        engine.connectToPeer(targetHost, targetPort, expectedId, expectedFp, pairTok,
                             previewCandidates.size(), previewBytes, previewNames);
        return app.exec(), exitCode;
    }

    printHelp();
    return 2;
}

} // namespace zendrop
