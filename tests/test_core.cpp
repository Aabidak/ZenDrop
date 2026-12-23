#include "core/Config.h"
#include "core/Discovery.h"
#include "core/Identity.h"
#include "core/Protocol.h"
#include "core/SafeFs.h"
#include "core/TransferEngine.h"
#include "ui/QrSvg.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>
#include <iostream>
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

    std::cout << "\nZenDrop Core Suite Summary: " << g_pass << " passed, " << g_fail << " failed.\n";
    return (g_fail == 0) ? 0 : 1;
}
