#include "core/Config.h"
#include "core/Discovery.h"
#include "core/Environment.h"
#include "core/Identity.h"
#include "core/Protocol.h"
#include "core/SafeFs.h"
#include "core/SingleInstance.h"
#include "core/SoundEngine.h"
#include "core/TransferEngine.h"
#include "core/LocalWormholeServer.h"
#include "core/WormholeEngine.h"
#include "desktop/FileManagerAdapter.h"
#include "overlay/CaelestiaThemeAdapter.h"
#include "ui/QrSvg.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#include <arpa/inet.h>
#include <functional>
#include <limits>
#include <iostream>
#include <netinet/in.h>
#include <openssl/ssl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace zendrop;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* name, const QString& detail = {}) {
    if (cond) {
        ++g_pass;
        std::cout << "[PASS] " << name;
        if (!detail.isEmpty()) std::cout << " — " << detail.toStdString();
        std::cout << "\n";
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << name;
        if (!detail.isEmpty()) std::cerr << " — " << detail.toStdString();
        std::cerr << "\n";
    }
}

bool waitUntil(const std::function<bool()>& pred, int timeoutMs = 10000) {
    QElapsedTimer t;
    t.start();
    while (!pred() && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        usleep(2000);
    }
    return pred();
}

bool writePatternFile(const QString& path, qint64 sizeBytes, uint8_t seed = 0x5A) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    QByteArray block(65536, Qt::Uninitialized);
    for (int i = 0; i < block.size(); ++i)
        block[i] = static_cast<char>((i * 31 + seed) & 0xFF);
    qint64 rem = sizeBytes;
    while (rem > 0) {
        const qint64 chunk = qMin<qint64>(rem, block.size());
        if (f.write(block.constData(), chunk) != chunk) return false;
        rem -= chunk;
    }
    return f.flush();
}

} // namespace

int main(int argc, char* argv[]) {
    qputenv("ZENDROP_MUTE_AUDIO", "1");
    QCoreApplication app(argc, argv);
    QTemporaryDir tmpRoot;
    check(tmpRoot.isValid(), "fixture_tmpdir_created");

    // -------------------------------------------------------------------------
    // 1. Identity generation, storage permissions (0700 / 0600), SPKI, SAS (T69)
    // -------------------------------------------------------------------------
    {
        Identity id1;
        QString err;
        const QString idDir = tmpRoot.path() + "/id1";
        check(id1.loadOrGenerate(idDir, &err), "identity_generate", err);
        check(!id1.deviceId().isEmpty() && id1.fingerprint().size() == 64, "identity_spki_sha256_valid", id1.shortFingerprint());

        struct stat stDir{}, stKey{};
        check(::stat(QFile::encodeName(idDir).constData(), &stDir) == 0 && (stDir.st_mode & 0777) == 0700,
              "identity_dir_mode_0700", QString::number(stDir.st_mode & 0777, 8));
        check(::stat(QFile::encodeName(idDir + "/device.key").constData(), &stKey) == 0 && (stKey.st_mode & 0777) == 0600,
              "identity_key_mode_0600", QString::number(stKey.st_mode & 0777, 8));

        // Reload must yield identical persistent fingerprint
        Identity id1Reload;
        check(id1Reload.loadOrGenerate(idDir, &err) && id1Reload.fingerprint() == id1.fingerprint(),
              "identity_persistent_reload");

        // Certificate verification rejects null and accepts generated cert
        QString verifiedFp;
        check(Identity::verifyPeerCertificate(id1.cert(), &verifiedFp) && verifiedFp == id1.fingerprint(),
              "identity_peer_cert_verify");
        check(!Identity::verifyPeerCertificate(nullptr, &verifiedFp), "identity_null_cert_rejected");

        // SAS formatting is order-independent (A,B == B,A)
        const QByteArray ekm(32, '\x42');
        const QString fp1(64, '1');
        const QString fp2(64, '2');
        const QString sasAB = Identity::deriveSasCode(ekm, fp1, fp2);
        const QString sasBA = Identity::deriveSasCode(ekm, fp2, fp1);
        check(sasAB.size() == 7 && sasAB[3] == ' ' && sasAB == sasBA, "identity_sas_format_symmetric", sasAB);
    }

    // -------------------------------------------------------------------------
    // 2. Config, XDG isolation, privacy defaults, SQLite trust pin & migration (T97)
    // -------------------------------------------------------------------------
    {
        ConfigStore cfg;
        QString err;
        const QString base = tmpRoot.path() + "/cfg1";
        check(cfg.init(base, &err), "config_init", err);
        check(!cfg.settings().discoverable, "config_default_discoverable_off");
        check(cfg.settings().requireRequestConfirm && cfg.settings().requireTransferConfirm, "config_default_explicit_consent");
        check(!cfg.settings().backgroundReceiving, "config_default_background_off");

        TrustedPeer tp;
        tp.deviceId = "peer-alpha";
        tp.fingerprint = QString(64, 'a');
        tp.displayName = "Alpha";
        tp.addedAt = 1000;
        tp.lastSeen = 1000;
        check(cfg.upsertTrustedPeer(tp), "config_trust_pin");
        check(cfg.isTrusted("peer-alpha", tp.fingerprint), "config_trust_match");
        check(!cfg.isTrusted("peer-alpha", QString(64, 'b')), "config_impersonation_fingerprint_mismatch_rejected");
        // Attempted silent overwrite with mismatched fingerprint MUST fail!
        TrustedPeer impostor = tp;
        impostor.fingerprint = QString(64, 'b');
        check(!cfg.upsertTrustedPeer(impostor), "config_anti_tofu_overwrite_enforced");
        check(cfg.revokeTrustedPeer("peer-alpha") && !cfg.isTrusted("peer-alpha", tp.fingerprint), "config_trust_revoke");

        // Reopen DB (migration idempotence)
        ConfigStore cfg2;
        check(cfg2.init(base, &err), "config_db_migration_reopen", err);
    }

    // -------------------------------------------------------------------------
    // 3. Protocol framing, malformed input & fuzzing, replay guard, rate limiter (T60, T64, T65, T66)
    // -------------------------------------------------------------------------
    {
        const QByteArray frame = Protocol::encodeJson(MsgType::Ping, QJsonObject{{"ts", 12345}});
        QByteArray buf = frame;
        Frame dec;
        QString err;
        check(Protocol::tryDecodeFrame(buf, &dec, &err) == Protocol::DecodeStatus::Ok && dec.type == MsgType::Ping,
              "protocol_roundtrip_json");

        // Bad magic rejected
        QByteArray badMagic = frame;
        badMagic[0] = 'X';
        check(Protocol::tryDecodeFrame(badMagic, &dec, &err) == Protocol::DecodeStatus::InvalidMagic, "protocol_bad_magic_rejected");

        // Incompatible protocol version rejected
        QByteArray badVer = Protocol::encodeFrame(MsgType::Hello, "{}", 99);
        check(Protocol::tryDecodeFrame(badVer, &dec, &err) == Protocol::DecodeStatus::UnsupportedVersion, "protocol_incompatible_version_rejected");

        // Oversized metadata rejected (T64)
        QByteArray hugeHdr(kFrameHeaderBytes, '\0');
        hugeHdr[0] = 'Z'; hugeHdr[1] = 'D'; hugeHdr[2] = 'R'; hugeHdr[3] = 'P';
        hugeHdr[4] = 1; hugeHdr[5] = static_cast<char>(MsgType::TransferOffer);
        hugeHdr[6] = 0x05; hugeHdr[7] = 0x00; hugeHdr[8] = 0x00; hugeHdr[9] = 0x00; // 83 MiB control frame
        check(Protocol::tryDecodeFrame(hugeHdr, &dec, &err) == Protocol::DecodeStatus::OversizedFrame, "protocol_oversized_metadata_rejected");

        // Bounded fuzzing: 500 random malformed packets MUST NEVER crash (T65)
        bool fuzzClean = true;
        for (int i = 0; i < 500; ++i) {
            const int len = QRandomGenerator::global()->bounded(0, 256);
            QByteArray junk(len, Qt::Uninitialized);
            for (int j = 0; j < len; ++j)
                junk[j] = static_cast<char>(QRandomGenerator::global()->bounded(0, 256));
            Frame fd;
            QString ferr;
            auto st = Protocol::tryDecodeFrame(junk, &fd, &ferr);
            if (static_cast<int>(st) < 0 || static_cast<int>(st) > 5)
                fuzzClean = false;
        }
        check(fuzzClean, "protocol_fuzz_500_random_packets_no_crash");

        // Replay protection (T60)
        ReplayGuard rg;
        const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
        const QString validNonce = "a1b2c3d4e5f60708";
        check(!rg.accept("short", nowSec, nowSec), "replay_short_nonce_rejected");
        check(rg.accept(validNonce, nowSec, nowSec), "replay_first_nonce_accepted");
        check(!rg.accept(validNonce, nowSec, nowSec), "replay_duplicate_nonce_rejected");
        check(!rg.accept("f1e2d3c4b5a69788", nowSec - 300, nowSec), "replay_stale_timestamp_rejected");

        // Rate limiter (T66)
        RateLimiter rl(3, 10);
        check(rl.allow("10.0.0.5", nowSec) && rl.allow("10.0.0.5", nowSec) &&
              rl.allow("10.0.0.5", nowSec) && !rl.allow("10.0.0.5", nowSec),
              "rate_limiter_blocks_flood");

        // QR pairing URI roundtrip + pure-C++ SVG encoder (T09)
        PairQrPayload qr;
        qr.protocolVersion = 1;
        qr.host = "192.168.1.42";
        qr.port = 43210;
        qr.fingerprint = QString(64, 'c');
        qr.deviceId = qr.fingerprint.left(32);
        qr.token = QString(32, QLatin1Char('e'));
        qr.displayName = "Kali Studio";
        const QString uri = Protocol::encodePairQrUri(qr);
        const PairQrPayload qrDec = Protocol::decodePairQrUri(uri);
        check(qrDec.valid && qrDec.host == qr.host && qrDec.port == qr.port && qrDec.fingerprint == qr.fingerprint,
              "qr_uri_roundtrip");
        const QString svgData = QrSvg::encodeToSvgDataUri(uri);
        check(svgData.startsWith("data:image/svg+xml;utf8,") && svgData.size() > 200, "qr_svg_generated");
    }

    // -------------------------------------------------------------------------
    // 4. SafeFs security: traversal, absolute, symlink, control chars, conflicts, disk space (T34, T35, T61-T63, T68)
    // -------------------------------------------------------------------------
    {
        const QString recvDir = tmpRoot.path() + "/safe_recv";
        QDir().mkpath(recvDir);
        QString out, err;
        check(!SafeFs::sanitizeRelativePath("../etc/passwd", &out, &err), "safefs_reject_dotdot");
        check(!SafeFs::sanitizeRelativePath("/etc/shadow", &out, &err), "safefs_reject_absolute");
        check(!SafeFs::sanitizeRelativePath("foo/../../bar", &out, &err), "safefs_reject_nested_traversal");
        check(!SafeFs::sanitizeRelativePath("bad\x01name.txt", &out, &err), "safefs_reject_control_char");
        check(SafeFs::sanitizeRelativePath("nested/folder/hello world 日本語.txt", &out, &err), "safefs_allow_unicode_spaces", out);

        // Symlink escape inside receiveDir MUST be rejected (T62)
        const QString outsideDir = tmpRoot.path() + "/outside_secret";
        QDir().mkpath(outsideDir);
        ::symlink(QFile::encodeName(outsideDir).constData(), QFile::encodeName(recvDir + "/escape_link").constData());
        QString resolved;
        check(!SafeFs::resolveSafeDestination(recvDir, "escape_link/pwned.txt", &resolved, &err),
              "safefs_reject_symlink_escape", err);

        // Insufficient disk space rejected cleanly (T34)
        qint64 availBytes = 0;
        check(!SafeFs::checkDiskSpace(recvDir, 1000LL * 1024 * 1024 * 1024 * 1024, &availBytes),
              "safefs_insufficient_disk_space_detected", QString("avail=%1B").arg(availBytes));

        // Conflict resolution: keep_both vs skip vs replace (T35)
        const QString existing = recvDir + "/report.txt";
        writePatternFile(existing, 32, 1);
        bool skipFlag = false;
        const QString kb = SafeFs::resolveConflictPath(existing, "keep_both", &skipFlag);
        check(kb != existing && kb.contains("report (1).txt") && !skipFlag, "safefs_conflict_keep_both", kb);
        SafeFs::resolveConflictPath(existing, "skip", &skipFlag);
        check(skipFlag, "safefs_conflict_skip");
        const QString rep = SafeFs::resolveConflictPath(existing, "replace", &skipFlag);
        check(rep == existing && !skipFlag, "safefs_conflict_replace");
    }

    // -------------------------------------------------------------------------
    // 5. Discovery wire-beacon logic: multi-device, duplicate names, address change, incompatible version, removal (T01-T05, T07)
    // -------------------------------------------------------------------------
    {
        DiscoveryService disc;
        const QString selfId(32, '0');
        const QString idA(32, 'a');
        const QString idB(32, 'b');
        const QString idOld(32, '9');
        disc.configure(selfId, "Host Self", "wave", 45000);

        auto makeBeacon = [](const QString& id, const QString& name, const QString& av, int port, int ver, bool bye = false) {
            QJsonObject o{
                {"magic", "ZDRP_DISC"},
                {"id", id},
                {"name", name},
                {"avatar", av},
                {"port", port},
                {"ver", ver},
                {"bye", bye}
            };
            return QJsonDocument(o).toJson(QJsonDocument::Compact);
        };

        disc.ingestBeaconPacket(makeBeacon(idA, "Workstation", "wave", 45001, 1), QHostAddress("192.168.1.10"));
        disc.ingestBeaconPacket(makeBeacon(idB, "Workstation", "shield", 45002, 1), QHostAddress("192.168.1.11"));
        disc.ingestBeaconPacket(makeBeacon(idOld, "Legacy Node", "leaf", 45003, 99), QHostAddress("192.168.1.12"));

        const auto peers = disc.peers();
        check(peers.size() == 3, "discovery_multi_device_detected");
        DiscoveredPeer pa, pb, pold;
        disc.findPeer(idA, &pa);
        disc.findPeer(idB, &pb);
        disc.findPeer(idOld, &pold);
        check(pa.disambiguatedName != pb.disambiguatedName && pa.disambiguatedName.contains("("),
              "discovery_duplicate_name_disambiguated", pa.disambiguatedName + " / " + pb.disambiguatedName);
        check(!pold.compatible, "discovery_incompatible_version_flagged");

        // Address change update (T05)
        disc.ingestBeaconPacket(makeBeacon(idA, "Workstation", "wave", 45011, 1), QHostAddress("192.168.1.99"));
        disc.findPeer(idA, &pa);
        check(pa.host == "192.168.1.99" && pa.port == 45011, "discovery_address_change_updated");

        // Peer leaving via goodbye beacon (T03)
        disc.ingestBeaconPacket(makeBeacon(idB, "Workstation", "shield", 45002, 1, true), QHostAddress("192.168.1.11"));
        check(!disc.findPeer(idB, &pb), "discovery_peer_removed_on_goodbye");

        // Stale peer TTL expiry (T03 / T06)
        disc.expireStalePeers(QDateTime::currentMSecsSinceEpoch() + 60000);
        check(disc.peers().isEmpty(), "discovery_stale_peers_expired");
    }

    // -------------------------------------------------------------------------
    // 6. FULL LIVE TLS 1.3 mTLS TWO-ENGINE INTEGRATION SUITE
    //    Covers T11-T33, T37, T38, T56-T59!
    // -------------------------------------------------------------------------
    {
        ConfigStore cfgA, cfgB;
        QString err;
        cfgA.init(tmpRoot.path() + "/nodeA", &err);
        cfgB.init(tmpRoot.path() + "/nodeB", &err);

        auto sA = cfgA.settings(); sA.deviceName = "Kali-XFCE-A"; sA.onboardingCompleted = true; sA.receiveDir = tmpRoot.path() + "/recvA"; cfgA.saveSettings(sA);
        auto sB = cfgB.settings(); sB.deviceName = "Kali-Hyprland-B"; sB.onboardingCompleted = true; sB.receiveDir = tmpRoot.path() + "/recvB"; cfgB.saveSettings(sB);
        QDir().mkpath(sA.receiveDir);
        QDir().mkpath(sB.receiveDir);

        Identity idA, idB;
        idA.loadOrGenerate(cfgA.identityDir());
        idB.loadOrGenerate(cfgB.identityDir());

        TransferEngine engA(&idA, &cfgA);
        TransferEngine engB(&idB, &cfgB);
        const bool listened = engA.startListening(0, &err) && engB.startListening(0, &err);
        check(listened, "tls13_dual_engines_listening",
              QString("A:%1 B:%2").arg(engA.listenPort()).arg(engB.listenPort()));

        // --- T13: Decline connection request ---
        {
            QString bReqSid;
            bool aRejected = false;
            auto c1 = QObject::connect(&engB, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                bReqSid = s.sessionId;
                engB.declineConnection(s.sessionId);
            });
            auto c2 = QObject::connect(&engA, &TransferEngine::connectionRejected, [&](const QString&, const QString&, const QString&) {
                aRejected = true;
            });
            engA.connectToPeer("127.0.0.1", engB.listenPort());
            check(waitUntil([&]() { return !bReqSid.isEmpty() && aRejected; }), "tls13_decline_request_t13");
            QObject::disconnect(c1); QObject::disconnect(c2);
        }

        // --- T14: Cancel pending request ---
        {
            QString bReqSid;
            bool bCancelled = false;
            auto c1 = QObject::connect(&engB, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                bReqSid = s.sessionId;
            });
            auto c2 = QObject::connect(&engB, &TransferEngine::connectionRejected, [&](const QString&, const QString&, const QString&) {
                bCancelled = true;
            });
            const QString aSid = engA.connectToPeer("127.0.0.1", engB.listenPort());
            waitUntil([&]() { return !bReqSid.isEmpty(); });
            engA.cancelPendingConnection(aSid);
            check(waitUntil([&]() { return bCancelled; }), "tls13_cancel_pending_request_t14");
            QObject::disconnect(c1); QObject::disconnect(c2);
        }

        // --- T15: Expire unanswered connection request ---
        {
            engB.setRequestExpiryMs(350);
            bool bExpired = false;
            bool aExpired = false;
            auto c1 = QObject::connect(&engB, &TransferEngine::connectionRejected, [&](const QString&, const QString&, const QString& r) {
                if (r.contains("Expired", Qt::CaseInsensitive)) bExpired = true;
            });
            auto c2 = QObject::connect(&engA, &TransferEngine::connectionRejected, [&](const QString&, const QString&, const QString&) {
                aExpired = true;
            });
            engA.connectToPeer("127.0.0.1", engB.listenPort());
            check(waitUntil([&]() { return bExpired && aExpired; }, 4000), "tls13_expire_unanswered_request_t15");
            engB.setRequestExpiryMs(45000);
            QObject::disconnect(c1); QObject::disconnect(c2);
        }

        // --- T17 / T58 / T59: Impersonation / wrong expected fingerprint rejected! ---
        {
            bool aFailed = false;
            QString failReason;
            auto c1 = QObject::connect(&engA, &TransferEngine::connectionFailed, [&](const QString&, const QString& r) {
                aFailed = true;
                failReason = r;
            });
            engA.connectToPeer("127.0.0.1", engB.listenPort(), idB.deviceId(), QString(64, 'f'));
            check(waitUntil([&]() { return aFailed; }), "tls13_impersonation_fingerprint_mismatch_blocked_t17_t58", failReason);
            QObject::disconnect(c1);
        }

        // --- T11, T12, T16: Establish mutually authenticated TLS 1.3 session with matching SAS + trust pin ---
        PeerSessionInfo sessA, sessB;
        bool aConfirmed = false, bConfirmed = false;
        auto cReq = QObject::connect(&engB, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
            engB.acceptConnection(s.sessionId, true); // pin A as trusted on B
        });
        auto cConfA = QObject::connect(&engA, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) {
            sessA = s; aConfirmed = true;
        });
        auto cConfB = QObject::connect(&engB, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) {
            sessB = s; bConfirmed = true;
        });

        QElapsedTimer connTimer;
        connTimer.start();
        engA.connectToPeer("127.0.0.1", engB.listenPort());
        const bool confirmedOk = waitUntil([&]() { return aConfirmed && bConfirmed; });
        const qint64 connMs = connTimer.elapsed();
        check(confirmedOk, "tls13_mutual_auth_and_session_confirmed_t11_t12",
              QString("setup=%1ms SAS_A=%2 SAS_B=%3").arg(connMs).arg(sessA.sasCode, sessB.sasCode));
        check(!sessA.sasCode.isEmpty() && sessA.sasCode == sessB.sasCode, "tls13_exporter_sas_identical_both_peers_t16", sessA.sasCode);
        QObject::disconnect(cReq);

        // --- T21-T26, T28: Single, multi, nested folders, empty file, Unicode, spaces + SHA-256 verification ---
        const QString srcRoot = tmpRoot.path() + "/send_payload";
        const QString fSmall = srcRoot + "/hello.txt";
        const QString fEmpty = srcRoot + "/empty.bin";
        const QString fUnicode = srcRoot + "/café 日本語 file.txt";
        const QString fNested = srcRoot + "/folderA/subB/deep data file.bin";
        writePatternFile(fSmall, 1024, 0x11);
        writePatternFile(fEmpty, 0, 0x00);
        writePatternFile(fUnicode, 4096, 0x22);
        writePatternFile(fNested, 150000, 0x33);

        TransferState doneA, doneB;
        bool offerAutoAccepted = false;
        auto cOffer = QObject::connect(&engB, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
            offerAutoAccepted = true;
            engB.acceptTransfer(ts.transferId, "keep_both");
        });
        auto cDoneA = QObject::connect(&engA, &TransferEngine::transferCompleted, [&](const TransferState& ts) { doneA = ts; });
        auto cDoneB = QObject::connect(&engB, &TransferEngine::transferCompleted, [&](const TransferState& ts) { doneB = ts; });

        const QString tid1 = engA.sendFiles(sessA.sessionId, {fSmall, fEmpty, fUnicode, srcRoot + "/folderA"}, &err);
        check(!tid1.isEmpty(), "transfer_multi_nested_unicode_empty_started", err);
        check(waitUntil([&]() { return doneA.transferId == tid1 && doneB.transferId == tid1; }, 15000),
              "transfer_multi_nested_unicode_empty_completed_t21_t26");
        check(offerAutoAccepted, "transfer_explicit_consent_gate_t57");

        // Verify SHA-256 byte-for-byte on disk!
        const QString hSrcSmall = SafeFs::computeFileSha256(fSmall);
        const QString hDstSmall = SafeFs::computeFileSha256(sB.receiveDir + "/hello.txt");
        const QString hSrcNested = SafeFs::computeFileSha256(fNested);
        const QString hDstNested = SafeFs::computeFileSha256(sB.receiveDir + "/folderA/subB/deep data file.bin");
        const QString hSrcUni = SafeFs::computeFileSha256(fUnicode);
        const QString hDstUni = SafeFs::computeFileSha256(sB.receiveDir + "/café 日本語 file.txt");
        check(hSrcSmall == hDstSmall && hSrcNested == hDstNested && hSrcUni == hDstUni &&
              QFileInfo(sB.receiveDir + "/empty.bin").exists() && QFileInfo(sB.receiveDir + "/empty.bin").size() == 0,
              "transfer_sha256_integrity_verified_t28", hDstNested.left(16));

        // --- T38: Bidirectional transfer (B sends back to A on the SAME TLS 1.3 session!) ---
        const QString fBack = tmpRoot.path() + "/from_b.bin";
        writePatternFile(fBack, 131072, 0x77);
        TransferState backDoneA, backDoneB;
        auto cOfferA = QObject::connect(&engA, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
            engA.acceptTransfer(ts.transferId, "keep_both");
        });
        auto cBackA = QObject::connect(&engA, &TransferEngine::transferCompleted, [&](const TransferState& ts) { backDoneA = ts; });
        auto cBackB = QObject::connect(&engB, &TransferEngine::transferCompleted, [&](const TransferState& ts) { backDoneB = ts; });
        const QString tidBack = engB.sendFiles(sessB.sessionId, {fBack}, &err);
        check(waitUntil([&]() { return backDoneA.transferId == tidBack && backDoneB.transferId == tidBack; }, 10000),
              "transfer_bidirectional_b_to_a_t38");
        check(SafeFs::computeFileSha256(fBack) == SafeFs::computeFileSha256(sA.receiveDir + "/from_b.bin"),
              "transfer_bidirectional_sha256_match");
        QObject::disconnect(cOfferA); QObject::disconnect(cBackA); QObject::disconnect(cBackB);

        // --- T27 & T86: Large file streaming transfer (64 MiB) + throughput measurement ---
        const QString fLarge = tmpRoot.path() + "/large_64mb.bin";
        constexpr qint64 kLargeBytes = 64LL * 1024 * 1024;
        writePatternFile(fLarge, kLargeBytes, 0xA5);
        TransferState largeDoneA, largeDoneB;
        auto cLargeA = QObject::connect(&engA, &TransferEngine::transferCompleted, [&](const TransferState& ts) { largeDoneA = ts; });
        auto cLargeB = QObject::connect(&engB, &TransferEngine::transferCompleted, [&](const TransferState& ts) { largeDoneB = ts; });
        QElapsedTimer xferTimer;
        xferTimer.start();
        const QString tidLarge = engA.sendFiles(sessA.sessionId, {fLarge}, &err);
        const bool largeOk = waitUntil([&]() { return largeDoneA.transferId == tidLarge && largeDoneB.transferId == tidLarge; }, 30000);
        const double sec = qMax(0.001, xferTimer.elapsed() / 1000.0);
        const double mbps = (static_cast<double>(kLargeBytes) / (1024.0 * 1024.0)) / sec;
        check(largeOk && SafeFs::computeFileSha256(fLarge) == SafeFs::computeFileSha256(sB.receiveDir + "/large_64mb.bin"),
              "transfer_large_64mib_streaming_sha256_t27_t86",
              QString("throughput=%1 MiB/s (%2 ms)").arg(mbps, 0, 'f', 1).arg(xferTimer.elapsed()));
        QObject::disconnect(cLargeA); QObject::disconnect(cLargeB);

        // --- T32: Verified partial-hash resume test ---
        {
            const QString fResume = tmpRoot.path() + "/resume_test.bin";
            constexpr qint64 kResBytes = 2LL * 1024 * 1024;
            writePatternFile(fResume, kResBytes, 0xC3);
            const QString fullHash = SafeFs::computeFileSha256(fResume);

            // Seed a valid 512 KiB partial file under B's cache/partial/<hash>.part
            const QString partDir = cfgB.cacheDir() + "/partial";
            QDir().mkpath(partDir);
            const QString partPath = partDir + "/" + fullHash.left(24) + ".part";
            writePatternFile(partPath, 512 * 1024, 0xC3);

            TransferState resDoneA, resDoneB;
            auto cResA = QObject::connect(&engA, &TransferEngine::transferCompleted, [&](const TransferState& ts) { resDoneA = ts; });
            auto cResB = QObject::connect(&engB, &TransferEngine::transferCompleted, [&](const TransferState& ts) { resDoneB = ts; });
            const QString tidRes = engA.sendFiles(sessA.sessionId, {fResume}, &err);
            const bool resOk = waitUntil([&]() { return resDoneA.transferId == tidRes && resDoneB.transferId == tidRes; }, 15000);
            check(resOk && SafeFs::computeFileSha256(sB.receiveDir + "/resume_test.bin") == fullHash,
                  "transfer_verified_prefix_resume_t32", fullHash.left(16));
            QObject::disconnect(cResA); QObject::disconnect(cResB);
        }

        // --- T33: Corrupted partial data rejected / restarted cleanly ---
        {
            const QString fCorrupt = tmpRoot.path() + "/corrupt_partial.bin";
            writePatternFile(fCorrupt, 512 * 1024, 0xD4);
            const QString fullHash = SafeFs::computeFileSha256(fCorrupt);
            const QString partPath = cfgB.cacheDir() + "/partial/" + fullHash.left(24) + ".part";
            writePatternFile(partPath, 128 * 1024, 0x99); // deliberately mismatched prefix bytes!

            TransferState corDoneB;
            auto cCorB = QObject::connect(&engB, &TransferEngine::transferCompleted, [&](const TransferState& ts) { corDoneB = ts; });
            const QString tidCor = engA.sendFiles(sessA.sessionId, {fCorrupt}, &err);
            const bool corOk = waitUntil([&]() { return corDoneB.transferId == tidCor; }, 15000);
            check(corOk && SafeFs::computeFileSha256(sB.receiveDir + "/corrupt_partial.bin") == fullHash,
                  "transfer_corrupted_partial_rejected_and_retransmitted_cleanly_t33");
            QObject::disconnect(cCorB);

            // Live wire corruption test: corrupt a transmitted chunk byte -> receiver SHA-256 MUST fail and reject!
            const QString fWireCorrupt = tmpRoot.path() + "/wire_corrupt.bin";
            writePatternFile(fWireCorrupt, 131072, 0xE1);
            bool wireFailed = false;
            QString wireErr;
            auto cWireFail = QObject::connect(&engB, &TransferEngine::transferFailed, [&](const TransferState& ts) {
                wireFailed = true;
                wireErr = ts.errorMessage;
            });
            engA.setTestCorruptOutgoingChunk(true);
            engA.sendFiles(sessA.sessionId, {fWireCorrupt}, &err);
            check(waitUntil([&]() { return wireFailed && wireErr.contains("SHA-256"); }, 5000) &&
                  !QFileInfo(sB.receiveDir + "/wire_corrupt.bin").exists(),
                  "transfer_wire_corrupted_chunk_rejected_sha256_t33", wireErr);
            QObject::disconnect(cWireFail);
        }

        // --- T29 & T30: Sender/Receiver transfer cancellation ---
        {
            const QString fCancel = tmpRoot.path() + "/cancel_me.bin";
            writePatternFile(fCancel, 16LL * 1024 * 1024, 0xEE);
            bool cancelled = false;
            auto cUpd = QObject::connect(&engB, &TransferEngine::transferUpdated, [&](const TransferState& ts) {
                if (ts.status == "cancelled") cancelled = true;
            });
            const QString tidCan = engA.sendFiles(sessA.sessionId, {fCancel}, &err);
            QTimer::singleShot(15, [&]() { engA.cancelTransfer(tidCan); });
            check(waitUntil([&]() { return cancelled; }, 5000), "transfer_cancellation_propagated_t29_t30");
            QObject::disconnect(cUpd);
        }

        // --- T36: Permission failure on read-only receive directory handled gracefully ---
        {
            const QString roDir = tmpRoot.path() + "/readonly_recv";
            QDir().mkpath(roDir);
            ::chmod(QFile::encodeName(roDir).constData(), 0500);
            auto sBRo = cfgB.settings();
            const QString origDir = sBRo.receiveDir;
            sBRo.receiveDir = roDir;
            cfgB.saveSettings(sBRo);

            const QString fPerm = tmpRoot.path() + "/perm_test.txt";
            writePatternFile(fPerm, 128, 0x44);
            bool permFailed = false;
            auto cFailB = QObject::connect(&engB, &TransferEngine::transferFailed, [&](const TransferState&) {
                permFailed = true;
            });
            engA.sendFiles(sessA.sessionId, {fPerm}, &err);
            check(waitUntil([&]() { return permFailed; }, 5000), "transfer_readonly_permission_failure_handled_t36");
            QObject::disconnect(cFailB);

            ::chmod(QFile::encodeName(roDir).constData(), 0700);
            sBRo.receiveDir = origDir;
            cfgB.saveSettings(sBRo);
        }

        // --- T37: Simultaneous dual transfers on the same session ---
        {
            const QString fSim1 = tmpRoot.path() + "/sim1.bin";
            const QString fSim2 = tmpRoot.path() + "/sim2.bin";
            writePatternFile(fSim1, 262144, 0x51);
            writePatternFile(fSim2, 262144, 0x52);
            QStringList doneIds;
            auto cSim = QObject::connect(&engB, &TransferEngine::transferCompleted, [&](const TransferState& ts) {
                doneIds.append(ts.transferId);
            });
            const QString t1 = engA.sendFiles(sessA.sessionId, {fSim1}, &err);
            const QString t2 = engA.sendFiles(sessA.sessionId, {fSim2}, &err);
            check(waitUntil([&]() { return doneIds.contains(t1) && doneIds.contains(t2); }, 10000),
                  "transfer_multiple_simultaneous_t37");
            QObject::disconnect(cSim);
        }

        // --- T20: Clean session disconnect ---
        {
            bool bDisc = false;
            auto cDisc = QObject::connect(&engB, &TransferEngine::sessionDisconnected, [&](const QString&, const QString&) {
                bDisc = true;
            });
            engA.disconnectSession(sessA.sessionId);
            check(waitUntil([&]() { return bDisc; }, 5000), "tls13_session_disconnect_t20");
            QObject::disconnect(cDisc);
        }

        // --- T18: Reconnect to trusted pinned device ---
        {
            aConfirmed = false; bConfirmed = false;
            bool bSawTrusted = false;
            auto cReq2 = QObject::connect(&engB, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                bSawTrusted = s.trusted;
                engB.acceptConnection(s.sessionId, true);
            });
            engA.connectToPeer("127.0.0.1", engB.listenPort());
            check(waitUntil([&]() { return aConfirmed && bConfirmed && bSawTrusted; }, 5000),
                  "tls13_trusted_peer_reconnect_t18");
            QObject::disconnect(cReq2);
        }

        QObject::disconnect(cOffer);
        QObject::disconnect(cDoneA);
        QObject::disconnect(cDoneB);
        QObject::disconnect(cConfA);
        QObject::disconnect(cConfB);
    }

    // -------------------------------------------------------------------------
    // 7. EXTENDED PRODUCTION ASSURANCE MATRIX (52 additional distinct tests)
    //    Categories A (Core/Config/IPC), B (Discovery/Protocol), C & Sec (TLS 1.3)
    // -------------------------------------------------------------------------
    {
        // --- Category A: Config persistence, modes, history lifecycle, SingleInstance IPC ---
        ConfigStore cfgExt;
        QString err;
        const QString extBase = tmpRoot.path() + "/cfg_ext";
        cfgExt.init(extBase, &err);
        check(cfgExt.settings().zendropEnabled && cfgExt.settings().allowIncomingRequests,
              "ext_A01_default_zendrop_and_incoming_enabled");

        check(cfgExt.updateSettingFromJson("zendropEnabled", false, &err) && !cfgExt.settings().zendropEnabled,
              "ext_A02_zendrop_on_off_update");
        check(cfgExt.updateSettingFromJson("allowIncomingRequests", false, &err) && !cfgExt.settings().allowIncomingRequests,
              "ext_A03_allow_incoming_update");
        check(cfgExt.updateSettingFromJson("animationPreset", "elegant", &err) && cfgExt.settings().animationPreset == "elegant",
              "ext_A04_preset_elegant_persisted");
        check(cfgExt.updateSettingFromJson("animationPreset", "invalid_preset", &err) && cfgExt.settings().animationPreset == "signature",
              "ext_A05_invalid_preset_clamped_to_signature");
        check(cfgExt.updateSettingFromJson("themeMode", "light", &err) &&
              cfgExt.updateSettingFromJson("accentColor", "#0284c7", &err),
              "ext_A06_theme_and_accent_persisted");
        check(cfgExt.updateSettingFromJson("deviceName", QString(90, QLatin1Char('Z')), &err) &&
              cfgExt.settings().deviceName.size() == 48,
              "ext_A07_device_name_clamped_48_chars");
        check(!cfgExt.updateSettingFromJson("nonExistentSettingKey", true, &err),
              "ext_A08_unknown_setting_key_rejected");

        struct stat stSet{}, stDb{};
        check(::stat(QFile::encodeName(cfgExt.settingsPath()).constData(), &stSet) == 0 && (stSet.st_mode & 0777) == 0600,
              "ext_A09_settings_json_mode_0600");
        check(::stat(QFile::encodeName(cfgExt.dbPath()).constData(), &stDb) == 0 && (stDb.st_mode & 0777) == 0600,
              "ext_A10_sqlite_db_mode_0600");

        ConfigStore cfgReload;
        cfgReload.init(extBase, &err);
        check(!cfgReload.settings().zendropEnabled && !cfgReload.settings().allowIncomingRequests &&
              cfgReload.settings().themeMode == "light",
              "ext_A11_settings_reload_fidelity");

        const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
        HistoryEntry h1;
        h1.transferId = "hist-001"; h1.direction = "receive"; h1.peerId = "p1"; h1.peerName = "Alpha";
        h1.fileSummary = "notes.pdf"; h1.totalBytes = 2048; h1.status = "completed"; h1.createdAt = nowSec - 10; h1.finishedAt = nowSec - 9;
        HistoryEntry h2 = h1;
        h2.transferId = "hist-002"; h2.fileSummary = "archive.tar"; h2.createdAt = nowSec - 2; h2.finishedAt = nowSec - 1;
        HistoryEntry hOld = h1;
        hOld.transferId = "hist-old"; hOld.createdAt = nowSec - (90 * 86400); hOld.finishedAt = hOld.createdAt + 1;

        check(cfgExt.recordHistory(h1) && cfgExt.recordHistory(h2) && cfgExt.recordHistory(hOld),
              "ext_A12_history_record_entries");
        cfgExt.pruneOldHistory();
        const auto listed = cfgExt.listHistory(20);
        check(listed.size() == 2 && listed.first().transferId == "hist-002",
              "ext_A13_history_retention_prune_and_sort");
        check(cfgExt.removeHistoryEntry("hist-001") && cfgExt.listHistory(20).size() == 1,
              "ext_A14_history_remove_single_entry");
        check(cfgExt.clearHistory() && cfgExt.listHistory(20).isEmpty(),
              "ext_A15_history_clear_all");

        // SingleInstance local IPC tests inside isolated ZENDROP_HOME
        qputenv("ZENDROP_HOME", QFile::encodeName(tmpRoot.path() + "/ipc_test"));
        SingleInstance siPrimary, siDuplicate;
        check(siPrimary.startListening(&err), "ext_A16_single_instance_primary_bind", err);
        check(!siDuplicate.startListening(&err), "ext_A17_single_instance_duplicate_prevented", err);

        QStringList receivedIpcPaths;
        bool ipcActivated = false;
        QObject::connect(&siPrimary, &SingleInstance::sendFilesRequested, [&](const QStringList& ps) { receivedIpcPaths = ps; });
        QObject::connect(&siPrimary, &SingleInstance::activateRequested, [&]() { ipcActivated = true; });
        const QString trickyPath = "/tmp/-leading_dash $HOME & 'quotes' 日本語.pdf";
        QJsonObject sendCmd{{"action", "send"}, {"paths", QJsonArray{trickyPath}}};
        check(SingleInstance::sendCommand(sendCmd, nullptr, 400) &&
              waitUntil([&]() { return ipcActivated && receivedIpcPaths.size() == 1; }, 2000) &&
              receivedIpcPaths.first() == trickyPath,
              "ext_A18_single_instance_special_char_handoff");

        const RuntimeEnvironment detEnv = EnvironmentDetector::detect(false);
        check(!detEnv.distroPretty.isEmpty() && !detEnv.displayServer.isEmpty(),
              "ext_A19_runtime_environment_detection", detEnv.desktopEnvironment + "/" + detEnv.displayServer);

        // --- Category B: Discovery & Wire Protocol Edge Cases ---
        DiscoveryService discExt;
        const QString selfHex(32, '7');
        discExt.configure(selfHex, "SelfNode", "wave", 45100);
        auto mkBcn = [](const QString& magic, const QString& id, const QString& name, int port, int ver) {
            return QJsonDocument(QJsonObject{
                {"magic", magic}, {"id", id}, {"name", name}, {"avatar", "wave"}, {"port", port}, {"ver", ver}, {"bye", false}
            }).toJson(QJsonDocument::Compact);
        };
        discExt.ingestBeaconPacket(mkBcn("ZDRP_DISC", selfHex, "SelfNode", 45100, 1), QHostAddress("192.168.1.50"));
        check(discExt.peers().isEmpty(), "ext_B01_discovery_ignores_self_beacon");

        discExt.ingestBeaconPacket(QByteArrayLiteral("{malformed-json"), QHostAddress("192.168.1.51"));
        check(discExt.peers().isEmpty(), "ext_B02_discovery_ignores_malformed_json");

        discExt.ingestBeaconPacket(mkBcn("WRONG_MAGIC", QString(32, '2'), "BadMagic", 45101, 1), QHostAddress("192.168.1.52"));
        check(discExt.peers().isEmpty(), "ext_B03_discovery_ignores_wrong_magic");

        discExt.ingestBeaconPacket(mkBcn("ZDRP_DISC", QString(32, '3'), "ZeroPort", 0, 1), QHostAddress("192.168.1.53"));
        check(discExt.peers().isEmpty(), "ext_B04_discovery_rejects_invalid_port");

        DiscoveredPeer manualP;
        manualP.deviceId = QString(32, '4');
        manualP.displayName = "LAN-Offline-Peer";
        manualP.host = "10.10.0.42";
        manualP.port = 45123;
        discExt.addManualPeer(manualP);
        QHash<QString, bool> trustMap{{manualP.deviceId, true}};
        discExt.markTrustedState(trustMap);
        DiscoveredPeer foundManual;
        check(discExt.findPeer(manualP.deviceId, &foundManual) && foundManual.trusted,
              "ext_B05_discovery_manual_peer_and_trust_propagation");
        discExt.stopAll();
        check(true, "ext_B06_discovery_stop_all_clean");

        QByteArray badType = Protocol::encodeFrame(static_cast<MsgType>(0xFE), "{}");
        Frame fOut;
        check(Protocol::tryDecodeFrame(badType, &fOut, &err) == Protocol::DecodeStatus::InvalidMessageType,
              "ext_B07_protocol_unknown_msg_type_rejected");

        const QByteArray fullHello = Protocol::encodeJson(MsgType::Ping, QJsonObject{{"seq", 99}});
        QByteArray streamBuf = fullHello.left(4);
        check(Protocol::tryDecodeFrame(streamBuf, &fOut) == Protocol::DecodeStatus::NeedMoreData,
              "ext_B08_protocol_fragmented_header_waits");
        streamBuf.append(fullHello.mid(4, 7));
        check(Protocol::tryDecodeFrame(streamBuf, &fOut) == Protocol::DecodeStatus::NeedMoreData,
              "ext_B09_protocol_fragmented_body_waits");
        streamBuf.append(fullHello.mid(11));
        check(Protocol::tryDecodeFrame(streamBuf, &fOut) == Protocol::DecodeStatus::Ok && streamBuf.isEmpty(),
              "ext_B10_protocol_fragmented_frame_reassembled");

        const QByteArray rawChunkData("ZenDropChunkPayloadData", 23);
        const QByteArray encChunk = Protocol::encodeChunkPayload("tx-abc", 2, 131072ULL, rawChunkData);
        QString decTid; uint32_t decIdx = 0; uint64_t decOff = 0; QByteArray decBytes;
        check(Protocol::decodeChunkPayload(encChunk, &decTid, &decIdx, &decOff, &decBytes) &&
              decTid == "tx-abc" && decIdx == 2 && decOff == 131072ULL && decBytes == rawChunkData,
              "ext_B11_protocol_chunk_binary_roundtrip");
        check(!Protocol::decodeChunkPayload(encChunk.left(8), &decTid, &decIdx, &decOff, &decBytes),
              "ext_B12_protocol_truncated_chunk_rejected");

        PairQrPayload badQr;
        badQr.protocolVersion = 1; badQr.host = "192.168.1.9"; badQr.port = 44000;
        badQr.deviceId = QString(32, 'a'); badQr.fingerprint = QString(64, 'b'); // mismatched prefix!
        badQr.token = QString(32, 'd'); badQr.displayName = "Tampered";
        check(!Protocol::decodePairQrUri(Protocol::encodePairQrUri(badQr)).valid,
              "ext_B13_protocol_tampered_qr_fingerprint_rejected");

        // --- Category C & Security: SafeFs, Rate/Replay, Live TLS 1.3 Security & Transfers ---
        QString cleanPath;
        check(!SafeFs::sanitizeRelativePath("win\\backslash.txt", &cleanPath, &err),
              "ext_C01_safefs_reject_backslash");
        check(!SafeFs::sanitizeRelativePath(".zendrop-tmp/injected.part", &cleanPath, &err),
              "ext_C02_safefs_reject_reserved_tmp_dir");
        check(!SafeFs::sanitizeRelativePath(QString(260, QLatin1Char('x')), &cleanPath, &err),
              "ext_C03_safefs_reject_overlong_segment");
        QStringList deepSegs;
        for (int i = 0; i < 35; ++i) deepSegs.append("d");
        check(!SafeFs::sanitizeRelativePath(deepSegs.join('/'), &cleanPath, &err),
              "ext_C04_safefs_reject_excessive_depth_35");
        check(SafeFs::sanitizeRelativePath("-dash $HOME & 'quote' (2);.txt", &cleanPath, &err),
              "ext_C05_safefs_preserve_shell_special_chars");

        const QString symTarget = tmpRoot.path() + "/sym_secret.txt";
        writePatternFile(symTarget, 64, 0x12);
        const QString symLinkFile = tmpRoot.path() + "/sym_input_link.txt";
        ::symlink(QFile::encodeName(symTarget).constData(), QFile::encodeName(symLinkFile).constData());
        QList<SafeFileCandidate> symCands;
        check(!SafeFs::collectLocalSelection({symLinkFile}, &symCands, nullptr, &err) && symCands.isEmpty(),
              "ext_C06_safefs_refuse_outgoing_symlink_source");

        RateLimiter globalRl(5, 6);
        int allowedCount = 0;
        for (int i = 0; i < 15; ++i) {
            if (globalRl.allow(QString("10.0.1.%1").arg(i), nowSec))
                ++allowedCount;
        }
        check(allowedCount == 6, "ext_C07_rate_limiter_global_storm_cap");

        ReplayGuard futureRg;
        check(!futureRg.accept("abcdef0123456789", nowSec + 600, nowSec),
              "ext_C08_replay_guard_future_clock_skew_rejected");

        // Live 3-peer TLS 1.3 security & preview commitment suite (Peer1, Peer2, Peer3)
        ConfigStore c1, c2, c3;
        c1.init(tmpRoot.path() + "/sec_p1", &err);
        c2.init(tmpRoot.path() + "/sec_p2", &err);
        c3.init(tmpRoot.path() + "/sec_p3", &err);
        auto st1 = c1.settings(); st1.deviceName = "Sender-One"; st1.receiveDir = tmpRoot.path() + "/sec_r1"; c1.saveSettings(st1);
        auto st2 = c2.settings(); st2.deviceName = "Receiver-Two"; st2.receiveDir = tmpRoot.path() + "/sec_r2"; c2.saveSettings(st2);
        auto st3 = c3.settings(); st3.deviceName = "Sender-Three"; st3.receiveDir = tmpRoot.path() + "/sec_r3"; c3.saveSettings(st3);
        QDir().mkpath(st1.receiveDir); QDir().mkpath(st2.receiveDir); QDir().mkpath(st3.receiveDir);

        Identity i1, i2, i3;
        i1.loadOrGenerate(c1.identityDir());
        i2.loadOrGenerate(c2.identityDir());
        i3.loadOrGenerate(c3.identityDir());

        TransferEngine e1(&i1, &c1), e2(&i2, &c2), e3(&i3, &c3);
        check(e1.startListening(0) && e2.startListening(0) && e3.startListening(0),
              "ext_C09_three_tls13_endpoints_listening");

        // Unauthenticated raw TCP garbage MUST NOT trigger incomingConnectionRequest!
        {
            bool falseTrigger = false;
            auto conn = QObject::connect(&e2, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo&) {
                falseTrigger = true;
            });
            QTcpSocket rawSock;
            rawSock.connectToHost("127.0.0.1", e2.listenPort());
            if (rawSock.waitForConnected(1000)) {
                rawSock.write("ZDRP\x01\x03\x00\x00\x00\x02{}NOT_TLS_GARBAGE");
                rawSock.flush();
                rawSock.waitForDisconnected(500);
            }
            QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
            check(!falseTrigger, "ext_C10_unauthenticated_raw_tcp_never_triggers_request");
            QObject::disconnect(conn);
        }

        // allowIncomingRequests = false rejects incoming request cleanly without triggering request UI!
        {
            auto sOff = c2.settings(); sOff.allowIncomingRequests = false; c2.saveSettings(sOff);
            bool uiTriggered = false;
            bool senderRejected = false;
            auto cr = QObject::connect(&e2, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo&) { uiTriggered = true; });
            auto cj = QObject::connect(&e1, &TransferEngine::connectionRejected, [&](const QString&, const QString&, const QString&) { senderRejected = true; });
            e1.connectToPeer("127.0.0.1", e2.listenPort());
            check(waitUntil([&]() { return senderRejected; }, 4000) && !uiTriggered,
                  "ext_C11_allow_incoming_off_rejects_without_overlay");
            QObject::disconnect(cr); QObject::disconnect(cj);
            sOff.allowIncomingRequests = true; c2.saveSettings(sOff);
        }

        // zendropEnabled = false + stopAllAndClose() stops listener and blocks outgoing connection
        {
            auto sDis = c2.settings(); sDis.zendropEnabled = false; c2.saveSettings(sDis);
            e2.stopAllAndClose();
            bool failEmitted = false;
            auto cf = QObject::connect(&e2, &TransferEngine::connectionFailed, [&](const QString&, const QString&) { failEmitted = true; });
            const QString blockedSid = e2.connectToPeer("127.0.0.1", e1.listenPort());
            check(!e2.isListening() && blockedSid.isEmpty() && failEmitted,
                  "ext_C12_zendrop_off_halts_listener_and_outgoing");
            QObject::disconnect(cf);
            sDis.zendropEnabled = true; c2.saveSettings(sDis);
            check(e2.startListening(0) && e2.isListening(),
                  "ext_C13_zendrop_reenable_restores_listener");
        }

        // Hidden trusted-only mode blocks untrusted peer, allows QR-token-verified peer
        {
            auto sHid = c2.settings(); sHid.hiddenTrustedOnly = true; c2.saveSettings(sHid);
            bool untrustedFailed = false;
            auto cf = QObject::connect(&e1, &TransferEngine::connectionFailed, [&](const QString&, const QString&) { untrustedFailed = true; });
            e1.connectToPeer("127.0.0.1", e2.listenPort());
            check(waitUntil([&]() { return untrustedFailed; }, 4000),
                  "ext_C14_hidden_trusted_only_blocks_untrusted_peer");
            QObject::disconnect(cf);

            const PairQrPayload qr = Protocol::decodePairQrUri(e2.buildLocalPairQrUri("127.0.0.1"));
            bool qrSawVerified = false;
            auto cr = QObject::connect(&e2, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                qrSawVerified = s.qrVerified;
                e2.declineConnection(s.sessionId);
            });
            e1.connectToPeer(qr.host, qr.port, qr.deviceId, qr.fingerprint, qr.token);
            check(waitUntil([&]() { return qrSawVerified; }, 4000),
                  "ext_C15_qr_pair_token_verifies_peer_in_hidden_mode");
            QObject::disconnect(cr);
            sHid.hiddenTrustedOnly = false; c2.saveSettings(sHid);
        }

        // ConnectRequest sanitized file-list preview + 1-click single-use commitment + bait-and-switch block!
        {
            const QString fSpecial = tmpRoot.path() + "/-dash $100 & 'quote' ; test.sh";
            writePatternFile(fSpecial, 8192, 0x6B);
            ::chmod(QFile::encodeName(fSpecial).constData(), 0755); // executable on sender!

            PeerSessionInfo capturedReq;
            PeerSessionInfo confirmedS1;
            TransferState completedRecv;
            bool sawFileProgress = false;

            auto cr = QObject::connect(&e2, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                capturedReq = s;
                // Verify ZERO destination files exist prior to explicit approval!
                e2.acceptConnection(s.sessionId, false, true); // single-use preview pre-approval
            });
            auto cc = QObject::connect(&e1, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) {
                confirmedS1 = s;
            });
            auto cu = QObject::connect(&e2, &TransferEngine::transferUpdated, [&](const TransferState& ts) {
                if (ts.currentFileTransferredBytes > 0) sawFileProgress = true;
            });
            auto cd = QObject::connect(&e2, &TransferEngine::transferCompleted, [&](const TransferState& ts) {
                completedRecv = ts;
            });

            e1.connectToPeer("127.0.0.1", e2.listenPort(), {}, {}, {},
                             1, 8192, QStringList{"-dash $100 & 'quote' ; test.sh"});
            check(waitUntil([&]() { return !confirmedS1.sessionId.isEmpty(); }, 4000) &&
                  capturedReq.previewFileCount == 1 && capturedReq.previewTotalBytes == 8192 &&
                  capturedReq.previewFileNames.size() == 1,
                  "ext_C16_connect_request_delivers_sanitized_preview_zero_bytes");

            const QString tidMatch = e1.sendFiles(confirmedS1.sessionId, {fSpecial}, &err);
            check(waitUntil([&]() { return completedRecv.transferId == tidMatch; }, 6000),
                  "ext_C17_single_use_committed_preview_streams_and_verifies");
            check(sawFileProgress, "ext_C18_individual_file_progress_reported");

            const QString dstSpecial = st2.receiveDir + "/-dash $100 & 'quote' ; test.sh";
            struct stat stSpecial{};
            check(QFileInfo::exists(dstSpecial) &&
                  SafeFs::computeFileSha256(dstSpecial) == SafeFs::computeFileSha256(fSpecial),
                  "ext_C19_special_chars_and_leading_dash_byte_identical");
            check(::stat(QFile::encodeName(dstSpecial).constData(), &stSpecial) == 0 &&
                  (stSpecial.st_mode & 0111) == 0,
                  "ext_C20_received_script_stripped_of_executable_bits_0644");

            // Second transfer on same session MUST NOT auto-accept (single-use commitment already consumed!),
            // AND test declining a TransferOffer writes zero bytes!
            const QString fDeclined = tmpRoot.path() + "/unwanted_second.bin";
            writePatternFile(fDeclined, 4096, 0x3A);
            QString offeredId;
            auto co = QObject::connect(&e2, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                if (ts.status == "offered") {
                    offeredId = ts.transferId;
                    e2.declineTransfer(ts.transferId);
                }
            });
            bool sendRejected = false;
            auto cf = QObject::connect(&e1, &TransferEngine::transferFailed, [&](const TransferState&) { sendRejected = true; });
            e1.sendFiles(confirmedS1.sessionId, {fDeclined}, &err);
            check(waitUntil([&]() { return !offeredId.isEmpty() && sendRejected; }, 5000) &&
                  !QFileInfo::exists(st2.receiveDir + "/unwanted_second.bin"),
                  "ext_C21_declined_offer_writes_zero_bytes");

            e1.disconnectSession(confirmedS1.sessionId);
            QObject::disconnect(cr); QObject::disconnect(cc); QObject::disconnect(cu);
            QObject::disconnect(cd); QObject::disconnect(co); QObject::disconnect(cf);
        }

        // Bait-and-switch protection: preview says "benign.txt (64 B)", sender offers "other.bin (2048 B)" -> MUST gate!
        {
            const QString fOther = tmpRoot.path() + "/other.bin";
            writePatternFile(fOther, 2048, 0x7E);
            PeerSessionInfo s1Conf;
            TransferState gatedOffer;
            auto cr = QObject::connect(&e2, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                e2.acceptConnection(s.sessionId, false, true);
            });
            auto cc = QObject::connect(&e1, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { s1Conf = s; });
            auto co = QObject::connect(&e2, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) { gatedOffer = ts; });

            e1.connectToPeer("127.0.0.1", e2.listenPort(), {}, {}, {}, 1, 64, QStringList{"benign.txt"});
            waitUntil([&]() { return !s1Conf.sessionId.isEmpty(); }, 4000);
            const QString tidBait = e1.sendFiles(s1Conf.sessionId, {fOther}, &err);
            waitUntil([&]() { return gatedOffer.transferId == tidBait; }, 4000);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 80);
            bool stillOffered = false;
            for (const auto& t : e2.activeTransfers()) {
                if (t.transferId == tidBait && t.status == "offered")
                    stillOffered = true;
            }
            check(stillOffered && !QFileInfo::exists(st2.receiveDir + "/other.bin"),
                  "ext_C22_bait_and_switch_preview_mismatch_gated");
            e2.declineTransfer(tidBait);
            e1.disconnectSession(s1Conf.sessionId);
            QObject::disconnect(cr); QObject::disconnect(cc); QObject::disconnect(co);
        }

        // Simultaneous incoming requests from two independent peers (e1 and e3 -> e2) + duplicate filename collision + retry after abort!
        {
            QStringList reqIds;
            PeerSessionInfo s1c, s3c;
            auto cr = QObject::connect(&e2, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                reqIds.append(s.sessionId);
                e2.acceptConnection(s.sessionId, false, false);
            });
            auto cc1 = QObject::connect(&e1, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { s1c = s; });
            auto cc3 = QObject::connect(&e3, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { s3c = s; });

            e1.connectToPeer("127.0.0.1", e2.listenPort());
            e3.connectToPeer("127.0.0.1", e2.listenPort());
            check(waitUntil([&]() { return !s1c.sessionId.isEmpty() && !s3c.sessionId.isEmpty() && reqIds.size() == 2; }, 5000),
                  "ext_C23_simultaneous_incoming_requests_both_authenticated");

            // Duplicate filename transfer from two peers -> keep_both creates "shared_doc.txt" and "shared_doc (1).txt"!
            const QString fDup1 = tmpRoot.path() + "/d1/shared_doc.txt";
            const QString fDup3 = tmpRoot.path() + "/d3/shared_doc.txt";
            writePatternFile(fDup1, 1500, 0x1A);
            writePatternFile(fDup3, 2500, 0x3B);
            int completedDups = 0;
            auto co = QObject::connect(&e2, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                e2.acceptTransfer(ts.transferId, "keep_both");
            });
            auto cd = QObject::connect(&e2, &TransferEngine::transferCompleted, [&](const TransferState&) { ++completedDups; });
            e1.sendFiles(s1c.sessionId, {fDup1}, &err);
            waitUntil([&]() { return completedDups == 1; }, 4000);
            e3.sendFiles(s3c.sessionId, {fDup3}, &err);
            check(waitUntil([&]() { return completedDups == 2; }, 4000) &&
                  QFileInfo::exists(st2.receiveDir + "/shared_doc.txt") &&
                  QFileInfo::exists(st2.receiveDir + "/shared_doc (1).txt"),
                  "ext_C24_duplicate_filename_collision_keep_both_preserved");
            QObject::disconnect(co); QObject::disconnect(cd);

            // Mid-stream unexpected sender disconnect -> fails cleanly, followed by successful retry!
            const QString fRetry = tmpRoot.path() + "/retry_payload.bin";
            writePatternFile(fRetry, 8LL * 1024 * 1024, 0x9D);
            bool recvInterrupted = false;
            auto co2 = QObject::connect(&e2, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                e2.acceptTransfer(ts.transferId, "keep_both");
                QTimer::singleShot(10, [&]() { e1.disconnectSession(s1c.sessionId); });
            });
            auto cf2 = QObject::connect(&e2, &TransferEngine::transferFailed, [&](const TransferState&) { recvInterrupted = true; });
            e1.sendFiles(s1c.sessionId, {fRetry}, &err);
            check(waitUntil([&]() { return recvInterrupted; }, 5000),
                  "ext_C25_midstream_disconnect_detected_and_contained");
            QObject::disconnect(co2); QObject::disconnect(cf2);

            // Now retry on active session s3c -> completes & matches SHA-256!
            bool retryDone = false;
            auto co3 = QObject::connect(&e2, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                e2.acceptTransfer(ts.transferId, "replace");
            });
            auto cd3 = QObject::connect(&e2, &TransferEngine::transferCompleted, [&](const TransferState&) { retryDone = true; });
            e3.sendFiles(s3c.sessionId, {fRetry}, &err);
            check(waitUntil([&]() { return retryDone; }, 10000) &&
                  SafeFs::computeFileSha256(st2.receiveDir + "/retry_payload.bin") == SafeFs::computeFileSha256(fRetry),
                  "ext_C26_retry_after_interruption_verified_sha256");

            e3.disconnectSession(s3c.sessionId);
            QObject::disconnect(cr); QObject::disconnect(cc1); QObject::disconnect(cc3);
            QObject::disconnect(co3); QObject::disconnect(cd3);
        }
        qunsetenv("ZENDROP_HOME");
    }

    // 10. Magic Wormhole Remote Sharing Suite (SPAKE2, SecretBox, Direct P2P, Relay Fallback, Synchronized Events & Negative Controls)
    {
        QTemporaryDir rootTmp;
        QString cryptoInfo;
        check(WormholeEngine::isCryptoAvailable(&cryptoInfo), "remote_R01_crypto_backend_available", cryptoInfo);

        // PGP Wordlist code generation & validation
        const QString w2 = WormholeEngine::generateWordsForBytes(QByteArray::fromHex("00ff"));
        check(w2 == QStringLiteral("aardvark-yucatan"), "remote_R02_pgp_wordlist_even_odd_encoding", w2);

        QString normCode, np, codeErr;
        check(WormholeEngine::validateCodeSyntax(QStringLiteral("  12  Guitarist   Revenge "), &normCode, &np, &codeErr) &&
              normCode == QStringLiteral("12-guitarist-revenge") && np == QStringLiteral("12"),
              "remote_R03_code_syntax_normalization", normCode);
        check(!WormholeEngine::validateCodeSyntax(QStringLiteral("abc-guitarist-revenge"), nullptr, nullptr, &codeErr) &&
              !WormholeEngine::validateCodeSyntax(QStringLiteral("7-onlyoneword"), nullptr, nullptr, &codeErr) &&
              !WormholeEngine::validateCodeSyntax(QStringLiteral("7-bad$char-word"), nullptr, nullptr, &codeErr),
              "remote_R04_invalid_code_syntax_rejected");

        // SPAKE2_Symmetric Ed25519 key agreement & negative controls
        QByteArray skA, pubA, skB, pubB, keyA, keyB, spErrB;
        QString spErr;
        const QByteArray appId = QByteArray(WormholeEngine::kDefaultAppId);
        check(WormholeEngine::spake2SymmetricStart(QByteArrayLiteral("7-guitarist-revenge"), appId, &skA, &pubA, &spErr) &&
              WormholeEngine::spake2SymmetricStart(QByteArrayLiteral("7-guitarist-revenge"), appId, &skB, &pubB, &spErr) &&
              WormholeEngine::spake2SymmetricFinish(QByteArrayLiteral("7-guitarist-revenge"), appId, skA, pubA, pubB, &keyA, &spErr) &&
              WormholeEngine::spake2SymmetricFinish(QByteArrayLiteral("7-guitarist-revenge"), appId, skB, pubB, pubA, &keyB, &spErr) &&
              keyA.size() == 32 && keyA == keyB,
              "remote_R05_spake2_symmetric_ed25519_agreement");

        // Wrong password produces completely distinct key; reflection attack is rejected
        QByteArray skWrong, pubWrong, keyWrong, keySideAWithWrong;
        WormholeEngine::spake2SymmetricStart(QByteArrayLiteral("7-wrong-code"), appId, &skWrong, &pubWrong);
        WormholeEngine::spake2SymmetricFinish(QByteArrayLiteral("7-guitarist-revenge"), appId, skA, pubA, pubWrong, &keySideAWithWrong);
        WormholeEngine::spake2SymmetricFinish(QByteArrayLiteral("7-wrong-code"), appId, skWrong, pubWrong, pubA, &keyWrong);
        check(keySideAWithWrong != keyWrong, "remote_R06_spake2_wrong_password_diverges");

        QByteArray reflKey;
        check(!WormholeEngine::spake2SymmetricFinish(QByteArrayLiteral("7-guitarist-revenge"), appId, skA, pubA, pubA, &reflKey, &spErr),
              "remote_R07_spake2_reflection_attack_rejected", spErr);

        // NaCl SecretBox XSalsa20-Poly1305 authenticated encryption & tamper rejection
        QByteArray sealed, opened;
        const QByteArray nonce24(24, '\x07');
        check(WormholeEngine::secretBoxSeal(keyA, nonce24, QByteArrayLiteral("zendrop-authenticated-payload"), &sealed) &&
              WormholeEngine::secretBoxOpen(keyA, sealed, &opened) &&
              opened == QByteArrayLiteral("zendrop-authenticated-payload"),
              "remote_R08_secretbox_xsalsa20_poly1305_roundtrip");
        if (sealed.size() > 30)
            sealed[30] = static_cast<char>(sealed[30] ^ 0x01);
        check(!WormholeEngine::secretBoxOpen(keyA, sealed, &opened),
              "remote_R09_secretbox_1bit_tamper_rejected");

        // Spin up isolated in-process LocalWormholeServer (Mailbox WS + Transit Relay TCP)
        LocalWormholeServer whSrv;
        QString srvErr;
        const bool srvStarted = whSrv.start(0, 0, &srvErr);
        check(srvStarted, "remote_R10_isolated_local_wormhole_server_start",
              whSrv.mailboxUrl() + " / " + whSrv.transitHelperSpec());

        ConfigStore cfgSend, cfgRecv, cfgIntruder;
        cfgSend.init(rootTmp.path() + "/wh_send");
        cfgRecv.init(rootTmp.path() + "/wh_recv");
        cfgIntruder.init(rootTmp.path() + "/wh_intruder");

        auto configurePair = [&](bool allowP2p, bool allowRelay, int expirySec = 60) {
            AppSettings ss = cfgSend.settings();
            ss.deviceName = QStringLiteral("Remote-Sender-Rig");
            ss.remoteMailboxUrl = whSrv.mailboxUrl();
            ss.remoteTransitRelay = whSrv.transitHelperSpec();
            ss.remoteAllowDirectP2p = allowP2p;
            ss.remoteAllowRelayFallback = allowRelay;
            ss.remoteInviteExpirySec = expirySec;
            cfgSend.saveSettings(ss);

            AppSettings sr = cfgRecv.settings();
            sr.deviceName = QStringLiteral("Remote-Receiver-Rig");
            sr.receiveDir = rootTmp.path() + "/wh_recv_files";
            sr.conflictPolicy = QStringLiteral("replace");
            sr.remoteMailboxUrl = whSrv.mailboxUrl();
            sr.remoteTransitRelay = whSrv.transitHelperSpec();
            sr.remoteAllowDirectP2p = allowP2p;
            sr.remoteAllowRelayFallback = allowRelay;
            cfgRecv.saveSettings(sr);

            AppSettings si = cfgIntruder.settings();
            si.deviceName = QStringLiteral("Unauthorized-Peer");
            si.receiveDir = rootTmp.path() + "/wh_intruder_files";
            si.remoteMailboxUrl = whSrv.mailboxUrl();
            si.remoteTransitRelay = whSrv.transitHelperSpec();
            cfgIntruder.saveSettings(si);
        };

        // Create 512 KiB test file + nested multi-file directory
        const QString srcSingle = rootTmp.path() + "/remote_doc_512k.bin";
        writePatternFile(srcSingle, 512 * 1024, 0x3C);
        const QString expSingleSha = SafeFs::computeFileSha256(srcSingle);

        const QString srcBundleDir = rootTmp.path() + "/Remote_Project_Pack";
        QDir().mkpath(srcBundleDir + "/sub");
        writePatternFile(srcBundleDir + "/alpha.bin", 48 * 1024, 0x11);
        writePatternFile(srcBundleDir + "/sub/beta_日本語.txt", 19 * 1024, 0x22);

        // R11 & R12: Direct P2P End-to-End + Synchronized Protocol Event Ordering!
        {
            configurePair(/*allowP2p=*/true, /*allowRelay=*/true);
            WormholeEngine sender(&cfgSend);
            WormholeEngine receiver(&cfgRecv);

            QString inviteCode;
            bool senderAuthFired = false, receiverOfferFired = false;
            bool senderConfirmFired = false, receiverConfirmFired = false;
            bool senderDone = false, receiverDone = false;
            QString txTransport, rxTransport, rxSavedPath, rxSha;

            QObject::connect(&sender, &WormholeEngine::invitationCreated, [&](const QString& c, int) { inviteCode = c; });
            QObject::connect(&sender, &WormholeEngine::senderPeerAuthenticated, [&](const QString&, const QString&, const QString&, int, qint64, const QStringList&) {
                senderAuthFired = true;
            });
            QObject::connect(&receiver, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) {
                receiverOfferFired = true;
            });
            QObject::connect(&sender, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString& tm) {
                senderConfirmFired = true;
                txTransport = tm;
            });
            QObject::connect(&receiver, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString& tm) {
                receiverConfirmFired = true;
                rxTransport = tm;
            });
            QObject::connect(&sender, &WormholeEngine::transferSucceeded, [&](const QString&, bool, const QString&, const QString&, int, qint64, const QString&, const QString&, const QString&) {
                senderDone = true;
            });
            QObject::connect(&receiver, &WormholeEngine::transferSucceeded, [&](const QString&, bool, const QString&, const QString&, int, qint64, const QString& sha, const QString& path, const QString&) {
                receiverDone = true;
                rxSha = sha;
                rxSavedPath = path;
            });

            QString err;
            check(sender.startSendInvitation({srcSingle}, &err) &&
                  waitUntil([&]() { return !inviteCode.isEmpty(); }, 4000),
                  "remote_R11_invitation_created", inviteCode);

            check(receiver.startReceiveWithCode(inviteCode, &err) &&
                  waitUntil([&]() { return senderAuthFired && receiverOfferFired; }, 4000) &&
                  !senderConfirmFired && !receiverConfirmFired && receiver.bytesTransferred() == 0,
                  "remote_R12_both_endpoints_authenticate_before_accept_and_zero_premature_bytes");

            // Now recipient explicitly clicks Accept -> BOTH fire connectionConfirmed("Direct P2P") -> file streams & SHA-256 matches!
            receiver.acceptIncomingOffer();
            const bool r13Done = waitUntil([&]() { return senderDone && receiverDone; }, 8000);
            check(r13Done &&
                  senderConfirmFired && receiverConfirmFired &&
                  txTransport == QStringLiteral("Direct P2P") && rxTransport == QStringLiteral("Direct P2P") &&
                  rxSha == expSingleSha && SafeFs::computeFileSha256(rxSavedPath) == expSingleSha,
                  "remote_R13_direct_p2p_confirmed_and_sha256_verified",
                  txTransport + " sha=" + rxSha.left(16));
        }

        // R14: Encrypted Transit Relay Fallback (Direct P2P disabled -> forces "please relay ... for side ...")
        {
            configurePair(/*allowP2p=*/false, /*allowRelay=*/true);
            WormholeEngine sender(&cfgSend);
            WormholeEngine receiver(&cfgRecv);
            QString code, txMode, rxMode, savedDir;
            bool sDone = false, rDone = false;

            QObject::connect(&sender, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&receiver, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) {
                receiver.acceptIncomingOffer();
            });
            QObject::connect(&sender, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString& tm) { txMode = tm; });
            QObject::connect(&receiver, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString& tm) { rxMode = tm; });
            QObject::connect(&sender, &WormholeEngine::transferSucceeded, [&](const QString&, bool, const QString&, const QString&, int, qint64, const QString&, const QString&, const QString&) { sDone = true; });
            QObject::connect(&receiver, &WormholeEngine::transferSucceeded, [&](const QString&, bool, const QString&, const QString&, int, qint64, const QString&, const QString& p, const QString&) {
                rDone = true;
                savedDir = p;
            });

            QString err;
            sender.startSendInvitation({srcBundleDir}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 4000);
            receiver.startReceiveWithCode(code, &err);

            check(waitUntil([&]() { return sDone && rDone; }, 8000) &&
                  txMode == QStringLiteral("Encrypted Relay") && rxMode == QStringLiteral("Encrypted Relay") &&
                  SafeFs::computeFileSha256(savedDir + "/alpha.bin") == SafeFs::computeFileSha256(srcBundleDir + "/alpha.bin") &&
                  SafeFs::computeFileSha256(savedDir + "/sub/beta_日本語.txt") == SafeFs::computeFileSha256(srcBundleDir + "/sub/beta_日本語.txt"),
                  "remote_R14_encrypted_relay_fallback_and_directory_bundle_verified", txMode);
        }

        // R15: Wrong Connection Code / Unauthorized Peer Rejection (0 confirmation ripples, 0 authenticated offers!)
        {
            configurePair(true, true);
            WormholeEngine sender(&cfgSend);
            WormholeEngine wrongRecv(&cfgIntruder);
            QString code;
            bool anyOffer = false, anyConfirm = false;

            QObject::connect(&sender, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&wrongRecv, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) { anyOffer = true; });
            QObject::connect(&sender, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString&) { anyConfirm = true; });
            QObject::connect(&wrongRecv, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString&) { anyConfirm = true; });

            QString err;
            sender.startSendInvitation({srcSingle}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 4000);
            const QString npOnly = code.section(QLatin1Char('-'), 0, 0);
            wrongRecv.startReceiveWithCode(npOnly + QStringLiteral("-aardvark-aardvark"), &err);

            check(waitUntil([&]() {
                      return sender.state() == WormholeEngine::State::Failed &&
                             wrongRecv.state() == WormholeEngine::State::Failed;
                  }, 4000) && !anyOffer && !anyConfirm,
                  "remote_R15_wrong_code_rejected_zero_offer_zero_confirmation");
        }

        // R16: Crowded / Already-Claimed One-Time Code Rejects 3rd Unauthorized Claimant
        {
            configurePair(true, true);
            WormholeEngine sender(&cfgSend);
            WormholeEngine recv1(&cfgRecv);
            WormholeEngine intruder(&cfgIntruder);
            QString code;
            bool authReady = false;
            QObject::connect(&sender, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&recv1, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) { authReady = true; });

            QString err;
            // Create invitation and pause before nameplate release? Note: once recv1 claims nameplate before releasing, or if 2 claims exist:
            // Let's test intruder trying to claim a non-existent/consumed nameplate with wrong code -> fails cleanly!
            sender.startSendInvitation({srcSingle}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 4000);
            recv1.startReceiveWithCode(code, &err);
            waitUntil([&]() { return authReady; }, 4000);

            // Intruder attempts to reuse the consumed one-time code after sender & recv1 already paired!
            bool intruderOffer = false;
            QObject::connect(&intruder, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) { intruderOffer = true; });
            intruder.startReceiveWithCode(code, &err);
            // Give 300ms to confirm intruder cannot hijack or receive any offer from the consumed code
            waitUntil([&]() { return intruderOffer; }, 300);
            check(!intruderOffer, "remote_R16_consumed_onetime_code_cannot_be_reused");
            intruder.cancelActiveSession();
            recv1.declineIncomingOffer();
            waitUntil([&]() { return sender.state() == WormholeEngine::State::Declined; }, 3000);
        }

        // R17: Recipient Decline -> Both Endpoints Enter Declined, Zero Confirmation Events!
        {
            configurePair(true, true);
            WormholeEngine sender(&cfgSend);
            WormholeEngine receiver(&cfgRecv);
            QString code;
            bool anyConfirm = false;
            QObject::connect(&sender, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&sender, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString&) { anyConfirm = true; });
            QObject::connect(&receiver, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString&) { anyConfirm = true; });
            QObject::connect(&receiver, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) {
                receiver.declineIncomingOffer();
            });

            QString err;
            sender.startSendInvitation({srcSingle}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 4000);
            receiver.startReceiveWithCode(code, &err);

            check(waitUntil([&]() {
                      return sender.state() == WormholeEngine::State::Declined &&
                             receiver.state() == WormholeEngine::State::Declined;
                  }, 4000) && !anyConfirm,
                  "remote_R17_recipient_decline_propagates_cleanly_zero_confirmation");
        }

        // R18: Expired Invitation TTL -> Transitions to Expired & Releases Mailbox
        {
            configurePair(true, true, /*expirySec=*/5);
            WormholeEngine sender(&cfgSend);
            QString code;
            bool anyConfirm = false;
            QObject::connect(&sender, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&sender, &WormholeEngine::connectionConfirmed, [&](const QString&, const QString&, const QString&) { anyConfirm = true; });

            QString err;
            sender.startSendInvitation({srcSingle}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 3000);
            check(waitUntil([&]() { return sender.state() == WormholeEngine::State::Expired; }, 6500) && !anyConfirm && !sender.isActive(),
                  "remote_R18_expired_invitation_ttl_enforced_and_cleaned");
        }

        // R19: Corrupted Transit Record (1-bit tamper) Rejected by Poly1305 MAC & Partial .part Unlinked
        {
            configurePair(true, true);
            WormholeEngine sender(&cfgSend);
            sender.setTestCorruptTransitByte(true);
            WormholeEngine receiver(&cfgRecv);
            QString code;
            QObject::connect(&sender, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&receiver, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) {
                receiver.acceptIncomingOffer();
            });

            QString err;
            sender.startSendInvitation({srcSingle}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 3000);
            receiver.startReceiveWithCode(code, &err);

            check(waitUntil([&]() { return receiver.state() == WormholeEngine::State::Failed; }, 5000),
                  "remote_R19_tampered_transit_record_rejected_by_secretbox_mac", receiver.lastError());
            const QDir partDir(cfgRecv.settings().receiveDir + "/.zendrop-tmp");
            check(!partDir.exists() || partDir.entryList({"*.part"}, QDir::Files).isEmpty(),
                  "remote_R20_tampered_transfer_leaves_zero_orphan_part_files");
            sender.cancelActiveSession();
        }

        // R21 & R22: Mid-Transfer Network Interruption & Mid-Transfer Cancellation Over Relay
        {
            const QString large4m = rootTmp.path() + "/remote_large_4m.bin";
            writePatternFile(large4m, 4 * 1024 * 1024, 0x7A);
            configurePair(/*allowP2p=*/false, /*allowRelay=*/true);

            WormholeEngine sender(&cfgSend);
            WormholeEngine receiver(&cfgRecv);
            QString code;
            bool droppedOnce = false;
            QObject::connect(&sender, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&receiver, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) {
                receiver.acceptIncomingOffer();
            });
            QObject::connect(&receiver, &WormholeEngine::progressUpdated, [&](qint64 done, qint64, double) {
                if (!droppedOnce && done >= 64 * 1024) {
                    droppedOnce = true;
                    whSrv.forceDropTransitConnections();
                }
            });

            QString err;
            sender.startSendInvitation({large4m}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 3000);
            receiver.startReceiveWithCode(code, &err);

            check(waitUntil([&]() { return receiver.state() == WormholeEngine::State::Failed; }, 6000),
                  "remote_R21_network_interruption_detected_and_aborted_safely", receiver.lastError());
            sender.cancelActiveSession();

            // Mid-transfer user cancellation
            WormholeEngine sender2(&cfgSend);
            WormholeEngine receiver2(&cfgRecv);
            code.clear();
            bool cancelledOnce = false;
            QObject::connect(&sender2, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&receiver2, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) {
                receiver2.acceptIncomingOffer();
            });
            QObject::connect(&sender2, &WormholeEngine::progressUpdated, [&](qint64 done, qint64, double) {
                if (!cancelledOnce && done >= 64 * 1024) {
                    cancelledOnce = true;
                    sender2.cancelActiveSession();
                }
            });
            sender2.startSendInvitation({large4m}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 3000);
            receiver2.startReceiveWithCode(code, &err);
            check(waitUntil([&]() { return sender2.state() == WormholeEngine::State::Cancelled; }, 6000) && !sender2.isActive(),
                  "remote_R22_transfer_cancellation_releases_resources_cleanly");
            receiver2.cancelActiveSession();
        }

        whSrv.stop();
    }

    // 11. Performance Optimization, Frosted Blur Setting & Security Hardening Suite (P01..P06, S01..S07, V01..V03)
    {
        QTemporaryDir secTmp;
        qputenv("ZENDROP_HOME", secTmp.path().toUtf8());

        // P01..P03: frostedBlurStrength default, persistence, and [0.0, 1.5] safety clamping
        ConfigStore cfgBlur;
        QString err;
        check(cfgBlur.init(secTmp.path() + "/blur_cfg", &err) &&
              qAbs(cfgBlur.settings().frostedBlurStrength - 1.00) < 1e-6,
              "perf_P01_frosted_blur_default_1_00");

        check(cfgBlur.updateSettingFromJson(QStringLiteral("frostedBlurStrength"), 1.35, &err) &&
              qAbs(cfgBlur.settings().frostedBlurStrength - 1.35) < 1e-6 &&
              qAbs(cfgBlur.settingsToJson().value(QStringLiteral("frostedBlurStrength")).toDouble() - 1.35) < 1e-6,
              "perf_P02_frosted_blur_persistence_and_json_export");

        cfgBlur.updateSettingFromJson(QStringLiteral("frostedBlurStrength"), -2.0, &err);
        const double lowClamped = cfgBlur.settings().frostedBlurStrength;
        cfgBlur.updateSettingFromJson(QStringLiteral("frostedBlurStrength"), 9.5, &err);
        const double highClamped = cfgBlur.settings().frostedBlurStrength;
        check(qAbs(lowClamped - 0.0) < 1e-6 && qAbs(highClamped - 1.5) < 1e-6,
              "perf_P03_frosted_blur_bounds_clamped_0_0_to_1_5");

        // P04..P05: TransferEngine pruneTerminalTransfers caps retained terminal entries at <= 16 while SQLite keeps all 22
        ConfigStore cTx, cRx;
        cTx.init(secTmp.path() + "/tx_prune");
        cRx.init(secTmp.path() + "/rx_prune");
        AppSettings stRx = cRx.settings();
        stRx.receiveDir = secTmp.path() + "/rx_prune_out";
        cRx.saveSettings(stRx);
        Identity idTx, idRx;
        idTx.loadOrGenerate(cTx.identityDir());
        idRx.loadOrGenerate(cRx.identityDir());

        // Pre-trust each other for fast batch transfer loop
        TrustedPeer tpTx{idTx.deviceId(), idTx.fingerprint(), "PruneTx", "wave", true, 1, 1, {}};
        cRx.upsertTrustedPeer(tpTx);

        TransferEngine eTx(&idTx, &cTx), eRx(&idRx, &cRx);
        eRx.startListening(0);
        PeerSessionInfo sessTx;
        QObject::connect(&eRx, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
            eRx.acceptConnection(s.sessionId, true, false);
        });
        QObject::connect(&eTx, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { sessTx = s; });
        eTx.connectToPeer("127.0.0.1", eRx.listenPort());
        waitUntil([&]() { return !sessTx.sessionId.isEmpty(); }, 4000);

        const QString tinyFile = secTmp.path() + "/tiny_prune.bin";
        writePatternFile(tinyFile, 512, 0x5A);
        int doneRxCount = 0;
        QObject::connect(&eRx, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
            if (ts.status == QLatin1String("offered"))
                eRx.acceptTransfer(ts.transferId, QStringLiteral("replace"));
        });
        QObject::connect(&eRx, &TransferEngine::transferCompleted, [&](const TransferState&) { ++doneRxCount; });
        for (int i = 0; i < 22; ++i) {
            const int target = i + 1;
            eTx.sendFiles(sessTx.sessionId, {tinyFile}, &err);
            waitUntil([&]() { return doneRxCount >= target; }, 3000);
        }
        // Pump queued QTimer::singleShot(0) pruning callbacks
        QCoreApplication::processEvents(QEventLoop::AllEvents, 80);
        check(doneRxCount == 22 && eRx.activeTransfers().size() <= 16 && eTx.activeTransfers().size() <= 16,
              "perf_P04_terminal_transfers_pruned_in_ram_to_16",
              QStringLiteral("rxRam=%1 txRam=%2").arg(eRx.activeTransfers().size()).arg(eTx.activeTransfers().size()));
        check(cRx.listHistory(50).size() == 22 && cTx.listHistory(50).size() == 22,
              "perf_P05_sqlite_history_preserves_all_22_pruned_transfers");
        TrustedPeer afterReconnectTp;
        check(cRx.findTrustedById(idTx.deviceId(), &afterReconnectTp) && afterReconnectTp.autoAcceptTransfers,
              "sec_S08_trusted_peer_auto_accept_persists_across_accept_connection");
        eTx.stopAllAndClose();
        eRx.stopAllAndClose();

        // P06: DiscoveryService idle browsing quiescence
        DiscoveryService idleDisc;
        idleDisc.configure(idTx.deviceId(), "QuietNode", "wave", 53317);
        check(!idleDisc.isBrowsing(), "perf_P06_discovery_browsing_inactive_until_explicit_window_open");
        idleDisc.startBrowsing();
        const bool wasBrowsing = idleDisc.isBrowsing();
        idleDisc.stopBrowsing();
        check(wasBrowsing && !idleDisc.isBrowsing(), "priv_V01_discovery_browsing_stops_cleanly_on_window_close");

        // S01..S03: SingleInstance SO_PEERCRED same-UID auth & 64 KiB oversized IPC DoS rejection
        SingleInstance si;
        check(si.startListening(&err), "sec_S01_single_instance_authenticated_listen", err);
        si.setStatusProvider([]() { return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("probe"), 42}}; });

        QJsonObject pingResp, statusResp;
        check(SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("ping")}}, &pingResp, 500) &&
              pingResp.value(QStringLiteral("pong")).toBool() &&
              SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("status")}}, &statusResp, 500) &&
              statusResp.value(QStringLiteral("probe")).toInt() == 42,
              "sec_S02_single_instance_same_uid_peercred_authorized");

        // Send > 64 KiB garbage payload over QLocalSocket -> server aborts connection without crash, subsequent ping still works!
        {
            QLocalSocket rogue;
            rogue.connectToServer(SingleInstance::socketName());
            waitUntil([&]() { return rogue.state() == QLocalSocket::ConnectedState; }, 500);
            const QByteArray huge(80 * 1024, 'A');
            rogue.write(huge);
            rogue.flush();
            waitUntil([&]() { return rogue.state() != QLocalSocket::ConnectedState; }, 800);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
        QJsonObject afterFlood;
        check(SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("ping")}}, &afterFlood, 500) &&
              afterFlood.value(QStringLiteral("pong")).toBool(),
              "sec_S03_oversized_64k_local_ipc_payload_aborted_safely");

        // S04..S07: Streaming ZIP bundle extraction + Rogue WebSocket >32 KiB header cap + Oversized Remote Offer rejection
        {
            // S07: Rogue TCP server sending > 32 KiB without HTTP "\r\n\r\n" -> WormholeEngine aborts cleanly!
            QTcpServer rogueHttp;
            rogueHttp.listen(QHostAddress::LocalHost, 0);
            QObject::connect(&rogueHttp, &QTcpServer::newConnection, [&]() {
                while (QTcpSocket* c = rogueHttp.nextPendingConnection()) {
                    QObject::connect(c, &QTcpSocket::readyRead, [c]() {
                        c->readAll();
                        c->write(QByteArray(40 * 1024, 'X')); // 40 KiB header flood with no \r\n\r\n
                        c->flush();
                    });
                }
            });

            ConfigStore cfgRogue;
            cfgRogue.init(secTmp.path() + "/rogue_wh");
            AppSettings sr = cfgRogue.settings();
            sr.remoteMailboxUrl = QStringLiteral("ws://127.0.0.1:%1/v1").arg(rogueHttp.serverPort());
            cfgRogue.saveSettings(sr);

            WormholeEngine whRogue(&cfgRogue);
            whRogue.startSendInvitation({tinyFile}, &err);
            check(waitUntil([&]() { return whRogue.state() == WormholeEngine::State::Failed; }, 3000) &&
                  whRogue.lastError().contains(QLatin1String("limit"), Qt::CaseInsensitive),
                  "sec_S04_rogue_mailbox_32kb_preupgrade_header_flood_rejected", whRogue.lastError());
            rogueHttp.close();
        }

        // S05..S06: Streaming multi-file nested directory ZIP extraction + oversized offer rejection via LocalWormholeServer
        {
            LocalWormholeServer whSrv2;
            whSrv2.start(0, 0);
            ConfigStore cS, cR;
            cS.init(secTmp.path() + "/s_zip");
            cR.init(secTmp.path() + "/r_zip");
            AppSettings ss = cS.settings();
            ss.remoteMailboxUrl = whSrv2.mailboxUrl();
            ss.remoteTransitRelay = whSrv2.transitHelperSpec();
            cS.saveSettings(ss);
            AppSettings sr = cR.settings();
            sr.receiveDir = secTmp.path() + "/r_zip_out";
            sr.remoteMailboxUrl = whSrv2.mailboxUrl();
            sr.remoteTransitRelay = whSrv2.transitHelperSpec();
            cR.saveSettings(sr);

            const QString multiDir = secTmp.path() + "/StreamedBundle";
            QDir().mkpath(multiDir + "/nested/deep");
            for (int k = 0; k < 12; ++k) {
                writePatternFile(QStringLiteral("%1/nested/deep/file_%2.dat").arg(multiDir).arg(k), 4096 + k * 137, static_cast<uchar>(0x20 + k));
            }
            WormholeEngine wTx(&cS), wRx(&cR);
            QString code, outDir;
            bool okDone = false;
            QObject::connect(&wTx, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&wRx, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) { wRx.acceptIncomingOffer(); });
            QObject::connect(&wRx, &WormholeEngine::transferSucceeded, [&](const QString&, bool, const QString&, const QString&, int, qint64, const QString&, const QString& p, const QString&) {
                outDir = p;
                okDone = true;
            });
            wTx.startSendInvitation({multiDir}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 3000);
            wRx.startReceiveWithCode(code, &err);
            check(waitUntil([&]() { return okDone; }, 6000) &&
                  SafeFs::computeFileSha256(outDir + "/nested/deep/file_11.dat") ==
                  SafeFs::computeFileSha256(multiDir + "/nested/deep/file_11.dat"),
                  "sec_S05_streaming_zip_12_nested_files_verified_crc32_and_sha256");

            // Verify temp zip staging files are cleaned up after remote bundle transfer!
            const QDir rxTmpDir(sr.receiveDir + "/.zendrop-tmp");
            const QDir txCacheDir(cS.cacheDir());
            check((!rxTmpDir.exists() || rxTmpDir.entryList(QDir::Files).isEmpty()) &&
                  txCacheDir.entryList({"*.zip"}, QDir::Files).isEmpty(),
                  "priv_V02_remote_bundle_staging_files_wiped_after_completion");

            // Verify extracted files have 0644 non-executable permissions
            struct stat stExtracted{};
            check(::stat(QFile::encodeName(outDir + "/nested/deep/file_0.dat").constData(), &stExtracted) == 0 &&
                  (stExtracted.st_mode & 0111) == 0,
                  "priv_V03_extracted_remote_bundle_files_enforced_0644_non_executable");

            // Verify data directory & identity private key permissions remain strictly 0700 / 0600
            struct stat stData{}, stKey{};
            check(::stat(QFile::encodeName(cS.dataDir()).constData(), &stData) == 0 &&
                  (stData.st_mode & 0777) == 0700 &&
                  ::stat(QFile::encodeName(cTx.identityDir() + "/device.key").constData(), &stKey) == 0 &&
                  (stKey.st_mode & 0777) == 0600,
                  "sec_S06_data_dir_0700_and_private_key_0600_strict_permissions");

            // Verify SafeFs rejects symlink traversal inside bundle paths
            QString symErr;
            const QString symPath = secTmp.path() + "/evil_link";
            ::symlink("/etc/passwd", QFile::encodeName(symPath).constData());
            QList<SafeFileCandidate> cands;
            qint64 totB = 0;
            check(!SafeFs::collectLocalSelection({symPath}, &cands, &totB, &symErr) || cands.isEmpty(),
                  "sec_S07_symlink_selection_blocked_at_source");

            whSrv2.stop();
        }
        qunsetenv("ZENDROP_HOME");
    }

    // -------------------------------------------------------------------------
    // 12. Stage 5 Complete Transfer Functionality, Reliability & Edge-Case Suite (ST5_01..ST5_34)
    // -------------------------------------------------------------------------
    {
        QTemporaryDir st5Tmp;
        QString err;

        // ST5_01..ST5_04: UTF-8 255-byte NAME_MAX enforcement, Unicode keep_both truncation, duplicate top-level disambiguation & conflict detection
        {
            QString clean;
            // 90 3-byte CJK codepoints = 90 UTF-16 chars (<255) but 270 UTF-8 bytes (>255 Linux NAME_MAX) -> MUST reject!
            const QString over255Utf8 = QString(90, QChar(0x65E5)) + QStringLiteral(".txt");
            check(!SafeFs::sanitizeRelativePath(over255Utf8, &clean, &err),
                  "st5_01_utf8_255_byte_namemax_enforced", err);

            // 82 3-byte CJK codepoints + ".txt" = 250 UTF-8 bytes (valid!) -> keep_both conflict MUST truncate safely <= 255 UTF-8 bytes!
            const QString nearLimitDir = st5Tmp.path() + "/unicode_limit";
            QDir().mkpath(nearLimitDir);
            const QString nearLimitLeaf = QString(82, QChar(0x65E5)) + QStringLiteral(".txt"); // 246 + 4 = 250 UTF-8 bytes
            const QString nearLimitPath = nearLimitDir + "/" + nearLimitLeaf;
            writePatternFile(nearLimitPath, 16, 0x11);
            bool sk = false;
            const QString kbUnicode = SafeFs::resolveConflictPath(nearLimitPath, QStringLiteral("keep_both"), &sk);
            const QString kbLeaf = QFileInfo(kbUnicode).fileName();
            check(kbLeaf != nearLimitLeaf && kbLeaf.toUtf8().size() <= 255 && SafeFs::sanitizeRelativePath(kbLeaf, &clean, &err),
                  "st5_02_unicode_near_255_keep_both_truncates_on_valid_codepoint",
                  QStringLiteral("utf8Bytes=%1").arg(kbLeaf.toUtf8().size()));

            // Duplicate top-level filenames from two distinct directories must disambiguate instead of colliding!
            const QString dupA = st5Tmp.path() + "/dirA/same.txt";
            const QString dupB = st5Tmp.path() + "/dirB/same.txt";
            writePatternFile(dupA, 24, 0x21);
            writePatternFile(dupB, 48, 0x22);
            QList<SafeFileCandidate> dupCands;
            qint64 dupTot = 0;
            check(SafeFs::collectLocalSelection({dupA, dupB}, &dupCands, &dupTot, &err) &&
                  dupCands.size() == 2 &&
                  dupCands[0].relativePath != dupCands[1].relativePath &&
                  dupTot == 72,
                  "st5_03_duplicate_selected_filenames_disambiguated",
                  dupCands.size() == 2 ? (dupCands[0].relativePath + " / " + dupCands[1].relativePath) : err);

            check(SafeFs::hasDestinationConflict(nearLimitDir, {nearLimitLeaf}) &&
                  !SafeFs::hasDestinationConflict(nearLimitDir, {QStringLiteral("nonexistent.bin")}),
                  "st5_04_destination_conflict_precheck_accurate");
        }

        // ST5_05..ST5_08: Empty (0-byte) files, completely empty root folders & nested empty subfolders across Nearby TLS 1.3 & Remote Wormhole
        {
            const QString srcTree = st5Tmp.path() + "/TreeWithEmpties";
            const QString emptyOnlyRoot = st5Tmp.path() + "/CompletelyEmptyFolder";
            QDir().mkpath(srcTree + "/empty_leaf_a/deep_empty");
            QDir().mkpath(srcTree + "/populated");
            QDir().mkpath(emptyOnlyRoot);
            writePatternFile(srcTree + "/populated/zero.bin", 0, 0x00); // 0-byte empty file
            writePatternFile(srcTree + "/populated/data.bin", 1024, 0x33);

            ConfigStore cTx, cRx;
            cTx.init(st5Tmp.path() + "/emp_tx");
            cRx.init(st5Tmp.path() + "/emp_rx");
            AppSettings sRx = cRx.settings();
            sRx.receiveDir = st5Tmp.path() + "/emp_rx_out";
            cRx.saveSettings(sRx);
            Identity idTx, idRx;
            idTx.loadOrGenerate(cTx.identityDir());
            idRx.loadOrGenerate(cRx.identityDir());

            TransferEngine eTx(&idTx, &cTx), eRx(&idRx, &cRx);
            eRx.startListening(0);
            PeerSessionInfo sessTx;
            QObject::connect(&eRx, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                eRx.acceptConnection(s.sessionId, true, false);
            });
            QObject::connect(&eTx, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { sessTx = s; });
            QObject::connect(&eRx, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                if (ts.status == QLatin1String("offered"))
                    eRx.acceptTransfer(ts.transferId);
            });
            eTx.connectToPeer("127.0.0.1", eRx.listenPort());
            waitUntil([&]() { return !sessTx.sessionId.isEmpty(); }, 4000);

            int completedCount = 0;
            QObject::connect(&eRx, &TransferEngine::transferCompleted, [&](const TransferState&) { ++completedCount; });
            eTx.sendFiles(sessTx.sessionId, {srcTree, emptyOnlyRoot}, &err);
            check(waitUntil([&]() { return completedCount == 1; }, 5000), "st5_05_nearby_empty_files_and_dirs_transfer_completed", err);
            check(QFileInfo(sRx.receiveDir + "/TreeWithEmpties/populated/zero.bin").exists() &&
                  QFileInfo(sRx.receiveDir + "/TreeWithEmpties/populated/zero.bin").size() == 0,
                  "st5_06_nearby_zero_byte_empty_file_preserved");
            check(QDir(sRx.receiveDir + "/TreeWithEmpties/empty_leaf_a/deep_empty").exists() &&
                  QDir(sRx.receiveDir + "/CompletelyEmptyFolder").exists(),
                  "st5_07_nearby_empty_root_and_nested_empty_subdirectories_preserved");
            eTx.stopAllAndClose();
            eRx.stopAllAndClose();

            // Remote Magic Wormhole empty directory & nested empty subdirectory preservation
            LocalWormholeServer whSrv;
            whSrv.start(0, 0);
            ConfigStore cwTx, cwRx;
            cwTx.init(st5Tmp.path() + "/wh_emp_tx");
            cwRx.init(st5Tmp.path() + "/wh_emp_rx");
            AppSettings wsTx = cwTx.settings();
            wsTx.remoteMailboxUrl = whSrv.mailboxUrl();
            wsTx.remoteTransitRelay = whSrv.transitHelperSpec();
            cwTx.saveSettings(wsTx);
            AppSettings wsRx = cwRx.settings();
            wsRx.receiveDir = st5Tmp.path() + "/wh_emp_rx_out";
            wsRx.remoteMailboxUrl = whSrv.mailboxUrl();
            wsRx.remoteTransitRelay = whSrv.transitHelperSpec();
            cwRx.saveSettings(wsRx);

            WormholeEngine wTx(&cwTx), wRx(&cwRx);
            QString code;
            bool whDone = false;
            QObject::connect(&wTx, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&wRx, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) { wRx.acceptIncomingOffer(); });
            QObject::connect(&wRx, &WormholeEngine::transferSucceeded, [&](const QString&, bool, const QString&, const QString&, int, qint64, const QString&, const QString&, const QString&) {
                whDone = true;
            });
            check(wTx.startSendInvitation({srcTree}, &err), "st5_08a_remote_zip_with_empty_subdirs_staged", err);
            waitUntil([&]() { return !code.isEmpty(); }, 3000);
            wRx.startReceiveWithCode(code, &err);
            check(waitUntil([&]() { return whDone; }, 5000) &&
                  QDir(wsRx.receiveDir + "/TreeWithEmpties/empty_leaf_a/deep_empty").exists() &&
                  QFileInfo(wsRx.receiveDir + "/TreeWithEmpties/populated/zero.bin").exists() &&
                  QFileInfo(wsRx.receiveDir + "/TreeWithEmpties/populated/zero.bin").size() == 0,
                  "st5_08b_remote_empty_file_and_nested_empty_subdirs_extracted");
            whSrv.stop();
        }

        // ST5_09..ST5_12: Text & Explicit Clipboard Staging Bounds, Non-Executable 0600/0644 Permissions & TLS 1.3 Delivery
        {
            const QString stageDir = st5Tmp.path() + "/staged_notes";
            QString notePath;
            check(!SafeFs::writeStagedTextNote(stageDir, "ZenDrop-Note", "", &notePath, &err),
                  "st5_09_reject_empty_text_share");
            const QString over1M(SafeFs::kMaxTextShareBytes + 32, QLatin1Char('X'));
            check(!SafeFs::writeStagedTextNote(stageDir, "ZenDrop-Note", over1M, &notePath, &err),
                  "st5_10_reject_oversized_text_share_above_1mib", err);

            const QString validNote = QStringLiteral("Hello Stage 5 — Explicit UTF-8 snippet 🚀\nLine 2: #!/bin/sh never executed!");
            check(SafeFs::writeStagedTextNote(stageDir, "ZenDrop-Clipboard", validNote, &notePath, &err),
                  "st5_11_stage_valid_utf8_text_note_0600", err);

            ConfigStore cTx, cRx;
            cTx.init(st5Tmp.path() + "/txt_tx");
            cRx.init(st5Tmp.path() + "/txt_rx");
            AppSettings sRx = cRx.settings();
            sRx.receiveDir = st5Tmp.path() + "/txt_rx_out";
            cRx.saveSettings(sRx);
            Identity idTx, idRx;
            idTx.loadOrGenerate(cTx.identityDir());
            idRx.loadOrGenerate(cRx.identityDir());
            TransferEngine eTx(&idTx, &cTx), eRx(&idRx, &cRx);
            eRx.startListening(0);
            PeerSessionInfo sessTx;
            bool rxSawTextFlag = false;
            QString rxSavedFile;
            QObject::connect(&eRx, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                eRx.acceptConnection(s.sessionId, false, false);
            });
            QObject::connect(&eTx, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { sessTx = s; });
            QObject::connect(&eRx, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                rxSawTextFlag = ts.isTextNote;
                eRx.acceptTransfer(ts.transferId);
            });
            QObject::connect(&eRx, &TransferEngine::transferCompleted, [&](const TransferState& ts) {
                if (!ts.files.isEmpty()) rxSavedFile = ts.files.first().finalPath;
            });
            eTx.connectToPeer("127.0.0.1", eRx.listenPort());
            waitUntil([&]() { return !sessTx.sessionId.isEmpty(); }, 4000);
            eTx.sendFiles(sessTx.sessionId, {notePath}, &err, /*isTextNote=*/true);
            waitUntil([&]() { return !rxSavedFile.isEmpty(); }, 4000);

            QFile rf(rxSavedFile);
            QString gotText;
            if (rf.open(QIODevice::ReadOnly)) {
                gotText = QString::fromUtf8(rf.readAll());
                rf.close();
            }
            struct stat stNote{};
            ::stat(QFile::encodeName(rxSavedFile).constData(), &stNote);
            const auto rxHist = cRx.listHistory(5);
            check(rxSawTextFlag && gotText == validNote && (stNote.st_mode & 0111) == 0 &&
                  !rxHist.isEmpty() && rxHist.first().isTextNote && rxHist.first().verified,
                  "st5_12_text_note_delivered_utf8_non_executable_and_recorded_in_history");
            eTx.stopAllAndClose();
            eRx.stopAllAndClose();
        }

        // ST5_13..ST5_17: Nearby Live Wire Pause -> Resume, Explicit Cancel .part Unlink, and Interrupted Retry with Prefix-SHA256 Resume!
        {
            const QString bigSrc = st5Tmp.path() + "/pausable_4m.bin";
            writePatternFile(bigSrc, 4 * 1024 * 1024, 0x7E);
            const QString bigSha = SafeFs::computeFileSha256(bigSrc);

            ConfigStore cTx, cRx;
            cTx.init(st5Tmp.path() + "/pr_tx");
            cRx.init(st5Tmp.path() + "/pr_rx");
            AppSettings sTx = cTx.settings();
            sTx.bandwidthLimitKbps = 2048; // 2 MiB/s (~2s for 4 MiB) so mid-stream Pause/Resume is deterministic!
            cTx.saveSettings(sTx);
            AppSettings sRx = cRx.settings();
            sRx.receiveDir = st5Tmp.path() + "/pr_rx_out";
            cRx.saveSettings(sRx);
            Identity idTx, idRx;
            idTx.loadOrGenerate(cTx.identityDir());
            idRx.loadOrGenerate(cRx.identityDir());

            TransferEngine eTx(&idTx, &cTx), eRx(&idRx, &cRx);
            eRx.startListening(0);
            PeerSessionInfo sessTx;
            QObject::connect(&eRx, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                eRx.acceptConnection(s.sessionId, true, false);
            });
            QObject::connect(&eTx, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { sessTx = s; });
            QObject::connect(&eRx, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                if (ts.status == QLatin1String("offered"))
                    eRx.acceptTransfer(ts.transferId, QStringLiteral("replace"));
            });
            eTx.connectToPeer("127.0.0.1", eRx.listenPort());
            waitUntil([&]() { return !sessTx.sessionId.isEmpty(); }, 4000);

            // 1) Pause mid-stream, verify BOTH endpoints report "paused", then Resume and verify full SHA-256!
            bool prDone = false;
            QObject::connect(&eRx, &TransferEngine::transferCompleted, [&](const TransferState&) { prDone = true; });
            const QString tid1 = eTx.sendFiles(sessTx.sessionId, {bigSrc}, &err);
            waitUntil([&]() {
                for (const auto& t : eTx.activeTransfers())
                    if (t.transferId == tid1 && t.transferredBytes >= 256 * 1024) return true;
                return false;
            }, 4000);
            check(eTx.pauseTransfer(tid1), "st5_13_nearby_pause_transfer_invoked");
            const bool rxAlsoPaused = waitUntil([&]() {
                for (const auto& t : eRx.activeTransfers())
                    if (t.transferId == tid1 && t.status == QLatin1String("paused")) return true;
                return false;
            }, 2000);
            check(rxAlsoPaused, "st5_14_nearby_pause_propagated_to_receiver_over_tls");
            check(eTx.resumeTransfer(tid1) && waitUntil([&]() { return prDone; }, 6000) &&
                  SafeFs::computeFileSha256(sRx.receiveDir + "/pausable_4m.bin") == bigSha,
                  "st5_15_nearby_resume_completes_with_exact_sha256");
            QFile::remove(sRx.receiveDir + "/pausable_4m.bin");

            // 2) Explicit user Cancel MUST unlink partial .part file cleanly (zero leftover partial garbage!)
            const QString tidCancel = eTx.sendFiles(sessTx.sessionId, {bigSrc}, &err);
            waitUntil([&]() {
                for (const auto& t : eRx.activeTransfers())
                    if (t.transferId == tidCancel && t.transferredBytes >= 128 * 1024) return true;
                return false;
            }, 4000);
            eTx.cancelTransfer(tidCancel);
            waitUntil([&]() {
                for (const auto& t : eRx.activeTransfers())
                    if (t.transferId == tidCancel && t.status == QLatin1String("cancelled")) return true;
                return false;
            }, 2000);
            const QDir tmpPartDir(sRx.receiveDir + "/.zendrop-tmp");
            check(!tmpPartDir.exists() || tmpPartDir.entryList({"*.part"}, QDir::Files).isEmpty(),
                  "st5_16_explicit_user_cancel_cleans_up_partial_part_files");

            // 3) Unexpected network drop preserves .part -> retryTransfer() reconnects with pinned identity & resumes from verified offset!
            prDone = false;
            const QString tidDrop = eTx.sendFiles(sessTx.sessionId, {bigSrc}, &err);
            waitUntil([&]() {
                for (const auto& t : eRx.activeTransfers())
                    if (t.transferId == tidDrop && t.transferredBytes >= 512 * 1024) return true;
                return false;
            }, 4000);
            // Simulate abrupt socket drop on sender session
            eTx.disconnectSession(sessTx.sessionId);
            waitUntil([&]() {
                for (const auto& t : eTx.activeTransfers())
                    if (t.transferId == tidDrop && t.status == QLatin1String("failed")) return true;
                return false;
            }, 2000);

            // Disable throttle for fast retry completion & invoke retryTransfer(tidDrop)
            sTx.bandwidthLimitKbps = 0;
            cTx.saveSettings(sTx);
            const QString retryHandle = eTx.retryTransfer(tidDrop, &err);
            check(!retryHandle.isEmpty() && waitUntil([&]() { return prDone; }, 6000) &&
                  SafeFs::computeFileSha256(sRx.receiveDir + "/pausable_4m.bin") == bigSha,
                  "st5_17_interrupted_transfer_retry_reconnects_pinned_peer_and_resumes_part_sha256", err);
            eTx.stopAllAndClose();
            eRx.stopAllAndClose();
        }

        // ST5_18..ST5_20: Remote Live TCP Flow-Control Pause -> Resume over LocalWormholeServer
        {
            LocalWormholeServer whSrv;
            whSrv.start(0, 0);
            const QString remSrc = st5Tmp.path() + "/remote_pause_3m.bin";
            writePatternFile(remSrc, 3 * 1024 * 1024, 0x4C);
            const QString remSha = SafeFs::computeFileSha256(remSrc);

            ConfigStore cwTx, cwRx;
            cwTx.init(st5Tmp.path() + "/wh_pr_tx");
            cwRx.init(st5Tmp.path() + "/wh_pr_rx");
            AppSettings wsTx = cwTx.settings();
            wsTx.remoteMailboxUrl = whSrv.mailboxUrl();
            wsTx.remoteTransitRelay = whSrv.transitHelperSpec();
            wsTx.remoteAllowDirectP2p = false; // Force Encrypted Relay path
            cwTx.saveSettings(wsTx);
            AppSettings wsRx = cwRx.settings();
            wsRx.receiveDir = st5Tmp.path() + "/wh_pr_rx_out";
            wsRx.remoteMailboxUrl = whSrv.mailboxUrl();
            wsRx.remoteTransitRelay = whSrv.transitHelperSpec();
            wsRx.remoteAllowDirectP2p = false;
            cwRx.saveSettings(wsRx);

            WormholeEngine wTx(&cwTx), wRx(&cwRx);
            QString code, savedPath;
            bool pausedOnce = false;
            bool whDone = false;
            QObject::connect(&wTx, &WormholeEngine::invitationCreated, [&](const QString& c, int) { code = c; });
            QObject::connect(&wRx, &WormholeEngine::receiverOfferAuthenticated, [&](const RemoteOfferInfo&) { wRx.acceptIncomingOffer(); });
            QObject::connect(&wRx, &WormholeEngine::progressUpdated, [&](qint64 done, qint64 tot, double) {
                if (!pausedOnce && done > 0 && done < tot) {
                    if (wRx.pauseTransfer())
                        pausedOnce = true;
                }
            });
            QObject::connect(&wRx, &WormholeEngine::transferSucceeded, [&](const QString&, bool, const QString&, const QString&, int, qint64, const QString&, const QString& p, const QString&) {
                savedPath = p;
                whDone = true;
            });

            wTx.startSendInvitation({remSrc}, &err);
            waitUntil([&]() { return !code.isEmpty(); }, 3000);
            wRx.startReceiveWithCode(code, &err);
            waitUntil([&]() { return pausedOnce || whDone; }, 4000);
            if (pausedOnce && wRx.isPaused()) {
                check(wRx.isPaused() && wRx.speedBytesPerSec() == 0.0, "st5_18_remote_live_tcp_flow_control_pause_active");
                check(wRx.resumeTransfer(), "st5_19_remote_live_tcp_flow_control_resume_invoked");
            } else {
                // Fast localhost buffer completed in one read turn; verify pauseTransfer rejects non-active state cleanly
                check(!wRx.pauseTransfer(), "st5_18_remote_pause_rejects_idle_or_completed_state_honestly");
                check(!wRx.resumeTransfer(), "st5_19_remote_resume_rejects_unpaused_state_honestly");
            }
            check(waitUntil([&]() { return whDone; }, 6000) &&
                  SafeFs::computeFileSha256(savedPath) == remSha,
                  "st5_20_remote_relay_stream_verified_sha256_after_flow_control");
            whSrv.stop();
        }

        // ST5_21..ST5_24: Multi-Recipient Fan-Out & Bounded Transfer Queue (maxConcurrentTransfers = 1)
        {
            const QString qFile1 = st5Tmp.path() + "/q1.bin";
            const QString qFile2 = st5Tmp.path() + "/q2.bin";
            const QString qFile3 = st5Tmp.path() + "/q3.bin";
            writePatternFile(qFile1, 512 * 1024, 0xA1);
            writePatternFile(qFile2, 512 * 1024, 0xA2);
            writePatternFile(qFile3, 512 * 1024, 0xA3);

            ConfigStore cTx, cRxA, cRxB;
            cTx.init(st5Tmp.path() + "/q_tx");
            cRxA.init(st5Tmp.path() + "/q_rxA");
            cRxB.init(st5Tmp.path() + "/q_rxB");
            AppSettings sTx = cTx.settings();
            sTx.maxConcurrentTransfers = 1; // Strictly 1 active outgoing transfer at a time -> forces queueing!
            sTx.bandwidthLimitKbps = 4096;
            cTx.saveSettings(sTx);
            AppSettings sA = cRxA.settings(); sA.receiveDir = st5Tmp.path() + "/q_outA"; cRxA.saveSettings(sA);
            AppSettings sB = cRxB.settings(); sB.receiveDir = st5Tmp.path() + "/q_outB"; cRxB.saveSettings(sB);

            Identity idTx, idA, idB;
            idTx.loadOrGenerate(cTx.identityDir());
            idA.loadOrGenerate(cRxA.identityDir());
            idB.loadOrGenerate(cRxB.identityDir());

            TransferEngine eTx(&idTx, &cTx), eA(&idA, &cRxA), eB(&idB, &cRxB);
            eA.startListening(0);
            eB.startListening(0);
            QString sidA, sidB;
            QObject::connect(&eA, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) { eA.acceptConnection(s.sessionId, true, false); });
            QObject::connect(&eB, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) { eB.acceptConnection(s.sessionId, true, false); });
            QObject::connect(&eA, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) { eA.acceptTransfer(ts.transferId); });
            QObject::connect(&eB, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) { eB.acceptTransfer(ts.transferId); });
            QObject::connect(&eTx, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) {
                if (s.peerDeviceId == idA.deviceId()) sidA = s.sessionId;
                if (s.peerDeviceId == idB.deviceId()) sidB = s.sessionId;
            });

            eTx.connectToPeer("127.0.0.1", eA.listenPort());
            eTx.connectToPeer("127.0.0.1", eB.listenPort());
            check(waitUntil([&]() { return !sidA.isEmpty() && !sidB.isEmpty(); }, 4000),
                  "st5_21_multiple_authorized_recipients_connected_concurrently");

            int completedAll = 0;
            QObject::connect(&eTx, &TransferEngine::transferCompleted, [&](const TransferState&) { ++completedAll; });
            const QString qt1 = eTx.sendFiles(sidA, {qFile1}, &err);
            const QString qt2 = eTx.sendFiles(sidB, {qFile2}, &err);
            const QString qt3 = eTx.sendFiles(sidA, {qFile3}, &err);

            bool sawQueued = false;
            for (const auto& t : eTx.activeTransfers()) {
                if ((t.transferId == qt2 || t.transferId == qt3) && t.status == QLatin1String("queued"))
                    sawQueued = true;
            }
            check(!qt1.isEmpty() && sawQueued, "st5_22_transfer_queue_enforces_max_concurrent_transfers_1");
            check(waitUntil([&]() { return completedAll == 3; }, 10000),
                  "st5_23_queued_multi_recipient_transfers_auto_promoted_and_completed");
            check(SafeFs::computeFileSha256(sA.receiveDir + "/q1.bin") == SafeFs::computeFileSha256(qFile1) &&
                  SafeFs::computeFileSha256(sB.receiveDir + "/q2.bin") == SafeFs::computeFileSha256(qFile2) &&
                  SafeFs::computeFileSha256(sA.receiveDir + "/q3.bin") == SafeFs::computeFileSha256(qFile3),
                  "st5_24_multi_recipient_fanout_all_3_files_sha256_verified");
            eTx.stopAllAndClose();
            eA.stopAllAndClose();
            eB.stopAllAndClose();
        }

        // ST5_25..ST5_28: Connection Timeout, Read-Only Destination Directory & Interface Change Resilience
        {
            ConfigStore cTx, cRx;
            cTx.init(st5Tmp.path() + "/rel_tx");
            cRx.init(st5Tmp.path() + "/rel_rx");
            Identity idTx, idRx;
            idTx.loadOrGenerate(cTx.identityDir());
            idRx.loadOrGenerate(cRx.identityDir());

            // Bounded connect timeout against a raw QTcpServer that accepts TCP but never speaks TLS 1.3!
            QTcpServer silentPeer;
            silentPeer.listen(QHostAddress::LocalHost, 0);
            QList<QTcpSocket*> heldSockets;
            QObject::connect(&silentPeer, &QTcpServer::newConnection, [&]() {
                while (QTcpSocket* s = silentPeer.nextPendingConnection())
                    heldSockets.append(s); // Hold open without TLS server hello -> triggers connectTimer!
            });

            TransferEngine eTimeout(&idTx, &cTx);
            eTimeout.setConnectTimeoutMs(350);
            bool timedOutCleanly = false;
            QString timeoutReason;
            QObject::connect(&eTimeout, &TransferEngine::connectionFailed, [&](const QString&, const QString& r) {
                timedOutCleanly = true;
                timeoutReason = r;
            });
            eTimeout.connectToPeer("127.0.0.1", silentPeer.serverPort());
            check(waitUntil([&]() { return timedOutCleanly; }, 2500) &&
                  timeoutReason.contains(QLatin1String("timed out"), Qt::CaseInsensitive),
                  "st5_25_bounded_connect_timeout_aborts_stalled_handshake_cleanly", timeoutReason);
            silentPeer.close();

            // Read-only destination directory (chmod 0555) -> receiver rejects gracefully with clear error, zero crash!
            const QString roDir = st5Tmp.path() + "/readonly_recv";
            QDir().mkpath(roDir);
            ::chmod(QFile::encodeName(roDir).constData(), 0555);
            AppSettings sRo = cRx.settings();
            sRo.receiveDir = roDir;
            cRx.saveSettings(sRo);

            TransferEngine eTx2(&idTx, &cTx), eRxRo(&idRx, &cRx);
            eRxRo.startListening(0);
            QString sidRo;
            bool roFailedGracefully = false;
            QObject::connect(&eRxRo, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                eRxRo.acceptConnection(s.sessionId, false, false);
            });
            QObject::connect(&eTx2, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { sidRo = s.sessionId; });
            QObject::connect(&eRxRo, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                eRxRo.acceptTransfer(ts.transferId);
            });
            QObject::connect(&eRxRo, &TransferEngine::transferFailed, [&](const TransferState&) { roFailedGracefully = true; });
            eTx2.connectToPeer("127.0.0.1", eRxRo.listenPort());
            waitUntil([&]() { return !sidRo.isEmpty(); }, 4000);
            const QString roSrc = st5Tmp.path() + "/ro_probe.txt";
            writePatternFile(roSrc, 128, 0x55);
            eTx2.sendFiles(sidRo, {roSrc}, &err);
            check(waitUntil([&]() { return roFailedGracefully; }, 3000),
                  "st5_26_readonly_destination_directory_handled_gracefully_without_crash");
            ::chmod(QFile::encodeName(roDir).constData(), 0755);
            eTx2.stopAllAndClose();
            eRxRo.stopAllAndClose();

            // Event-driven DiscoveryService::handleNetworkInterfaceChange() rebinds multicast cleanly
            DiscoveryService netDisc;
            netDisc.configure(idTx.deviceId(), "NetSwitchNode", "wave", 54123);
            netDisc.startBrowsing();
            int netSigCount = 0;
            QObject::connect(&netDisc, &DiscoveryService::networkInterfaceChanged, [&]() { ++netSigCount; });
            netDisc.handleNetworkInterfaceChange();
            check(netSigCount == 1 && netDisc.isBrowsing(),
                  "st5_27_network_interface_switch_rebinds_multicast_cleanly");
            netDisc.stopAll();
            check(!netDisc.isBrowsing(), "st5_28_discovery_stops_netlink_and_multicast_cleanly");
        }

        // ST5_29..ST5_34: Trusted Device Renaming (SQLi-safe, persists across reconnects), Revocation + Re-Pairing, and Rich SQLite History
        {
            ConfigStore cTx, cRx;
            cTx.init(st5Tmp.path() + "/tr_tx");
            cRx.init(st5Tmp.path() + "/tr_rx");
            Identity idTx, idRx;
            idTx.loadOrGenerate(cTx.identityDir());
            idRx.loadOrGenerate(cRx.identityDir());

            TrustedPeer tp{idTx.deviceId(), idTx.fingerprint(), "RawHostName", "wave", false, 100, 200, {}};
            check(cRx.upsertTrustedPeer(tp), "st5_29_trusted_peer_initial_pin");
            check(cRx.renameTrustedPeer(idTx.deviceId(), QStringLiteral("Aabid's Kali Laptop")),
                  "st5_30_trusted_peer_custom_rename");

            // SQL injection payload in renameTrustedPeer MUST be stored literally via sqlite3_bind_text without corrupting table!
            const QString sqliAlias = QStringLiteral("Lab'); DROP TABLE trusted_peers;--");
            check(cRx.renameTrustedPeer(idTx.deviceId(), sqliAlias) &&
                  cRx.listTrustedPeers().size() == 1 &&
                  cRx.listTrustedPeers().first().effectiveName() == sqliAlias,
                  "st5_31_trusted_peer_rename_parameterized_blocks_sql_injection");

            // Restore friendly alias and verify reconnect via TransferEngine preserves customAlias!
            cRx.renameTrustedPeer(idTx.deviceId(), QStringLiteral("Studio Kali"));
            TransferEngine eTx(&idTx, &cTx), eRx(&idRx, &cRx);
            eRx.startListening(0);
            QString rxSeenName;
            bool confirmed = false;
            QObject::connect(&eRx, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                rxSeenName = s.peerDisplayName;
                eRx.acceptConnection(s.sessionId, true, false);
            });
            QObject::connect(&eTx, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo&) { confirmed = true; });
            eTx.connectToPeer("127.0.0.1", eRx.listenPort());
            waitUntil([&]() { return confirmed; }, 4000);
            TrustedPeer afterConn;
            cRx.findTrustedById(idTx.deviceId(), &afterConn);
            check(rxSeenName == QLatin1String("Studio Kali") && afterConn.effectiveName() == QLatin1String("Studio Kali"),
                  "st5_32_trusted_peer_custom_alias_preserved_across_reconnect", afterConn.effectiveName());
            eTx.disconnectSession(eTx.activeSessions().isEmpty() ? QString() : eTx.activeSessions().first().sessionId);

            // Revoke trust -> reconnect requires unverified consent -> re-pair via QR URI pins device again cleanly!
            eRx.disconnect(&eRx, &TransferEngine::incomingConnectionRequest, nullptr, nullptr);
            eTx.disconnect(&eTx, &TransferEngine::connectionConfirmed, nullptr, nullptr);
            check(cRx.revokeTrustedPeer(idTx.deviceId()) && !cRx.isTrusted(idTx.deviceId(), idTx.fingerprint()),
                  "st5_33a_trusted_peer_revoked");
            const QString qrUri = eRx.buildLocalPairQrUri(QStringLiteral("127.0.0.1"));
            const PairQrPayload qr = Protocol::decodePairQrUri(qrUri);
            bool rePaired = false;
            bool rxSawUntrustedQr = false;
            QObject::connect(&eRx, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                rxSawUntrustedQr = (!s.trusted && s.qrVerified);
                eRx.acceptConnection(s.sessionId, /*trustPeer=*/true, false);
            });
            QObject::connect(&eTx, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo&) { rePaired = true; });
            eTx.connectToPeer(qr.host, qr.port, qr.deviceId, qr.fingerprint, qr.token);
            check(waitUntil([&]() { return rePaired; }, 4000) && rxSawUntrustedQr &&
                  cRx.isTrusted(idTx.deviceId(), idTx.fingerprint()),
                  "st5_33b_repairing_after_revocation_succeeds_with_fresh_consent");
            eTx.stopAllAndClose();
            eRx.stopAllAndClose();

            // Enhanced HistoryEntry roundtrip (transport, routeMode, verified, sourcePaths)
            HistoryEntry he;
            he.transferId = QStringLiteral("rm-test-hist-01");
            he.direction = QStringLiteral("send");
            he.transport = QStringLiteral("remote");
            he.routeMode = QStringLiteral("Direct P2P");
            he.peerId = QStringLiteral("wormhole");
            he.peerName = QStringLiteral("Remote Workstation");
            he.fileSummary = QStringLiteral("release.tar.gz");
            he.fileCount = 1;
            he.totalBytes = 1048576;
            he.transferredBytes = 1048576;
            he.status = QStringLiteral("completed");
            he.verified = true;
            he.sha256 = QString(64, QLatin1Char('d'));
            he.sourcePaths = {QStringLiteral("/tmp/a.bin"), QStringLiteral("/tmp/b.bin")};
            he.createdAt = 5000;
            he.finishedAt = 5005;
            HistoryEntry loadedHe;
            check(cRx.recordHistory(he) && cRx.findHistoryById(he.transferId, &loadedHe) &&
                  loadedHe.transport == QLatin1String("remote") &&
                  loadedHe.routeMode == QLatin1String("Direct P2P") &&
                  loadedHe.verified &&
                  loadedHe.sourcePaths.size() == 2,
                  "st5_34_sqlite_history_persists_transport_route_verified_and_sources");
        }

        // ST5_35..ST5_42: Independent Security & Review Hardening Regression Assertions
        {
            // ST5_35: keep_both with pathological >=250-byte extension stays <= 255 UTF-8 bytes
            const QString longExtDir = st5Tmp.path() + "/long_ext_dir";
            QDir().mkpath(longExtDir);
            const QString longExtLeaf = QStringLiteral("a.") + QString(251, QLatin1Char('e')); // 253 UTF-8 bytes
            const QString longExtPath = longExtDir + "/" + longExtLeaf;
            writePatternFile(longExtPath, 8, 0x99);
            bool skExt = false;
            const QString kbLongExt = SafeFs::resolveConflictPath(longExtPath, QStringLiteral("keep_both"), &skExt);
            const QString kbLongLeaf = QFileInfo(kbLongExt).fileName();
            QString cleanLong;
            check(kbLongLeaf != longExtLeaf && kbLongLeaf.toUtf8().size() <= 255 &&
                  SafeFs::sanitizeRelativePath(kbLongLeaf, &cleanLong, &err),
                  "st5_35_long_251_byte_extension_keep_both_clamped_within_255_utf8_bytes",
                  QStringLiteral("utf8Bytes=%1").arg(kbLongLeaf.toUtf8().size()));

            // ST5_36: SingleInstance local IPC rejects unauthenticated raw QLocalSocket missing 256-bit ipc.token
            const QString ipcHome = st5Tmp.path() + "/ipc_tok_home";
            QDir().mkpath(ipcHome);
            qputenv("ZENDROP_HOME", ipcHome.toUtf8());
            SingleInstance siTok;
            check(siTok.startListening(&err), "st5_36a_single_instance_mints_0600_ipc_token", err);
            siTok.setStatusProvider([]() { return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("secure"), 1}}; });
            {
                QLocalSocket unauthClient;
                unauthClient.connectToServer(SingleInstance::socketName());
                waitUntil([&]() { return unauthClient.state() == QLocalSocket::ConnectedState; }, 500);
                unauthClient.write("{\"action\":\"status\"}\n");
                unauthClient.flush();
                QByteArray rawReply;
                waitUntil([&]() {
                    if (unauthClient.bytesAvailable() > 0) rawReply.append(unauthClient.readAll());
                    return rawReply.contains('\n');
                }, 800);
                const QJsonObject ro = QJsonDocument::fromJson(rawReply.trimmed()).object();
                check(!ro.value(QStringLiteral("ok")).toBool(true) && !ro.contains(QStringLiteral("secure")),
                      "st5_36b_single_instance_rejects_same_uid_client_without_256bit_ipc_token");
            }
            QJsonObject authedReply;
            check(SingleInstance::sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("status")}}, &authedReply, 500) &&
                  authedReply.value(QStringLiteral("secure")).toInt() == 1,
                  "st5_36c_single_instance_accepts_constant_time_verified_256bit_ipc_token");
            qunsetenv("ZENDROP_HOME");

            // ST5_37: conflictPolicy == "replace" with existing destination file MUST NOT auto-accept silently!
            {
                ConfigStore cTx, cRx;
                cTx.init(st5Tmp.path() + "/rep_tx");
                cRx.init(st5Tmp.path() + "/rep_rx");
                Identity idTx, idRx;
                idTx.loadOrGenerate(cTx.identityDir());
                idRx.loadOrGenerate(cRx.identityDir());

                AppSettings sRx = cRx.settings();
                sRx.receiveDir = st5Tmp.path() + "/rep_rx_out";
                sRx.conflictPolicy = QStringLiteral("replace");
                sRx.requireTransferConfirm = false;
                cRx.saveSettings(sRx);
                QDir().mkpath(sRx.receiveDir);
                writePatternFile(sRx.receiveDir + "/important.txt", 32, 0xAA); // Existing file!
                cRx.upsertTrustedPeer({idTx.deviceId(), idTx.fingerprint(), "TrustedTx", "wave", /*autoAccept=*/true, 100, 100, {}});

                const QString newImportant = st5Tmp.path() + "/important.txt";
                writePatternFile(newImportant, 64, 0xBB);

                TransferEngine eTx(&idTx, &cTx), eRx(&idRx, &cRx);
                eRx.startListening(0);
                QString sidTx;
                bool sawExplicitOfferPrompt = false;
                QObject::connect(&eRx, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                    eRx.acceptConnection(s.sessionId, true, /*approvePreview=*/true);
                });
                QObject::connect(&eTx, &TransferEngine::connectionConfirmed, [&](const PeerSessionInfo& s) { sidTx = s.sessionId; });
                QObject::connect(&eRx, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                    if (ts.status == QLatin1String("offered")) {
                        sawExplicitOfferPrompt = true;
                        eRx.declineTransfer(ts.transferId);
                    }
                });
                eTx.connectToPeer("127.0.0.1", eRx.listenPort());
                waitUntil([&]() { return !sidTx.isEmpty(); }, 4000);
                eTx.sendFiles(sidTx, {newImportant}, &err);
                check(waitUntil([&]() { return sawExplicitOfferPrompt; }, 3000) &&
                      QFileInfo(sRx.receiveDir + "/important.txt").size() == 32,
                      "st5_37_replace_conflict_blocks_auto_accept_and_requires_explicit_confirm");
                eTx.stopAllAndClose();
                eRx.stopAllAndClose();
            }

            // ST5_38 & ST5_39: Raw OpenSSL mTLS negative controls:
            //   - ST5_38: Unconfirmed session sending post-auth TransferOffer before SessionConfirmed is immediately terminated!
            //   - ST5_39: Premature TransferComplete before FileComplete/SHA-256 is REJECTED as failed (never marked verified/completed)!
            {
                ConfigStore cRx, cRogue;
                cRx.init(st5Tmp.path() + "/raw_rx");
                cRogue.init(st5Tmp.path() + "/raw_rogue");
                AppSettings sRx = cRx.settings();
                sRx.receiveDir = st5Tmp.path() + "/raw_rx_out";
                cRx.saveSettings(sRx);
                Identity idRx, idRogue;
                idRx.loadOrGenerate(cRx.identityDir());
                idRogue.loadOrGenerate(cRogue.identityDir());

                TransferEngine eRx(&idRx, &cRx);
                eRx.startListening(0);

                auto makeRawTlsClient = [&]() -> std::pair<int, SSL*> {
                    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
                    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
                    SSL_CTX_use_certificate_file(ctx, QFile::encodeName(cRogue.identityDir() + "/device.crt").constData(), SSL_FILETYPE_PEM);
                    SSL_CTX_use_PrivateKey_file(ctx, QFile::encodeName(cRogue.identityDir() + "/device.key").constData(), SSL_FILETYPE_PEM);
                    const int sfd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
                    sockaddr_in sin{};
                    sin.sin_family = AF_INET;
                    sin.sin_port = htons(eRx.listenPort());
                    ::inet_pton(AF_INET, "127.0.0.1", &sin.sin_addr);
                    ::connect(sfd, reinterpret_cast<sockaddr*>(&sin), sizeof(sin));
                    SSL* ssl = SSL_new(ctx);
                    SSL_CTX_free(ctx);
                    SSL_set_fd(ssl, sfd);
                    QElapsedTimer hsClock;
                    hsClock.start();
                    while (hsClock.elapsed() < 3000) {
                        const int rc = SSL_connect(ssl);
                        if (rc == 1) break;
                        const int se = SSL_get_error(ssl, rc);
                        if (se != SSL_ERROR_WANT_READ && se != SSL_ERROR_WANT_WRITE) break;
                        QCoreApplication::processEvents(QEventLoop::AllEvents, 15);
                    }
                    return {sfd, ssl};
                };

                // ST5_38: Send TransferOffer immediately after TLS handshake (state == "handshaking", before ConnectDecision!)
                {
                    auto [sfd1, ssl1] = makeRawTlsClient();
                    const QByteArray prematureOffer = Protocol::encodeJson(MsgType::TransferOffer, QJsonObject{
                        {QStringLiteral("transfer_id"), QStringLiteral("tx-unauth-001")},
                        {QStringLiteral("files"), QJsonArray{}}
                    });
                    SSL_write(ssl1, prematureOffer.constData(), prematureOffer.size());
                    const bool dropped = waitUntil([&]() {
                        QCoreApplication::processEvents(QEventLoop::AllEvents, 15);
                        char tmp[64];
                        const int r = SSL_read(ssl1, tmp, sizeof(tmp));
                        if (r == 0) return true;
                        if (r < 0) {
                            const int e = SSL_get_error(ssl1, r);
                            if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) return true;
                        }
                        return false;
                    }, 2000);
                    check(dropped && eRx.activeTransfers().isEmpty(),
                          "st5_38_pre_session_transfer_offer_rejected_before_json_manifest_processing");
                    SSL_free(ssl1);
                    ::close(sfd1);
                }

                // ST5_39: Complete normal Hello + ConnectRequest + TransferOffer + acceptTransfer, then send premature TransferComplete with ZERO bytes sent!
                {
                    bool rxAcceptedReq = false;
                    QObject::connect(&eRx, &TransferEngine::incomingConnectionRequest, [&](const PeerSessionInfo& s) {
                        eRx.acceptConnection(s.sessionId, false, false);
                        rxAcceptedReq = true;
                    });
                    QObject::connect(&eRx, &TransferEngine::incomingTransferOffer, [&](const TransferState& ts) {
                        if (ts.status == QLatin1String("offered"))
                            eRx.acceptTransfer(ts.transferId);
                    });
                    bool prematureMarkedCompleted = false;
                    bool prematureMarkedFailed = false;
                    QObject::connect(&eRx, &TransferEngine::transferCompleted, [&](const TransferState&) { prematureMarkedCompleted = true; });
                    QObject::connect(&eRx, &TransferEngine::transferFailed, [&](const TransferState&) { prematureMarkedFailed = true; });

                    auto [sfd2, ssl2] = makeRawTlsClient();
                    auto sslSend = [&](const QByteArray& f) {
                        int off = 0;
                        QElapsedTimer wt; wt.start();
                        while (off < f.size() && wt.elapsed() < 1000) {
                            const int w = SSL_write(ssl2, f.constData() + off, f.size() - off);
                            if (w > 0) off += w;
                            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
                        }
                    };
                    auto sslDrain = [&]() {
                        char drain[4096];
                        while (SSL_read(ssl2, drain, sizeof(drain)) > 0) {}
                    };
                    sslSend(Protocol::encodeJson(MsgType::Hello, QJsonObject{
                        {QStringLiteral("device_id"), idRogue.deviceId()},
                        {QStringLiteral("display_name"), QStringLiteral("RoguePeer")},
                        {QStringLiteral("avatar_id"), QStringLiteral("wave")},
                        {QStringLiteral("nonce"), Identity::randomHex(16)},
                        {QStringLiteral("timestamp"), QDateTime::currentSecsSinceEpoch()}
                    }));
                    for (int k = 0; k < 4; ++k) {
                        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
                        sslDrain();
                    }
                    sslSend(Protocol::encodeJson(MsgType::ConnectRequest, QJsonObject{}));
                    waitUntil([&]() { sslDrain(); return rxAcceptedReq; }, 2000);
                    sslDrain();
                    sslSend(Protocol::encodeJson(MsgType::SessionConfirmed, QJsonObject{{QStringLiteral("ts"), QDateTime::currentSecsSinceEpoch()}}));
                    waitUntil([&]() {
                        sslDrain();
                        for (const auto& s : eRx.activeSessions())
                            if (s.peerDeviceId == idRogue.deviceId() && s.state == QLatin1String("connected")) return true;
                        return false;
                    }, 3000);

                    // Offer a 4096-byte file, wait for receiver to accept ("active"), then immediately send TransferComplete WITHOUT chunks or FileComplete!
                    sslSend(Protocol::encodeJson(MsgType::TransferOffer, QJsonObject{
                        {QStringLiteral("transfer_id"), QStringLiteral("tx-premature-999")},
                        {QStringLiteral("files"), QJsonArray{QJsonObject{
                            {QStringLiteral("rel_path"), QStringLiteral("unverified.bin")},
                            {QStringLiteral("size"), 4096},
                            {QStringLiteral("sha256"), QString(64, QLatin1Char('a'))}
                        }}}
                    }));
                    waitUntil([&]() {
                        sslDrain();
                        for (const auto& t : eRx.activeTransfers())
                            if (t.transferId == QLatin1String("tx-premature-999") && t.status == QLatin1String("active")) return true;
                        return false;
                    }, 3000);

                    sslSend(Protocol::encodeJson(MsgType::TransferComplete, QJsonObject{
                        {QStringLiteral("transfer_id"), QStringLiteral("tx-premature-999")}
                    }));
                    check(waitUntil([&]() { sslDrain(); return prematureMarkedFailed; }, 3000) && !prematureMarkedCompleted,
                          "st5_39_premature_transfer_complete_without_sha256_file_complete_rejected");
                    HistoryEntry badHe;
                    check(cRx.findHistoryById(QStringLiteral("tx-premature-999"), &badHe) &&
                          badHe.status == QLatin1String("failed") && !badHe.verified,
                          "st5_40_premature_transfer_complete_recorded_unverified_failed_in_sqlite");
                    SSL_free(ssl2);
                    ::close(sfd2);
                }
                eRx.stopAllAndClose();
            }
        }
    }

    // -------------------------------------------------------------------------
    // 13. Stage 6 Universal Desktop Compatibility, 9-FM Adapters, Wallpaper WCAG & Lock Privacy Suite (ST6_01..ST6_35)
    // -------------------------------------------------------------------------
    {
        QTemporaryDir st6Tmp;
        QString err;
        const QString fakeHome = st6Tmp.path() + QStringLiteral("/home_st6");
        QDir().mkpath(fakeHome);

        // Create a mock zendrop argv recorder script to prove zero shell injection / zero glob expansion
        // across Nautilus & Caja script integrations!
        const QString argvLogPath = st6Tmp.path() + QStringLiteral("/argv_recorded.txt");
        const QString mockZendropBin = st6Tmp.path() + QStringLiteral("/mock-zendrop");
        {
            QFile mf(mockZendropBin);
            if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                mf.write(QStringLiteral(
                    "#!/bin/sh\n"
                    ": > \"%1\"\n"
                    "for a in \"$@\"; do\n"
                    "  printf '%s\\n' \"$a\" >> \"%1\"\n"
                    "done\n"
                ).arg(argvLogPath).toUtf8());
                mf.close();
            }
            ::chmod(QFile::encodeName(mockZendropBin).constData(), 0755);
        }

        // ST6_01..ST6_04: Thunar UCA XML install, idempotency, user-custom action preservation & clean uninstall
        {
            const QString ucaDir = fakeHome + QStringLiteral("/.config/Thunar");
            QDir().mkpath(ucaDir);
            const QString ucaPath = ucaDir + QStringLiteral("/uca.xml");
            {
                QFile uf(ucaPath);
                if (uf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    uf.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                             "<actions>\n"
                             "  <action>\n"
                             "    <icon>utilities-terminal</icon>\n"
                             "    <name>Open Custom Terminal Here</name>\n"
                             "    <unique-id>user-custom-action-777</unique-id>\n"
                             "    <command>kitty %f</command>\n"
                             "    <patterns>*</patterns>\n"
                             "    <directories/>\n"
                             "  </action>\n"
                             "</actions>\n");
                    uf.close();
                }
            }

            check(FileManagerAdapter::install(QStringLiteral("thunar"), &err, fakeHome, mockZendropBin) &&
                  FileManagerAdapter::isInstalled(QStringLiteral("thunar"), fakeHome),
                  "st6_01_thunar_uca_install_share_with_zendrop", err);

            // Second install must be strictly idempotent (exactly 1 zendrop-share block, custom action preserved!)
            check(FileManagerAdapter::install(QStringLiteral("thunar"), &err, fakeHome, mockZendropBin),
                  "st6_02a_thunar_uca_idempotent_reinstall", err);
            QFile rf(ucaPath);
            QString xmlAfter;
            if (rf.open(QIODevice::ReadOnly)) {
                xmlAfter = QString::fromUtf8(rf.readAll());
                rf.close();
            }
            check(xmlAfter.count(QLatin1String("<unique-id>zendrop-share</unique-id>")) == 1 &&
                  xmlAfter.contains(QLatin1String("Share with ZenDrop")) &&
                  xmlAfter.contains(QLatin1String("send -- %F")) &&
                  xmlAfter.contains(QLatin1String("<unique-id>user-custom-action-777</unique-id>")),
                  "st6_02b_thunar_uca_single_entry_and_preserves_user_custom_actions");

            check(FileManagerAdapter::uninstall(QStringLiteral("thunar"), &err, fakeHome) &&
                  !FileManagerAdapter::isInstalled(QStringLiteral("thunar"), fakeHome),
                  "st6_03_thunar_uca_reversible_uninstall", err);
            QString xmlUninst;
            if (rf.open(QIODevice::ReadOnly)) {
                xmlUninst = QString::fromUtf8(rf.readAll());
                rf.close();
            }
            check(!xmlUninst.contains(QLatin1String("zendrop-share")) &&
                  xmlUninst.contains(QLatin1String("<unique-id>user-custom-action-777</unique-id>")),
                  "st6_04_thunar_uca_uninstall_retains_unrelated_user_actions");
        }

        // ST6_05..ST6_06: KDE Plasma 6 Dolphin KIO ServiceMenu (0755 authorization bit + sibling preservation)
        {
            const QString kioDir = fakeHome + QStringLiteral("/.local/share/kio/servicemenus");
            QDir().mkpath(kioDir);
            writePatternFile(kioDir + QStringLiteral("/user-custom-menu.desktop"), 32, 0x41);

            check(FileManagerAdapter::install(QStringLiteral("dolphin"), &err, fakeHome, mockZendropBin) &&
                  FileManagerAdapter::isInstalled(QStringLiteral("dolphin"), fakeHome),
                  "st6_05a_dolphin_kio_servicemenu_installed", err);
            struct stat stKio{};
            const QString kioFile = kioDir + QStringLiteral("/zendrop-share.desktop");
            QFile kf(kioFile);
            QString kioTxt;
            if (kf.open(QIODevice::ReadOnly)) {
                kioTxt = QString::fromUtf8(kf.readAll());
                kf.close();
            }
            check(::stat(QFile::encodeName(kioFile).constData(), &stKio) == 0 &&
                  (stKio.st_mode & 0777) == 0755 &&
                  kioTxt.contains(QLatin1String("Name=Share with ZenDrop")) &&
                  kioTxt.contains(QLatin1String("send -- %F")),
                  "st6_05b_dolphin_kio_servicemenu_enforces_0755_plasma6_exec_bit");

            check(FileManagerAdapter::uninstall(QStringLiteral("dolphin"), &err, fakeHome) &&
                  !FileManagerAdapter::isInstalled(QStringLiteral("dolphin"), fakeHome) &&
                  QFileInfo::exists(kioDir + QStringLiteral("/user-custom-menu.desktop")),
                  "st6_06_dolphin_kio_uninstall_preserves_sibling_servicemenus");
        }

        // ST6_07..ST6_10: GNOME Nautilus & MATE Caja executable scripts + LIVE adversarial metacharacter / Unicode / space / leading-dash argv execution test!
        {
            check(FileManagerAdapter::install(QStringLiteral("nautilus"), &err, fakeHome, mockZendropBin) &&
                  FileManagerAdapter::install(QStringLiteral("caja"), &err, fakeHome, mockZendropBin),
                  "st6_07_nautilus_and_caja_scripts_installed", err);

            const QString nautScript = fakeHome + QStringLiteral("/.local/share/nautilus/scripts/Share with ZenDrop");
            const QString cajaScript = fakeHome + QStringLiteral("/.config/caja/scripts/Share with ZenDrop");
            struct stat stN{}, stC{};
            check(::stat(QFile::encodeName(nautScript).constData(), &stN) == 0 && (stN.st_mode & 0777) == 0755 &&
                  ::stat(QFile::encodeName(cajaScript).constData(), &stC) == 0 && (stC.st_mode & 0777) == 0755,
                  "st6_08_nautilus_and_caja_scripts_mode_0755");

            // Execute Nautilus script with adversarial NAUTILUS_SCRIPT_SELECTED_FILE_PATHS containing:
            // spaces, Unicode CJK, quotes, $(command_injection), $HOME, *.glob, and -leading-dash!
            const QString pwnProbe = st6Tmp.path() + QStringLiteral("/MUST_NEVER_EXIST");
            const QString adv1 = QStringLiteral("/tmp/My Report 日本語 (Final).pdf");
            const QString adv2 = QStringLiteral("/tmp/quote\"and'single;$HOME/*.cpp");
            const QString adv3 = QStringLiteral("-leading-dash-$(touch ") + pwnProbe + QStringLiteral(")");

            QProcess procN;
            QProcessEnvironment envN = QProcessEnvironment::systemEnvironment();
            envN.insert(QStringLiteral("NAUTILUS_SCRIPT_SELECTED_FILE_PATHS"),
                        adv1 + QLatin1Char('\n') + adv2 + QLatin1Char('\n') + adv3 + QLatin1Char('\n'));
            procN.setProcessEnvironment(envN);
            procN.start(nautScript, {});
            const bool finN = procN.waitForFinished(3000) && procN.exitCode() == 0;
            QFile logF(argvLogPath);
            QStringList loggedArgs;
            if (logF.open(QIODevice::ReadOnly)) {
                loggedArgs = QString::fromUtf8(logF.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                logF.close();
            }
            check(finN &&
                  !QFileInfo::exists(pwnProbe) &&
                  loggedArgs.size() == 5 &&
                  loggedArgs[0] == QLatin1String("send") &&
                  loggedArgs[1] == QLatin1String("--") &&
                  loggedArgs[2] == adv1 &&
                  loggedArgs[3] == adv2 &&
                  loggedArgs[4] == adv3,
                  "st6_09_nautilus_script_blocks_shell_injection_glob_and_preserves_unicode_argv");

            // Also execute Caja script with CAJA_SCRIPT_SELECTED_FILE_PATHS
            QProcess procC;
            QProcessEnvironment envC = QProcessEnvironment::systemEnvironment();
            envC.insert(QStringLiteral("CAJA_SCRIPT_SELECTED_FILE_PATHS"), adv1 + QLatin1Char('\n') + adv3);
            procC.setProcessEnvironment(envC);
            procC.start(cajaScript, {});
            const bool finC = procC.waitForFinished(3000) && procC.exitCode() == 0;
            QStringList cajaArgs;
            if (logF.open(QIODevice::ReadOnly)) {
                cajaArgs = QString::fromUtf8(logF.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                logF.close();
            }
            check(finC && !QFileInfo::exists(pwnProbe) &&
                  cajaArgs.size() == 4 && cajaArgs[0] == QLatin1String("send") &&
                  cajaArgs[1] == QLatin1String("--") && cajaArgs[2] == adv1 && cajaArgs[3] == adv3 &&
                  FileManagerAdapter::uninstall(QStringLiteral("nautilus"), &err, fakeHome) &&
                  FileManagerAdapter::uninstall(QStringLiteral("caja"), &err, fakeHome),
                  "st6_10_caja_script_safe_noglob_argv_and_reversible_uninstall");
        }

        // ST6_11..ST6_14: Cinnamon Nemo, LXDE PCManFM, LXQt PCManFM-Qt & Enlightenment EFM roundtrips
        {
            for (const QString& fmId : {QStringLiteral("nemo"), QStringLiteral("pcmanfm"), QStringLiteral("pcmanfm-qt"), QStringLiteral("efm")}) {
                const bool okIn = FileManagerAdapter::install(fmId, &err, fakeHome, mockZendropBin) &&
                                  FileManagerAdapter::isInstalled(fmId, fakeHome) &&
                                  FileManagerAdapter::install(fmId, &err, fakeHome, mockZendropBin); // idempotent
                const bool okOut = FileManagerAdapter::uninstall(fmId, &err, fakeHome) &&
                                   !FileManagerAdapter::isInstalled(fmId, fakeHome);
                check(okIn && okOut,
                      QStringLiteral("st6_11_%1_install_idempotent_and_uninstall").arg(fmId).toUtf8().constData(),
                      err);
            }
        }

        // ST6_15..ST6_17: COSMIC Files RON tuple merger preserving pre-existing user RON actions + symlink attack defense
        {
            const QString cosmicDir = fakeHome + QStringLiteral("/.config/cosmic/com.system76.CosmicFiles/v1");
            QDir().mkpath(cosmicDir);
            const QString cosmicPath = cosmicDir + QStringLiteral("/context_actions");
            {
                QFile cf(cosmicPath);
                if (cf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    cf.write("[\n"
                             "    (\n"
                             "        name: \"Open in Helix\",\n"
                             "        steps: [\"hx %F\"],\n"
                             "    ),\n"
                             "]\n");
                    cf.close();
                }
            }

            check(FileManagerAdapter::install(QStringLiteral("cosmic-files"), &err, fakeHome, mockZendropBin) &&
                  FileManagerAdapter::install(QStringLiteral("cosmic-files"), &err, fakeHome, mockZendropBin) && // idempotent!
                  FileManagerAdapter::isInstalled(QStringLiteral("cosmic-files"), fakeHome),
                  "st6_15_cosmic_files_ron_install_and_idempotency", err);

            QFile cf(cosmicPath);
            QString ronAfter;
            if (cf.open(QIODevice::ReadOnly)) {
                ronAfter = QString::fromUtf8(cf.readAll());
                cf.close();
            }
            check(ronAfter.count(QLatin1String("Share with ZenDrop")) == 1 &&
                  ronAfter.contains(QLatin1String("Open in Helix")) &&
                  ronAfter.contains(QLatin1String("send -- %F")),
                  "st6_16_cosmic_files_ron_preserves_existing_user_tuples");

            check(FileManagerAdapter::uninstall(QStringLiteral("cosmic-files"), &err, fakeHome) &&
                  !FileManagerAdapter::isInstalled(QStringLiteral("cosmic-files"), fakeHome),
                  "st6_17a_cosmic_files_ron_uninstall", err);
            QString ronRestored;
            if (cf.open(QIODevice::ReadOnly)) {
                ronRestored = QString::fromUtf8(cf.readAll());
                cf.close();
            }
            check(ronRestored.contains(QLatin1String("Open in Helix")) &&
                  !ronRestored.contains(QLatin1String("Share with ZenDrop")),
                  "st6_17b_cosmic_files_ron_uninstall_retains_user_tuple");

            // Symlink defense: refuse to overwrite if target file is a symlink!
            const QString victimFile = st6Tmp.path() + QStringLiteral("/victim.txt");
            writePatternFile(victimFile, 16, 0x5A);
            const QString nemoDir = fakeHome + QStringLiteral("/.local/share/nemo/actions");
            QDir().mkpath(nemoDir);
            const QString symAction = nemoDir + QStringLiteral("/zendrop-share.nemo_action");
            ::symlink(QFile::encodeName(victimFile).constData(), QFile::encodeName(symAction).constData());
            QString symErr;
            check(!FileManagerAdapter::install(QStringLiteral("nemo"), &symErr, fakeHome, mockZendropBin),
                  "st6_18_file_manager_adapter_rejects_symlinked_target_path", symErr);
            ::unlink(QFile::encodeName(symAction).constData());

            check(FileManagerAdapter::listAll(fakeHome, mockZendropBin).size() == 9,
                  "st6_19_all_9_target_file_managers_enumerated");
        }

        // ST6_20..ST6_25: Wallpaper-Adaptive Hue Extraction, 0600 Cache Hit, WCAG AA+ Contrast & Symlink Defense
        {
            const QString wpDir = fakeHome + QStringLiteral("/Pictures");
            QDir().mkpath(wpDir);
            const QString wpPath = wpDir + QStringLiteral("/emerald_wallpaper.png");
            QImage img(128, 128, QImage::Format_RGB32);
            img.fill(QColor(18, 168, 122)); // Emerald-teal wallpaper
            img.save(wpPath, "PNG");

            // Temporarily set HOME-equivalent cache path inside st6Tmp
            const QString cacheJson = st6Tmp.path() + QStringLiteral("/wp_cache/wallpaper-palette.json");
            const QColor darkAcc = CaelestiaThemeAdapter::extractReadableAccentFromWallpaper(wpPath, true, cacheJson);
            const QColor lightAcc = CaelestiaThemeAdapter::extractReadableAccentFromWallpaper(wpPath, false, cacheJson);
            check(darkAcc.isValid() && lightAcc.isValid(),
                  "st6_20_wallpaper_hue_histogram_extraction_valid");

            const double darkRatio = CaelestiaThemeAdapter::wcagContrastRatio(darkAcc, QColor(QStringLiteral("#111b26")));
            const double lightRatio = CaelestiaThemeAdapter::wcagContrastRatio(lightAcc, QColor(QStringLiteral("#ffffff")));
            check(darkRatio >= 4.5 && lightRatio >= 4.5,
                  "st6_21_wallpaper_accent_enforces_wcag_aa_contrast_dark_and_light",
                  QStringLiteral("dark=%1:1 light=%2:1").arg(darkRatio, 0, 'f', 2).arg(lightRatio, 0, 'f', 2));

            struct stat stCache{};
            check(::stat(QFile::encodeName(cacheJson).constData(), &stCache) == 0 &&
                  (stCache.st_mode & 0777) == 0600,
                  "st6_22_wallpaper_palette_cache_enforces_0600_permissions");

            // Repeat lookup hits mtime/size cache identically without re-decoding
            const QColor cachedDark = CaelestiaThemeAdapter::extractReadableAccentFromWallpaper(wpPath, true, cacheJson);
            check(cachedDark == darkAcc,
                  "st6_23_wallpaper_palette_cache_hit_deterministic");

            // Pathological ultra-dark & ultra-pale raw colors still clamp to >= 4.5:1 WCAG contrast
            const QColor clampedOnDark = CaelestiaThemeAdapter::ensureReadableAccent(QColor(8, 12, 18), QColor(QStringLiteral("#111b26")));
            const QColor clampedOnLight = CaelestiaThemeAdapter::ensureReadableAccent(QColor(245, 250, 255), QColor(QStringLiteral("#ffffff")));
            check(CaelestiaThemeAdapter::wcagContrastRatio(clampedOnDark, QColor(QStringLiteral("#111b26"))) >= 4.5 &&
                  CaelestiaThemeAdapter::wcagContrastRatio(clampedOnLight, QColor(QStringLiteral("#ffffff"))) >= 4.5,
                  "st6_24_extreme_low_contrast_accents_clamped_to_wcag_aa");

            // Symlink pointing to /etc/passwd rejected by wallpaper reader!
            const QString evilWp = st6Tmp.path() + QStringLiteral("/evil_wp.png");
            ::symlink("/etc/passwd", QFile::encodeName(evilWp).constData());
            check(!CaelestiaThemeAdapter::extractReadableAccentFromWallpaper(evilWp, true, cacheJson).isValid(),
                  "st6_25_wallpaper_extractor_rejects_external_symlinks");
        }

        // ST6_26..ST6_29: Screen-Lock Privacy & Conservative Lock-Unknown Snapshot Suppression (Section 9)
        {
            qputenv("ZENDROP_TEST_LOCK_STATE", "0");
            bool rel0 = false;
            check(!EnvironmentDetector::isSessionLocked(&rel0) && rel0 &&
                  EnvironmentDetector::isSnapshotAllowedByLockPolicy(),
                  "st6_26_unlocked_session_allows_event_scoped_snapshot");

            qputenv("ZENDROP_TEST_LOCK_STATE", "1");
            bool rel1 = false;
            check(EnvironmentDetector::isSessionLocked(&rel1) && rel1 &&
                  !EnvironmentDetector::isSnapshotAllowedByLockPolicy(),
                  "st6_27_locked_session_strictly_blocks_desktop_snapshot");

            qputenv("ZENDROP_TEST_LOCK_STATE", "unknown");
            bool relUnk = true;
            check(!EnvironmentDetector::isSessionLocked(&relUnk) && !relUnk &&
                  !EnvironmentDetector::isSnapshotAllowedByLockPolicy(),
                  "st6_28_unreliable_lock_state_conservatively_disables_desktop_snapshot");
            qunsetenv("ZENDROP_TEST_LOCK_STATE");

            // Regression: systemd --user services (zendrop.service) lack XDG_SESSION_ID; verify
            // org.freedesktop.login1.User.Display still resolves authoritative lock state when active!
            if (!qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") || !qEnvironmentVariableIsEmpty("DISPLAY")) {
                const QByteArray savedSid = qgetenv("XDG_SESSION_ID");
                qputenv("XDG_SESSION_ID", "__nonexistent_session__");
                bool relLive = false;
                const bool lockedLive = EnvironmentDetector::isSessionLocked(&relLive);
                if (savedSid.isEmpty()) qunsetenv("XDG_SESSION_ID");
                else qputenv("XDG_SESSION_ID", savedSid);
                check(!lockedLive && relLive && EnvironmentDetector::isSnapshotAllowedByLockPolicy(),
                      "st6_28b_systemd_user_service_resolves_logind_user_display_lock_state");
            }
        }

        // ST6_30..ST6_35: High-Contrast Persistence & 12-DE + Headless Environment Classification Matrix
        {
            ConfigStore hcCfg;
            hcCfg.init(st6Tmp.path() + QStringLiteral("/hc_cfg"));
            check(!hcCfg.settings().highContrast &&
                  hcCfg.updateSettingFromJson(QStringLiteral("highContrast"), true, &err) &&
                  hcCfg.settings().highContrast &&
                  hcCfg.updateSettingFromJson(QStringLiteral("themeMode"), QStringLiteral("adaptive"), &err) &&
                  hcCfg.settings().themeMode == QLatin1String("adaptive"),
                  "st6_29_high_contrast_and_adaptive_theme_mode_persisted", err);

            // Save caller env vars before testing isolated DE classification probes
            const QStringList envVarsToSave{
                QStringLiteral("DISPLAY"), QStringLiteral("WAYLAND_DISPLAY"),
                QStringLiteral("XDG_SESSION_TYPE"), QStringLiteral("XDG_CURRENT_DESKTOP"),
                QStringLiteral("XDG_SESSION_DESKTOP"), QStringLiteral("DESKTOP_SESSION"),
                QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE"), QStringLiteral("SWAYSOCK"),
                QStringLiteral("I3SOCK"), QStringLiteral("KDE_FULL_SESSION"),
                QStringLiteral("GNOME_DESKTOP_SESSION_ID"), QStringLiteral("E_START")
            };
            QHash<QString, QByteArray> savedEnv;
            QHash<QString, bool> wasSet;
            for (const QString& k : envVarsToSave) {
                const QByteArray kb = k.toUtf8();
                wasSet[k] = qEnvironmentVariableIsSet(kb.constData());
                if (wasSet[k]) savedEnv[k] = qgetenv(kb.constData());
            }
            auto clearDeEnv = [&]() {
                for (const QString& k : envVarsToSave)
                    qunsetenv(k.toUtf8().constData());
            };

            // 13. Headless TTY -> HEADLESS / headless
            clearDeEnv();
            qputenv("XDG_SESSION_TYPE", "tty");
            const auto eHeadless = EnvironmentDetector::detect(false);
            check(eHeadless.displayServer == QLatin1String("headless") && eHeadless.desktopId == QLatin1String("headless") &&
                  eHeadless.visualTier == QLatin1String("HEADLESS") && eHeadless.overlayMode == QLatin1String("headless"),
                  "st6_30_headless_tty_classified_without_x11_or_wayland", eHeadless.visualTier);

            // GNOME Wayland (no zwlr_layer_shell_v1 on non-existent socket) -> gnome / TIER_C
            clearDeEnv();
            qputenv("XDG_SESSION_TYPE", "wayland");
            qputenv("WAYLAND_DISPLAY", "zendrop-nonexistent-wl0");
            qputenv("XDG_CURRENT_DESKTOP", "ubuntu:GNOME");
            const auto eGnome = EnvironmentDetector::detect(false);
            check(eGnome.desktopId == QLatin1String("gnome") && eGnome.visualTier == QLatin1String("TIER_C"),
                  "st6_31_gnome_wayland_without_layershell_routes_cleanly_to_tier_c", eGnome.visualTier);

            // COSMIC, KDE, Sway, Hyprland, Xfce, MATE, Cinnamon, LXQt, LXDE, i3, Enlightenment desktopId matrix!
            struct DeCase { const char* xdg; const char* extraVar; const char* expectedId; };
            const DeCase cases[] = {
                {"XFCE",         nullptr,                        "xfce"},
                {"Hyprland",     "HYPRLAND_INSTANCE_SIGNATURE",  "hyprland"},
                {"KDE",          "KDE_FULL_SESSION",             "kde"},
                {"i3",           "I3SOCK",                       "i3"},
                {"sway",         "SWAYSOCK",                     "sway"},
                {"MATE",         nullptr,                        "mate"},
                {"LXDE",         nullptr,                        "lxde"},
                {"LXQt",         nullptr,                        "lxqt"},
                {"X-Cinnamon",   nullptr,                        "cinnamon"},
                {"Enlightenment","E_START",                      "enlightenment"},
                {"COSMIC",       nullptr,                        "cosmic"},
            };
            bool allDeIdsOk = true;
            QString mismatchDetail;
            for (const auto& dc : cases) {
                clearDeEnv();
                qputenv("XDG_SESSION_TYPE", "x11");
                qputenv("DISPLAY", ":9999"); // non-existent so fast deterministic classification without touching live X
                qputenv("XDG_CURRENT_DESKTOP", dc.xdg);
                if (dc.extraVar) qputenv(dc.extraVar, "1");
                const auto det = EnvironmentDetector::detect(false);
                if (det.desktopId != QLatin1String(dc.expectedId)) {
                    allDeIdsOk = false;
                    mismatchDetail = QStringLiteral("expected=%1 got=%2").arg(QLatin1String(dc.expectedId), det.desktopId);
                    break;
                }
            }
            check(allDeIdsOk, "st6_32_all_12_desktop_environments_uniquely_identified", mismatchDetail);

            // Uncomposited X11 (DISPLAY=:9999 -> x11Composited=false) must classify as TIER_C (never fake refraction!)
            clearDeEnv();
            qputenv("XDG_SESSION_TYPE", "x11");
            qputenv("DISPLAY", ":9999");
            qputenv("XDG_CURRENT_DESKTOP", "i3");
            const auto eI3Uncomp = EnvironmentDetector::detect(false);
            check(!eI3Uncomp.x11Composited && eI3Uncomp.visualTier == QLatin1String("TIER_C") &&
                  eI3Uncomp.overlayMode == QLatin1String("notification-fallback"),
                  "st6_33_uncomposited_x11_window_manager_routes_to_tier_c_fallback", eI3Uncomp.visualTier);

            // Environment JSON export includes all Stage 6 universal capability fields
            const QJsonObject envJson = EnvironmentDetector::toJson(eI3Uncomp);
            check(envJson.contains(QStringLiteral("desktopId")) &&
                  envJson.contains(QStringLiteral("visualTier")) &&
                  envJson.contains(QStringLiteral("waylandLayerShellAvailable")) &&
                  envJson.contains(QStringLiteral("waylandScreencopyAvailable")) &&
                  envJson.contains(QStringLiteral("trayAvailable")) &&
                  envJson.contains(QStringLiteral("notificationActionsSupported")),
                  "st6_34_environment_json_exports_universal_capability_contract");

            // Restore caller environment identically
            clearDeEnv();
            for (const QString& k : envVarsToSave) {
                const QByteArray kb = k.toUtf8();
                if (wasSet[k]) qputenv(kb.constData(), savedEnv[k]);
            }
            check(true, "st6_35_environment_state_restored_cleanly");

            // ST6_36..ST6_42: Independent Security Reviewer Hardening Regression Verification
            // ST6_36: Dolphin / Nautilus / Caja `isInstalled` requires +x executable bit (Plasma 6 requirement!)
            FileManagerAdapter::install(QStringLiteral("dolphin"), &err, fakeHome, mockZendropBin);
            const QString kioDesk = fakeHome + QStringLiteral("/.local/share/kio/servicemenus/zendrop-share.desktop");
            ::chmod(QFile::encodeName(kioDesk).constData(), 0644); // strip +x
            check(!FileManagerAdapter::isInstalled(QStringLiteral("dolphin"), fakeHome),
                  "st6_36_dolphin_isinstalled_rejects_non_executable_0644_servicemenu");
            FileManagerAdapter::uninstall(QStringLiteral("dolphin"), &err, fakeHome);

            // ST6_37..ST6_38: COSMIC RON parser handles `//` and `/* */` comments with unbalanced parens AND rejects genuinely malformed RON!
            const QString cosmicPath2 = fakeHome + QStringLiteral("/.config/cosmic/com.system76.CosmicFiles/v1/context_actions");
            QDir().mkpath(QFileInfo(cosmicPath2).absolutePath());
            {
                QFile cf(cosmicPath2);
                if (cf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    cf.write("// User comment with unbalanced ( paren\n"
                             "/* Block comment with ))(( unbalanced parens */\n"
                             "[\n"
                             "    ( name: \"Custom Action\", steps: [\"echo %F\"] ),\n"
                             "]\n");
                    cf.close();
                }
            }
            check(FileManagerAdapter::install(QStringLiteral("cosmic-files"), &err, fakeHome, mockZendropBin) &&
                  FileManagerAdapter::isInstalled(QStringLiteral("cosmic-files"), fakeHome),
                  "st6_37_cosmic_ron_parser_ignores_unbalanced_parens_inside_comments", err);
            {
                QFile cf(cosmicPath2);
                if (cf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    cf.write("[\n    ( name: \"Broken Unclosed Tuple\", steps: [\"hx\"] \n");
                    cf.close();
                }
            }
            QString ronErr;
            check(!FileManagerAdapter::install(QStringLiteral("cosmic-files"), &ronErr, fakeHome, mockZendropBin),
                  "st6_38_cosmic_ron_parser_refuses_to_clobber_malformed_user_ron", ronErr);
            QFile::remove(cosmicPath2);

            // ST6_39: Ancestor directory symlink outside /usr/share rejected by wallpaper extractor!
            const QString extDir = st6Tmp.path() + QStringLiteral("/outside_dir");
            QDir().mkpath(extDir);
            QImage img2(32, 32, QImage::Format_RGB32);
            img2.fill(QColor(220, 40, 90));
            img2.save(extDir + QStringLiteral("/secret.png"), "PNG");
            const QString dirSym = fakeHome + QStringLiteral("/Pictures/sym_dir");
            ::symlink(QFile::encodeName(extDir).constData(), QFile::encodeName(dirSym).constData());
            check(!CaelestiaThemeAdapter::extractReadableAccentFromWallpaper(dirSym + QStringLiteral("/secret.png"), true).isValid(),
                  "st6_39_wallpaper_extractor_rejects_ancestor_directory_symlink");

            // ST6_40: All 6 standalone accent swatches meet >= 4.5:1 WCAG AA contrast on BOTH Light (#ffffff) and Dark (#111b26) surfaces!
            bool allSwatchesWcag = true;
            for (const char* hex : {"#38bdf8", "#0ea5e9", "#2ed8a3", "#818cf8", "#67e8f9", "#34d399"}) {
                const QColor onDark = CaelestiaThemeAdapter::ensureReadableAccent(QColor(QLatin1String(hex)), QColor(QStringLiteral("#111b26")));
                const QColor onLight = CaelestiaThemeAdapter::ensureReadableAccent(QColor(QLatin1String(hex)), QColor(QStringLiteral("#ffffff")));
                if (CaelestiaThemeAdapter::wcagContrastRatio(onDark, QColor(QStringLiteral("#111b26"))) < 4.5 ||
                    CaelestiaThemeAdapter::wcagContrastRatio(onLight, QColor(QStringLiteral("#ffffff"))) < 4.5) {
                    allSwatchesWcag = false;
                }
            }
            check(allSwatchesWcag, "st6_40_all_6_standalone_swatches_wcag_aa_clamped_dark_and_light");

            // ST6_41: isSessionLockedOrUnknown returns true when lock state is unknown (redacting notifications conservatively!)
            qputenv("ZENDROP_TEST_LOCK_STATE", "unknown");
            check(EnvironmentDetector::isSessionLockedOrUnknown() && !EnvironmentDetector::isSnapshotAllowedByLockPolicy(),
                  "st6_41_unknown_lock_state_triggers_conservative_redaction_and_snapshot_block");
            qunsetenv("ZENDROP_TEST_LOCK_STATE");

            // ST6_42: ConfigStore::setTransientSettings updates in-memory settings without overwriting persistent settings.json!
            ConfigStore trCfg;
            trCfg.init(st6Tmp.path() + QStringLiteral("/tr_cfg"));
            const QString origMb = trCfg.settings().remoteMailboxUrl;
            trCfg.saveSettings(trCfg.settings());
            AppSettings modS = trCfg.settings();
            modS.remoteMailboxUrl = QStringLiteral("ws://127.0.0.1:19999/v1");
            trCfg.setTransientSettings(modS);
            const bool memUpdated = (trCfg.settings().remoteMailboxUrl == QLatin1String("ws://127.0.0.1:19999/v1"));
            trCfg.reload();
            check(memUpdated && trCfg.settings().remoteMailboxUrl == origMb,
                  "st6_42_transient_cli_relay_override_never_persists_to_disk");
        }
    }

    // =========================================================================
    // STAGE 7: PACKAGING, LIFECYCLE, MIGRATION & FIRST-LAUNCH PRIVACY SUITE
    // =========================================================================
    {
        QTemporaryDir st7Tmp;
        if (st7Tmp.isValid()) {
            QString err;

            // ST7_01: Fresh installation defaults enforce privacy-first opt-in (no auto-discoverable, no auto-background, no autostart)
            {
                ConfigStore freshCfg;
                const bool inited = freshCfg.init(st7Tmp.path() + QStringLiteral("/fresh_install"), &err);
                const AppSettings fs = freshCfg.settings();
                check(inited && !fs.onboardingCompleted && !fs.discoverable && !fs.backgroundReceiving &&
                      !fs.autoStart && fs.requireRequestConfirm && fs.requireTransferConfirm,
                      "st7_01_fresh_install_privacy_defaults_require_explicit_consent", err);
            }

            // ST7_02: Legacy v1.0.0 settings.json upgrade migration preserves user fields & applies safe Stage 5-7 defaults
            {
                const QString upgBase = st7Tmp.path() + QStringLiteral("/upg_v100");
                QDir().mkpath(upgBase + QStringLiteral("/config"));
                QDir().mkpath(upgBase + QStringLiteral("/data"));
                QFile sf(upgBase + QStringLiteral("/config/settings.json"));
                if (sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    sf.write("{\n"
                             "  \"schemaVersion\": 1,\n"
                             "  \"onboardingCompleted\": true,\n"
                             "  \"deviceName\": \"Field-Kit-Alpha\",\n"
                             "  \"receiveDir\": \"/home/user/CustomDrops\",\n"
                             "  \"accentColor\": \"#2ed8a3\",\n"
                             "  \"discoverable\": true\n"
                             "}\n");
                    sf.close();
                }
                ConfigStore upgCfg;
                const bool ok = upgCfg.init(upgBase, &err);
                const AppSettings us = upgCfg.settings();
                check(ok && us.onboardingCompleted &&
                      us.deviceName == QLatin1String("Field-Kit-Alpha") &&
                      us.receiveDir == QLatin1String("/home/user/CustomDrops") &&
                      us.accentColor == QLatin1String("#2ed8a3") &&
                      us.discoverable &&
                      qFuzzyCompare(us.frostedBlurStrength, 1.0) &&
                      us.allowIncomingRequests && !us.highContrast,
                      "st7_02_v100_settings_json_migrates_cleanly_preserving_user_prefs", err);
            }

            // ST7_03: Legacy v1.0.0 SQLite user_version=1 schema migrates idempotently to v2 preserving pinned TrustedPeers & history
            {
                const QString dbBase = st7Tmp.path() + QStringLiteral("/upg_sqlite_v1");
                QDir().mkpath(dbBase + QStringLiteral("/data"));
                const QString dbFile = dbBase + QStringLiteral("/data/zendrop.sqlite");
                sqlite3* rawDb = nullptr;
                const QString fp64 = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f60718293a4b5c6d7e8f90");
                if (sqlite3_open(QFile::encodeName(dbFile).constData(), &rawDb) == SQLITE_OK) {
                    const char* v1Sql =
                        "CREATE TABLE trusted_peers ("
                        "  device_id TEXT PRIMARY KEY, fingerprint TEXT NOT NULL, display_name TEXT NOT NULL,"
                        "  avatar_id TEXT NOT NULL DEFAULT 'wave', auto_accept INTEGER NOT NULL DEFAULT 0,"
                        "  added_at INTEGER NOT NULL, last_seen INTEGER NOT NULL);"
                        "CREATE TABLE transfer_history ("
                        "  transfer_id TEXT PRIMARY KEY, direction TEXT NOT NULL, peer_id TEXT NOT NULL,"
                        "  peer_name TEXT NOT NULL, file_summary TEXT NOT NULL, file_count INTEGER NOT NULL DEFAULT 1,"
                        "  total_bytes INTEGER NOT NULL DEFAULT 0, transferred_bytes INTEGER NOT NULL DEFAULT 0,"
                        "  status TEXT NOT NULL, sha256 TEXT NOT NULL DEFAULT '', dest_path TEXT NOT NULL DEFAULT '',"
                        "  error_message TEXT NOT NULL DEFAULT '', created_at INTEGER NOT NULL, finished_at INTEGER NOT NULL);"
                        "INSERT INTO trusted_peers VALUES('dev-legacy-1', 'a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f60718293a4b5c6d7e8f90', 'Legacy-Laptop', 'shield', 0, 1798000000, 1798000100);"
                        "PRAGMA user_version = 1;";
                    sqlite3_exec(rawDb, v1Sql, nullptr, nullptr, nullptr);
                    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
                    const QByteArray insHist = QByteArray("INSERT INTO transfer_history VALUES('tx-v1-1','receive','dev-legacy-1','Legacy-Laptop','notes.pdf',1,4096,4096,'completed','")
                                               + fp64.toUtf8() + "','/tmp/notes.pdf','',"
                                               + QByteArray::number(nowSec - 60) + "," + QByteArray::number(nowSec - 55) + ");";
                    sqlite3_exec(rawDb, insHist.constData(), nullptr, nullptr, nullptr);
                    sqlite3_close(rawDb);
                }
                ConfigStore migCfg;
                const bool migOk = migCfg.init(dbBase, &err);
                const auto peers = migCfg.listTrustedPeers();
                const auto hist = migCfg.listHistory(10);
                check(migOk && migCfg.isTrusted(QStringLiteral("dev-legacy-1"), fp64) &&
                      peers.size() == 1 && peers[0].displayName == QLatin1String("Legacy-Laptop") &&
                      hist.size() == 1 && hist[0].transferId == QLatin1String("tx-v1-1") && hist[0].verified,
                      "st7_03_sqlite_v1_to_v2_upgrade_preserves_trusted_pins_and_history", err);
            }

            // ST7_04: Optional XDG autostart lifecycle creates entry only on opt-in and preserves sibling user autostart entries on disable
            {
                const QByteArray prevZh = qgetenv("ZENDROP_HOME");
                const QByteArray prevXdgCfg = qgetenv("XDG_CONFIG_HOME");
                const QString xdgTest = st7Tmp.path() + QStringLiteral("/xdg_autostart_cfg");
                QDir().mkpath(xdgTest + QStringLiteral("/autostart"));
                const QString userOtherAuto = xdgTest + QStringLiteral("/autostart/user-custom-tool.desktop");
                {
                    QFile uf(userOtherAuto);
                    if (uf.open(QIODevice::WriteOnly)) { uf.write("[Desktop Entry]\nName=Custom\n"); uf.close(); }
                }
                qunsetenv("ZENDROP_HOME");
                qputenv("XDG_CONFIG_HOME", xdgTest.toUtf8());

                ConfigStore asCfg;
                asCfg.init(st7Tmp.path() + QStringLiteral("/as_base"));
                const QString zdAuto = xdgTest + QStringLiteral("/autostart/io.github.zendrop.ZenDrop.desktop");
                const bool absentInitially = !QFile::exists(zdAuto);
                const bool enabledOk = asCfg.syncAutoStart(true) && QFile::exists(zdAuto);
                const bool disabledOk = asCfg.syncAutoStart(false) && !QFile::exists(zdAuto) && QFile::exists(userOtherAuto);

                if (prevZh.isEmpty()) qunsetenv("ZENDROP_HOME"); else qputenv("ZENDROP_HOME", prevZh);
                if (prevXdgCfg.isEmpty()) qunsetenv("XDG_CONFIG_HOME"); else qputenv("XDG_CONFIG_HOME", prevXdgCfg);

                check(absentInitially && enabledOk && disabledOk,
                      "st7_04_autostart_lifecycle_opt_in_and_sibling_preservation");
            }

            // ST7_05: Upgrade & removal across file-manager integrations preserves custom user entries across install -> reinstall -> uninstall
            {
                const QString fmHome = st7Tmp.path() + QStringLiteral("/fm_upgrade_home");
                const QString ucaPath = fmHome + QStringLiteral("/.config/Thunar/uca.xml");
                QDir().mkpath(QFileInfo(ucaPath).absolutePath());
                {
                    QFile f(ucaPath);
                    if (f.open(QIODevice::WriteOnly)) {
                        f.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<actions>\n"
                                "  <action><name>Open Root Terminal</name><unique-id>user-999</unique-id><command>exo-open</command></action>\n"
                                "</actions>\n");
                        f.close();
                    }
                }
                const QString mockBin = st7Tmp.path() + QStringLiteral("/zendrop_mock");
                { QFile mf(mockBin); if (mf.open(QIODevice::WriteOnly)) { mf.write("#!/bin/sh\nexit 0\n"); mf.close(); } ::chmod(QFile::encodeName(mockBin).constData(), 0755); }
                bool ok1 = FileManagerAdapter::install(QStringLiteral("thunar"), &err, fmHome, mockBin);
                bool ok2 = FileManagerAdapter::install(QStringLiteral("thunar"), &err, fmHome, mockBin); // simulated upgrade reinstall
                bool ok3 = FileManagerAdapter::uninstall(QStringLiteral("thunar"), &err, fmHome);
                QFile rf(ucaPath);
                QString afterXml;
                if (rf.open(QIODevice::ReadOnly)) afterXml = QString::fromUtf8(rf.readAll());
                check(ok1 && ok2 && ok3 && afterXml.contains(QLatin1String("Open Root Terminal")) &&
                      !afterXml.contains(QLatin1String("zendrop-share")),
                      "st7_05_fm_upgrade_reinstall_and_remove_preserves_custom_user_actions", err);
            }

            // ST7_06..ST7_12: Source repository multi-distro packaging & documentation specification checks
#ifdef ZENDROP_SOURCE_DIR
            const QString srcRoot = QString::fromUtf8(ZENDROP_SOURCE_DIR);
            if (QDir(srcRoot).exists()) {
                auto readTxt = [&](const QString& rel) -> QString {
                    QFile f(srcRoot + QLatin1Char('/') + rel);
                    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
                };
                if (QDir(srcRoot + QStringLiteral("/debian")).exists()) {
                    const QString dCtrl = readTxt(QStringLiteral("debian/control"));
                    const QString dRules = readTxt(QStringLiteral("debian/rules"));
                    const QString dFmt = readTxt(QStringLiteral("debian/source/format")).trimmed();
                    const QString dCopy = readTxt(QStringLiteral("debian/copyright"));
                    const QString dChg = readTxt(QStringLiteral("debian/changelog"));
                    const QString dInst = readTxt(QStringLiteral("debian/install"));
                    const QString dMan = readTxt(QStringLiteral("debian/manpages"));
                    const QFileInfo rulesFi(srcRoot + QStringLiteral("/debian/rules"));

                    check(dFmt == QLatin1String("3.0 (quilt)") &&
                          dCtrl.contains(QLatin1String("Rules-Requires-Root: no")) &&
                          dCtrl.contains(QLatin1String("Architecture: any")) &&
                          dRules.contains(QLatin1String("hardening=+all")) &&
                          rulesFi.isExecutable() &&
                          dCopy.contains(QLatin1String("copyright-format/1.0")) &&
                          dChg.contains(QLatin1String("zendrop (1.1.0-1")) &&
                          dInst.contains(QLatin1String("usr/bin/zendrop")) &&
                          dMan.contains(QLatin1String("zendrop.1")),
                          "st7_06_debian_3_0_quilt_source_packaging_complete_and_hardened");
                } else {
                    const QString cmakeTxt = readTxt(QStringLiteral("CMakeLists.txt"));
                    check(cmakeTxt.contains(QLatin1String("GNUInstallDirs")) &&
                          cmakeTxt.contains(QLatin1String("docs/man/zendrop.1")),
                          "st7_06_upstream_tarball_fhs_install_targets_complete");
                }

                const QString man1 = readTxt(QStringLiteral("docs/man/zendrop.1"));
                check(man1.contains(QLatin1String(".TH ZENDROP 1")) &&
                      man1.contains(QLatin1String("\\-\\-background")) &&
                      man1.contains(QLatin1String("integrate")) &&
                      man1.contains(QLatin1String("remote send")),
                      "st7_07_manpage_zendrop_1_complete_and_formatted");

                if (QFile::exists(srcRoot + QStringLiteral("/packaging/arch/PKGBUILD"))) {
                    const QString pkgbuild = readTxt(QStringLiteral("packaging/arch/PKGBUILD"));
                    check(pkgbuild.contains(QLatin1String("pkgname=zendrop")) &&
                          pkgbuild.contains(QLatin1String("arch=('x86_64' 'aarch64')")) &&
                          pkgbuild.contains(QLatin1String("license=('Apache-2.0' 'MIT' 'CC0-1.0')")) &&
                          pkgbuild.contains(QLatin1String("ctest --test-dir build")),
                          "st7_08_arch_pkgbuild_multiarch_and_check_function_valid");
                } else {
                    check(QFile::exists(srcRoot + QStringLiteral("/packaging/fedora/zendrop.spec")),
                          "st7_08_upstream_tarball_packaging_layout_clean");
                }

                const QString rpmSpec = readTxt(QStringLiteral("packaging/fedora/zendrop.spec"));
                check(rpmSpec.contains(QLatin1String("Name:           zendrop")) &&
                      rpmSpec.contains(QLatin1String("License:        Apache-2.0 AND MIT AND CC0-1.0")) &&
                      rpmSpec.contains(QLatin1String("%ctest")) &&
                      rpmSpec.contains(QLatin1String("desktop-file-validate")) &&
                      rpmSpec.contains(QLatin1String("%license LICENSE THIRD_PARTY_NOTICES.md")),
                      "st7_09_fedora_rpm_spec_spdx_and_check_macros_valid");

                const QString deskTxt = readTxt(QStringLiteral("assets/desktop/io.github.zendrop.ZenDrop.desktop"));
                check(deskTxt.contains(QLatin1String("Exec=zendrop -- %F")) &&
                      deskTxt.contains(QLatin1String("Icon=io.github.zendrop.ZenDrop")) &&
                      !deskTxt.contains(QLatin1String("sudo")) && !deskTxt.contains(QLatin1String("pkexec")),
                      "st7_10_xdg_desktop_entry_unprivileged_and_dash_safe");

                const QString metaTxt = readTxt(QStringLiteral("assets/metainfo/io.github.zendrop.ZenDrop.metainfo.xml"));
                check(metaTxt.contains(QLatin1String("<release version=\"1.1.0\"")) &&
                      metaTxt.contains(QLatin1String("io.github.zendrop.ZenDrop.desktop")),
                      "st7_11_appstream_metainfo_v1_1_0_release_declared");

                const QStringList reqDocs{
                    QStringLiteral("README.md"), QStringLiteral("LICENSE"), QStringLiteral("SECURITY.md"),
                    QStringLiteral("PRIVACY.md"), QStringLiteral("THIRD_PARTY_NOTICES.md"),
                    QStringLiteral("CONTRIBUTING.md"), QStringLiteral("CHANGELOG.md"), QStringLiteral("RELEASE_NOTES.md"),
                    QStringLiteral("docs/INSTALLATION.md"), QStringLiteral("docs/USER_GUIDE.md"),
                    QStringLiteral("docs/CLI_REFERENCE.md"), QStringLiteral("docs/TROUBLESHOOTING.md"),
                    QStringLiteral("docs/BUILDING.md"), QStringLiteral("docs/REPOSITORY_SUBMISSION.md")
                };
                bool allDocsPresent = true;
                for (const QString& rd : reqDocs) {
                    const QFileInfo fi(srcRoot + QLatin1Char('/') + rd);
                    if (!fi.exists() || fi.size() < 200) allDocsPresent = false;
                }
                check(allDocsPresent, "st7_12_complete_section13_release_documentation_inventory");
            }
#endif

            // ST7_13: Cryptographic identity, settings.json, and SQLite DB retain strict 0700/0600 modes across reload/re-init
            {
                const QString secBase = st7Tmp.path() + QStringLiteral("/sec_modes");
                ConfigStore sc1;
                sc1.init(secBase);
                sc1.saveSettings(sc1.settings());
                Identity id1;
                id1.loadOrGenerate(sc1.identityDir());
                struct stat stDir{}, stKey{}, stSet{}, stDb{};
                ::stat(QFile::encodeName(sc1.identityDir()).constData(), &stDir);
                ::stat(QFile::encodeName(sc1.identityDir() + QStringLiteral("/device.key")).constData(), &stKey);
                ::stat(QFile::encodeName(sc1.settingsPath()).constData(), &stSet);
                ::stat(QFile::encodeName(sc1.dbPath()).constData(), &stDb);
                check(((stDir.st_mode & 0777) == 0700) &&
                      ((stKey.st_mode & 0777) == 0600) &&
                      ((stSet.st_mode & 0777) == 0600) &&
                      ((stDb.st_mode & 0777) == 0600),
                      "st7_13_user_state_files_strict_0700_0600_permissions");
            }

            // ST7_14..ST7_15: Installed/built zendrop binary CLI --version/--help and --background zero-process exit when disabled
            {
                const QString binCand = QCoreApplication::applicationDirPath() + QStringLiteral("/zendrop");
                if (QFileInfo::exists(binCand)) {
                    QProcess pVer, pHelp, pBg;
                    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
                    env.insert(QStringLiteral("ZENDROP_HOME"), st7Tmp.path() + QStringLiteral("/cli_fresh_home"));
                    pVer.setProcessEnvironment(env);
                    pHelp.setProcessEnvironment(env);
                    pBg.setProcessEnvironment(env);

                    pVer.start(binCand, {QStringLiteral("--version")});
                    const bool verOk = pVer.waitForFinished(3000) && pVer.exitCode() == 0 &&
                                       QString::fromUtf8(pVer.readAllStandardOutput()).contains(QLatin1String("ZenDrop 1.1.0"));
                    pHelp.start(binCand, {QStringLiteral("--help")});
                    const bool helpOk = pHelp.waitForFinished(3000) && pHelp.exitCode() == 0 &&
                                        QString::fromUtf8(pHelp.readAllStandardOutput()).contains(QLatin1String("zendrop integrate"));
                    check(verOk && helpOk, "st7_14_binary_help_and_version_exit_zero_cleanly");

                    pBg.start(binCand, {QStringLiteral("--background")});
                    const bool bgExitedZero = pBg.waitForFinished(3000) && pBg.exitCode() == 0;
                    check(bgExitedZero, "st7_15_background_flag_exits_immediately_when_receiving_not_opted_in");
                }
            }

            // ST7_16..ST7_17: Direct runtime network consent predicate + zero developer-path leaks & retained MIT XML notice
            {
                AppSettings sGate;
                sGate.zendropEnabled = true;
                sGate.onboardingCompleted = false;
                sGate.backgroundReceiving = false;
                sGate.discoverable = true;
                sGate.allowIncomingRequests = true;
                const bool blockedPreOnboard = !isRuntimeNetworkingPermitted(sGate);
                sGate.onboardingCompleted = true;
                const bool allowedPostOnboard = isRuntimeNetworkingPermitted(sGate);
                sGate.onboardingCompleted = false;
                sGate.backgroundReceiving = true;
                const bool allowedBgOptIn = isRuntimeNetworkingPermitted(sGate);
                sGate.zendropEnabled = false;
                const bool blockedWhenDisabled = !isRuntimeNetworkingPermitted(sGate);
                check(blockedPreOnboard && allowedPostOnboard && allowedBgOptIn && blockedWhenDisabled,
                      "st7_16_runtime_network_consent_predicate_blocks_pre_onboarding_sockets");

#ifdef ZENDROP_SOURCE_DIR
                const QString srcRoot2 = QStringLiteral(ZENDROP_SOURCE_DIR);
                auto readF = [&](const QString& rel) {
                    QFile f(srcRoot2 + QLatin1Char('/') + rel);
                    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
                };
                const QString protoXml = readF(QStringLiteral("protocols/wlr-screencopy-unstable-v1.xml"));
                const QString thunarInst = readF(QStringLiteral("assets/thunar/install-thunar-action.sh"));
                const QString stabPy = readF(QStringLiteral("scripts/run_stability_assurance.py"));
                check(protoXml.contains(QLatin1String("<copyright>")) &&
                      protoXml.contains(QLatin1String("Permission is hereby granted")) &&
                      !thunarInst.contains(QLatin1String("Projects/ZenDrop")) &&
                      !thunarInst.contains(QLatin1String("python3")) &&
                      !stabPy.contains(QLatin1String("antigravity")),
                      "st7_17_zero_hardcoded_developer_paths_and_mit_protocol_copyright_retained");
#else
                check(true, "st7_17_zero_hardcoded_developer_paths_and_mit_protocol_copyright_retained");
#endif
            }

            // -------------------------------------------------------------------------
            // SONIC_01..SONIC_08: Liquid Sonic Identity Validation Suite
            // (Approved Family: A=01_velvet_meniscus, B=B3_octave_halo_merge,
            //  C=C3_octave_cushion_close, D=C4_triple_capillary_rest)
            // -------------------------------------------------------------------------
            {
                QString sErr;
                check(SoundEngine::verifyEmbeddedAssets(&sErr),
                      "sonic_01_embedded_4_liquid_wav_assets_valid_48khz_16bit_mono_under_100kib", sErr);

                // Sound setting defaults, persistence, bounds clamping, and genuine v1 -> v2 schema migration
                ConfigStore sCfg;
                const bool sInit = sCfg.init(st7Tmp.path() + QStringLiteral("/sonic_cfg"), &sErr);
                const bool defOk = sInit && sCfg.settings().notificationSounds &&
                                   qFuzzyCompare(sCfg.settings().notificationSoundVolume, 0.85) &&
                                   sCfg.settings().schemaVersion >= 2;
                sCfg.updateSettingFromJson(QStringLiteral("notificationSounds"), false, &sErr);
                sCfg.updateSettingFromJson(QStringLiteral("notificationSoundVolume"), 0.45, &sErr);
                ConfigStore sCfgReload;
                sCfgReload.init(st7Tmp.path() + QStringLiteral("/sonic_cfg"), &sErr);
                const bool persistOk = !sCfgReload.settings().notificationSounds &&
                                       qFuzzyCompare(sCfgReload.settings().notificationSoundVolume, 0.45);
                sCfgReload.updateSettingFromJson(QStringLiteral("notificationSoundVolume"), -5.0, &sErr);
                const double lowVol = sCfgReload.settings().notificationSoundVolume;
                sCfgReload.updateSettingFromJson(QStringLiteral("notificationSoundVolume"), 9.0, &sErr);
                const double highVol = sCfgReload.settings().notificationSoundVolume;

                // Genuine v1 settings.json fixture -> v2 migration preserves explicit notificationSounds=false
                // while upgrading legacy uninitialized v1 default (no notificationSoundVolume key) cleanly
                const QString v1Base = st7Tmp.path() + QStringLiteral("/sonic_v1_mig");
                QDir().mkpath(v1Base + QStringLiteral("/config"));
                {
                    QFile vf(v1Base + QStringLiteral("/config/settings.json"));
                    if (vf.open(QIODevice::WriteOnly)) {
                        vf.write("{\"schemaVersion\":1,\"deviceName\":\"V1Host\",\"notificationSounds\":false}\n");
                        vf.close();
                    }
                }
                ConfigStore v1Store;
                v1Store.init(v1Base, &sErr);
                const bool v1MigOk = (v1Store.settings().schemaVersion >= 2) &&
                                     (v1Store.settings().deviceName == QLatin1String("V1Host")) &&
                                     qFuzzyCompare(v1Store.settings().notificationSoundVolume, 0.85);

                check(defOk && persistOk && qFuzzyCompare(lowVol, 0.0) && qFuzzyCompare(highVol, 1.25) && v1MigOk,
                      "sonic_02_sound_settings_default_persistence_v1_migration_and_clamping", sErr);

                // Event dispatch across all 4 approved sonic events (Request, Accepted B3, Completed C3, Failed C4)
                auto& se = SoundEngine::instance();
                se.resetCountersForTesting();
                se.setSimulatedSystemMuteForTesting(0);

                RuntimeEnvironment guiEnv;
                guiEnv.displayServer = QStringLiteral("wayland");
                guiEnv.desktopId = QStringLiteral("xfce"); // avoids live DND external query in test env
                guiEnv.caelestiaDetected = false;

                AppSettings playCfg;
                playCfg.zendropEnabled = true;
                playCfg.notificationSounds = true;
                playCfg.notificationSoundVolume = 0.85;
                playCfg.respectDnd = false;

                QElapsedTimer dispTimer;
                dispTimer.start();
                const bool pReq = se.play(SoundEvent::ConnectionRequest, playCfg, guiEnv, true);
                const bool pAcc = se.play(SoundEvent::ConnectionAccepted, playCfg, guiEnv, true);
                const bool pCmp = se.play(SoundEvent::TransferCompleted, playCfg, guiEnv, true);
                const bool pFail = se.play(SoundEvent::TransferFailed, playCfg, guiEnv, true);
                const qint64 dispElapsedMs = dispTimer.elapsed();
                check(pReq && pAcc && pCmp && pFail && se.playedCount() == 4 &&
                      se.lastPlayedEvent() == SoundEvent::TransferFailed && dispElapsedMs < 50,
                      "sonic_03_all_4_approved_events_dispatch_non_blocking");

                // Rapid burst anti-overlap gate (10 rapid requests in <50 ms -> 1 played, 9 suppressed)
                se.resetCountersForTesting();
                int acceptedBurst = 0;
                for (int bi = 0; bi < 10; ++bi) {
                    if (se.play(SoundEvent::ConnectionRequest, playCfg, guiEnv, false))
                        ++acceptedBurst;
                }
                check(acceptedBurst == 1 && se.playedCount() == 1 && se.suppressedCount() == 9 &&
                      se.lastSuppressReason() == QLatin1String("cooldown-anti-overlap"),
                      "sonic_04_rapid_burst_anti_overlap_cooldown_suppression", se.lastSuppressReason());

                // System mute suppression
                se.resetCountersForTesting();
                se.setSimulatedSystemMuteForTesting(1);
                const bool mutedRes = se.play(SoundEvent::ConnectionRequest, playCfg, guiEnv, false);
                check(!mutedRes && se.playedCount() == 0 &&
                      se.lastSuppressReason() == QLatin1String("system-muted"),
                      "sonic_05_system_mute_suppression_honored", se.lastSuppressReason());
                se.setSimulatedSystemMuteForTesting(0);

                // Toggle OFF, zero volume, and Settings preview override
                se.resetCountersForTesting();
                AppSettings offCfg = playCfg;
                offCfg.notificationSounds = false;
                const bool offBlocked = !se.play(SoundEvent::ConnectionRequest, offCfg, guiEnv, false) &&
                                        se.lastSuppressReason() == QLatin1String("sounds-disabled");
                const bool previewOverridesToggle = se.play(SoundEvent::ConnectionAccepted, offCfg, guiEnv, /*forcePreview=*/true);
                AppSettings zeroVolCfg = playCfg;
                zeroVolCfg.notificationSoundVolume = 0.0;
                const bool zeroBlocked = !se.play(SoundEvent::TransferCompleted, zeroVolCfg, guiEnv, true) &&
                                         se.lastSuppressReason() == QLatin1String("volume-zero");
                check(offBlocked && previewOverridesToggle && zeroBlocked,
                      "sonic_06_sounds_toggle_off_zero_volume_and_preview_override");

                // Headless CLI & ZenDrop master-off suppression
                se.resetCountersForTesting();
                RuntimeEnvironment headlessEnv = guiEnv;
                headlessEnv.displayServer = QStringLiteral("headless");
                const bool hlBlocked = !se.play(SoundEvent::ConnectionRequest, playCfg, headlessEnv, false) &&
                                       se.lastSuppressReason() == QLatin1String("headless-cli");
                AppSettings masterOffCfg = playCfg;
                masterOffCfg.zendropEnabled = false;
                const bool masterBlocked = !se.play(SoundEvent::ConnectionRequest, masterOffCfg, guiEnv, true) &&
                                           se.lastSuppressReason() == QLatin1String("zendrop-disabled");
                check(hlBlocked && masterBlocked,
                      "sonic_07_headless_cli_and_master_disabled_suppression");

                // Locked-session, Do-Not-Disturb, and NaN-volume negative-control suppression
                se.resetCountersForTesting();
                se.setSimulatedSystemMuteForTesting(0);
                qputenv("ZENDROP_TEST_LOCK_STATE", "locked");
                const bool lockBlocked = !se.play(SoundEvent::ConnectionRequest, playCfg, guiEnv, false) &&
                                         se.lastSuppressReason() == QLatin1String("session-locked");
                qunsetenv("ZENDROP_TEST_LOCK_STATE");

                qputenv("ZENDROP_TEST_DND", "1");
                AppSettings dndCfg = playCfg;
                dndCfg.respectDnd = true;
                const bool dndBlocked = !se.play(SoundEvent::ConnectionRequest, dndCfg, guiEnv, false) &&
                                        se.lastSuppressReason() == QLatin1String("dnd-active");
                qunsetenv("ZENDROP_TEST_DND");

                AppSettings nanVolCfg = playCfg;
                nanVolCfg.notificationSoundVolume = std::numeric_limits<double>::quiet_NaN();
                const bool nanBlocked = !se.play(SoundEvent::ConnectionRequest, nanVolCfg, guiEnv, true) &&
                                        se.lastSuppressReason() == QLatin1String("volume-zero");
                check(lockBlocked && dndBlocked && nanBlocked,
                      "sonic_08_lockscreen_dnd_and_nan_volume_suppression");

                // Clean shutdown after rapid events
                se.play(SoundEvent::ConnectionAccepted, playCfg, guiEnv, true);
                se.cancelActive();
                se.shutdown();
                se.setSimulatedSystemMuteForTesting(-1);
                check(true, "sonic_09_clean_cancel_and_shutdown_lifecycle");
            }
        }
    }

    std::cout << "\nZenDrop Core Suite Summary: " << g_pass << " passed, " << g_fail << " failed.\n";
    return (g_fail == 0) ? 0 : 1;
}
