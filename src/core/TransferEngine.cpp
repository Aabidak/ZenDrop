#include "TransferEngine.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <algorithm>
#include <fcntl.h>
#include <openssl/err.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zendrop {

namespace {
// Verify callback: accept self-signed peer certs here so our post-handshake
// Identity::verifyPeerCertificate() validates EC/RSA key strength, validity window,
// X509_verify self-signature, AND SPKI fingerprint pinning strictly!
int zendropSslVerifyCallback(int /*preverify_ok*/, X509_STORE_CTX* ctx) {
    X509* cert = X509_STORE_CTX_get_current_cert(ctx);
    if (!cert) return 0;
    QString fp;
    return Identity::verifyPeerCertificate(cert, &fp) ? 1 : 0;
}

QString formatFileSummary(const QList<TransferFileSpec>& files) {
    if (files.isEmpty()) return QStringLiteral("0 files");
    if (files.size() == 1) return files.first().relativePath;
    return QStringLiteral("%1 (+%2 more)").arg(files.first().relativePath).arg(files.size() - 1);
}
} // namespace

TransferEngine::TransferEngine(Identity* identity, ConfigStore* config, QObject* parent)
    : QObject(parent), m_identity(identity), m_config(config) {}

TransferEngine::~TransferEngine() {
    stopListening();
    const QStringList sids = m_sessions.keys();
    for (const QString& sid : sids)
        cleanupSession(sid, false);
    if (m_serverSslCtx) SSL_CTX_free(m_serverSslCtx);
    if (m_clientSslCtx) SSL_CTX_free(m_clientSslCtx);
}

bool TransferEngine::initSslContexts(QString* errorOut) {
    if (m_serverSslCtx && m_clientSslCtx)
        return true;
    if (!m_identity || !m_identity->isValid()) {
        if (errorOut) *errorOut = QStringLiteral("Device identity is not initialized");
        return false;
    }

    auto buildCtx = [&](const SSL_METHOD* method) -> SSL_CTX* {
        SSL_CTX* ctx = SSL_CTX_new(method);
        if (!ctx) return nullptr;
        // Strict TLS 1.3 minimum protocol version
        if (SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION) != 1) {
            SSL_CTX_free(ctx);
            return nullptr;
        }
        if (SSL_CTX_use_certificate(ctx, m_identity->cert()) != 1 ||
            SSL_CTX_use_PrivateKey(ctx, m_identity->pkey()) != 1 ||
            SSL_CTX_check_private_key(ctx) != 1) {
            SSL_CTX_free(ctx);
            return nullptr;
        }
        // Mutual TLS: ALWAYS require and cryptographically verify peer certificate
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, zendropSslVerifyCallback);
        return ctx;
    };

    m_serverSslCtx = buildCtx(TLS_server_method());
    m_clientSslCtx = buildCtx(TLS_client_method());
    if (!m_serverSslCtx || !m_clientSslCtx) {
        if (errorOut) *errorOut = QStringLiteral("Failed to initialize OpenSSL TLS 1.3 contexts");
        return false;
    }
    return true;
}

bool TransferEngine::startListening(quint16 port, QString* errorOut) {
    if (!initSslContexts(errorOut))
        return false;
    if (m_server && m_server->isListening())
        return true;

    m_server = new QTcpServer(this);
    if (!m_server->listen(QHostAddress::Any, port)) {
        if (errorOut) *errorOut = m_server->errorString();
        m_server->deleteLater();
        m_server = nullptr;
        return false;
    }
    connect(m_server, &QTcpServer::newConnection, this, &TransferEngine::onIncomingTcp);
    return true;
}

void TransferEngine::stopListening() {
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
}

void TransferEngine::stopAllAndClose(const QString& reason) {
    stopListening();
    const QStringList tids = m_transfers.keys();
    for (const QString& tid : tids) {
        auto it = m_transfers.find(tid);
        if (it != m_transfers.end() &&
            (it->status == QLatin1String("active") || it->status == QLatin1String("offered"))) {
            cancelTransfer(tid);
        }
    }
    const QStringList sids = m_sessions.keys();
    for (const QString& sid : sids) {
        auto it = m_sessions.find(sid);
        if (it != m_sessions.end() && it.value()->tlsHandshakeDone) {
            sendTlsFrame(it.value().get(), Protocol::encodeJson(MsgType::Disconnect, QJsonObject{{QStringLiteral("reason"), reason}}));
        }
        cleanupSession(sid, true, true);
    }
}

QString TransferEngine::currentPairToken() {
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (m_pairToken.isEmpty() || now >= m_pairTokenExpiresAt) {
        m_pairToken = Identity::randomHex(16);
        m_pairTokenExpiresAt = now + 300; // 5-minute rotating local pairing token
    }
    return m_pairToken;
}

QString TransferEngine::buildLocalPairQrUri(const QString& localHost) {
    PairQrPayload p;
    p.deviceId = m_identity->deviceId();
    p.fingerprint = m_identity->fingerprint();
    p.displayName = m_config->settings().deviceName;
    p.host = localHost;
    p.port = listenPort();
    p.token = currentPairToken();
    p.protocolVersion = kProtocolVersion;
    return Protocol::encodePairQrUri(p);
}

void TransferEngine::onIncomingTcp() {
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket* sock = m_server->nextPendingConnection();
        if (!sock) continue;

        QString peerAddr = sock->peerAddress().toString();
        if (peerAddr.startsWith(QLatin1String("::ffff:")))
            peerAddr = peerAddr.mid(7);

        // Master ZenDrop On/Off & bounded concurrent session guard (max 32 sessions)
        if (!m_config->settings().zendropEnabled || m_sessions.size() >= 32) {
            sock->disconnectFromHost();
            sock->deleteLater();
            continue;
        }

        // Connection flood protection
        if (!m_rateLimiter.allow(peerAddr)) {
            sock->disconnectFromHost();
            sock->deleteLater();
            continue;
        }

        auto s = std::make_shared<SessionCtx>();
        s->info.sessionId = Identity::randomHex(12);
        s->info.peerHost = peerAddr;
        s->info.peerPort = sock->peerPort();
        s->info.initiator = false;
        s->info.state = QStringLiteral("handshaking");
        s->socket = sock;
        s->ssl = SSL_new(m_serverSslCtx);
        s->rbio = BIO_new(BIO_s_mem());
        s->wbio = BIO_new(BIO_s_mem());
        SSL_set_bio(s->ssl, s->rbio, s->wbio);
        SSL_set_accept_state(s->ssl);

        const QString sid = s->info.sessionId;
        m_sessions.insert(sid, s);
        attachSocketHandlers(sid);
    }
}

QString TransferEngine::connectToPeer(const QString& host,
                                      quint16 port,
                                      const QString& expectedDeviceId,
                                      const QString& expectedFingerprint,
                                      const QString& pairToken,
                                      int previewFileCount,
                                      qint64 previewTotalBytes,
                                      const QStringList& previewFileNames) {
    if (!m_config->settings().zendropEnabled) {
        emit connectionFailed(QString(), QStringLiteral("ZenDrop is currently turned off in Settings"));
        return {};
    }
    QString err;
    if (!initSslContexts(&err)) {
        emit connectionFailed(QString(), err);
        return {};
    }

    auto s = std::make_shared<SessionCtx>();
    s->info.sessionId = Identity::randomHex(12);
    s->info.peerHost = host;
    s->info.peerPort = port;
    s->info.initiator = true;
    s->info.previewFileCount = qBound(0, previewFileCount, kMaxFilesPerTransfer);
    s->info.previewTotalBytes = qBound<qint64>(0, previewTotalBytes, kMaxSingleTransferBytes);
    for (int i = 0; i < qMin(8, previewFileNames.size()); ++i) {
        QString clean;
        if (SafeFs::sanitizeRelativePath(previewFileNames[i], &clean))
            s->info.previewFileNames.append(clean.left(96));
    }
    s->info.state = QStringLiteral("handshaking");
    s->expectedDeviceId = expectedDeviceId;
    s->expectedFingerprint = expectedFingerprint.toLower();
    s->outgoingPairToken = pairToken;

    QTcpSocket* sock = new QTcpSocket(this);
    s->socket = sock;
    s->ssl = SSL_new(m_clientSslCtx);
    s->rbio = BIO_new(BIO_s_mem());
    s->wbio = BIO_new(BIO_s_mem());
    SSL_set_bio(s->ssl, s->rbio, s->wbio);
    SSL_set_connect_state(s->ssl);

    const QString sid = s->info.sessionId;
    m_sessions.insert(sid, s);
    attachSocketHandlers(sid);

    connect(sock, &QTcpSocket::connected, this, [this, sid]() {
        pumpTls(sid);
    });
    sock->connectToHost(host, port);
    return sid;
}

void TransferEngine::attachSocketHandlers(const QString& sid) {
    auto it = m_sessions.find(sid);
    if (it == m_sessions.end()) return;
    QTcpSocket* sock = it.value()->socket;

    connect(sock, &QTcpSocket::readyRead, this, [this, sid]() {
        auto sIt = m_sessions.find(sid);
        if (sIt == m_sessions.end() || !sIt.value()->socket) return;
        const QByteArray encrypted = sIt.value()->socket->readAll();
        if (!encrypted.isEmpty())
            BIO_write(sIt.value()->rbio, encrypted.constData(), static_cast<int>(encrypted.size()));
        pumpTls(sid);
    });

    connect(sock, &QTcpSocket::bytesWritten, this, [this, sid](qint64) {
        // Drive bounded streaming chunk pump on backpressure availability
        for (auto stIt = m_sendCtxs.begin(); stIt != m_sendCtxs.end(); ++stIt) {
            if (stIt.value()->sessionId == sid && !stIt.value()->awaitingDecision)
                pumpNextSendChunk(stIt.key());
        }
    });

    connect(sock, &QTcpSocket::errorOccurred, this, [this, sid](QAbstractSocket::SocketError) {
        auto sIt = m_sessions.find(sid);
        if (sIt == m_sessions.end() || sIt.value()->closing) return;
        const QString msg = sIt.value()->socket ? sIt.value()->socket->errorString() : QStringLiteral("Socket error");
        failSession(sIt.value().get(), msg);
    });

    connect(sock, &QTcpSocket::disconnected, this, [this, sid]() {
        cleanupSession(sid, true);
    });
}

void TransferEngine::flushBioWrite(SessionCtx* s) {
    if (!s || !s->socket || !s->wbio) return;
    char buf[32768];
    int pending = 0;
    while ((pending = BIO_pending(s->wbio)) > 0) {
        int n = BIO_read(s->wbio, buf, std::min(pending, static_cast<int>(sizeof(buf))));
        if (n > 0)
            s->socket->write(buf, n);
        else
            break;
    }
}

void TransferEngine::pumpTls(const QString& sid) {
    auto it = m_sessions.find(sid);
    if (it == m_sessions.end()) return;
    auto s = it.value();
    if (!s->ssl || s->closing) return;

    if (!s->tlsHandshakeDone) {
        const int ret = SSL_do_handshake(s->ssl);
        flushBioWrite(s.get());
        if (ret == 1) {
            s->tlsHandshakeDone = true;
            onTlsHandshakeEstablished(s.get());
            // Fall through in case app data arrived alongside Finished
        } else {
            const int err = SSL_get_error(s->ssl, ret);
            if (err != SSL_ERROR_WANT_READ && err != SSL_ERROR_WANT_WRITE) {
                failSession(s.get(), QStringLiteral("TLS 1.3 handshake or peer certificate verification failed"));
                return;
            }
            return;
        }
    }

    char plain[65536];
    while (m_sessions.contains(sid) && !s->closing) {
        const int n = SSL_read(s->ssl, plain, sizeof(plain));
        flushBioWrite(s.get());
        if (n > 0) {
            if (s->readBuf.size() + n > static_cast<qsizetype>(kMaxChunkFrameBytes + 65536)) {
                failSession(s.get(), QStringLiteral("Decrypted frame buffer exceeded safe memory bound"));
                break;
            }
            s->readBuf.append(plain, n);
            processDecryptedBuffer(s.get());
        } else {
            const int err = SSL_get_error(s->ssl, n);
            if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE)
                break;
            if (err == SSL_ERROR_ZERO_RETURN) {
                cleanupSession(sid, true);
            } else {
                failSession(s.get(), QStringLiteral("Encrypted session terminated unexpectedly"));
            }
            break;
        }
    }
}

void TransferEngine::sendTlsFrame(SessionCtx* s, const QByteArray& rawFrame) {
    if (!s || !s->ssl || !s->tlsHandshakeDone || s->closing) return;
    int written = 0;
    while (written < rawFrame.size()) {
        const int n = SSL_write(s->ssl, rawFrame.constData() + written, rawFrame.size() - written);
        flushBioWrite(s);
        if (n <= 0)
            break;
        written += n;
    }
}

void TransferEngine::onTlsHandshakeEstablished(SessionCtx* s) {
    X509* peerCert = SSL_get1_peer_certificate(s->ssl);
    QString peerFp;
    QString certErr;
    const bool validCert = Identity::verifyPeerCertificate(peerCert, &peerFp, &certErr);
    if (peerCert) X509_free(peerCert);

    if (!validCert) {
        failSession(s, certErr.isEmpty() ? QStringLiteral("Peer certificate invalid") : certErr);
        return;
    }

    const QString peerId = peerFp.left(32);

    // Impersonation resistance #1: if caller pinned an expected fingerprint (QR or trusted target), verify strictly!
    if (!s->expectedFingerprint.isEmpty() && peerFp.compare(s->expectedFingerprint, Qt::CaseInsensitive) != 0) {
        failSession(s, QStringLiteral("Peer certificate fingerprint mismatch — potential device impersonation blocked"));
        return;
    }
    if (!s->expectedDeviceId.isEmpty() && !s->expectedDeviceId.startsWith(QLatin1String("manual-")) &&
        peerId.compare(s->expectedDeviceId, Qt::CaseInsensitive) != 0) {
        failSession(s, QStringLiteral("Peer device ID does not match authenticated TLS certificate"));
        return;
    }

    // Impersonation resistance #2: verify against pinned trust DB!
    TrustedPeer pinned;
    if (m_config->findTrustedById(peerId, &pinned)) {
        if (pinned.fingerprint.compare(peerFp, Qt::CaseInsensitive) != 0) {
            failSession(s, QStringLiteral("Pinned trusted device fingerprint changed — connection blocked"));
            return;
        }
        s->info.trusted = true;
    }

    s->info.peerDeviceId = peerId;
    s->info.peerFingerprint = peerFp;
    s->info.peerShortFingerprint = QStringLiteral("%1-%2-%3-%4")
        .arg(peerFp.mid(0, 4).toUpper(), peerFp.mid(4, 4).toUpper(),
             peerFp.mid(8, 4).toUpper(), peerFp.mid(12, 4).toUpper());

    // Derive RFC 8446 TLS 1.3 exporter-bound 6-digit SAS code
    unsigned char exporterBuf[32];
    if (SSL_export_keying_material(s->ssl, exporterBuf, sizeof(exporterBuf),
                                   "EXPORTER-zendrop-sas-v1", 23, nullptr, 0, 0) != 1) {
        failSession(s, QStringLiteral("Failed to derive TLS 1.3 SAS exporter material"));
        return;
    }
    QByteArray exporter(reinterpret_cast<const char*>(exporterBuf), sizeof(exporterBuf));
    s->info.sasCode = Identity::deriveSasCode(exporter, m_identity->fingerprint(), peerFp);
    OPENSSL_cleanse(exporterBuf, sizeof(exporterBuf));
    OPENSSL_cleanse(exporter.data(), static_cast<size_t>(exporter.size()));

    // Client initiates authenticated Hello
    if (s->info.initiator) {
        s->localNonce = Identity::randomHex(16);
        QJsonObject hello;
        hello[QStringLiteral("device_id")] = m_identity->deviceId();
        hello[QStringLiteral("display_name")] = m_config->settings().deviceName;
        hello[QStringLiteral("avatar_id")] = m_config->settings().avatarId;
        hello[QStringLiteral("nonce")] = s->localNonce;
        hello[QStringLiteral("timestamp")] = QDateTime::currentSecsSinceEpoch();
        if (!s->outgoingPairToken.isEmpty())
            hello[QStringLiteral("pair_token")] = s->outgoingPairToken;
        sendTlsFrame(s, Protocol::encodeJson(MsgType::Hello, hello));
    }
}

void TransferEngine::processDecryptedBuffer(SessionCtx* s) {
    while (s && !s->closing) {
        Frame frame;
        QString err;
        const auto st = Protocol::tryDecodeFrame(s->readBuf, &frame, &err);
        if (st == Protocol::DecodeStatus::NeedMoreData)
            break;
        if (st != Protocol::DecodeStatus::Ok) {
            QJsonObject eo{{QStringLiteral("code"), QStringLiteral("PROTOCOL_ERROR")}, {QStringLiteral("message"), err}};
            sendTlsFrame(s, Protocol::encodeJson(MsgType::Error, eo));
            failSession(s, err);
            return;
        }
        handleFrame(s, frame);
    }
}

void TransferEngine::handleFrame(SessionCtx* s, const Frame& frame) {
    if (frame.type == MsgType::ChunkData) {
        if (s->info.state != QLatin1String("connected")) {
            failSession(s, QStringLiteral("Unauthorized data chunk before session authorization"));
            return;
        }
        handleChunkData(s, frame.payload);
        return;
    }

    QJsonObject obj;
    QString err;
    if (!Protocol::parseJsonPayload(frame.payload, &obj, &err)) {
        failSession(s, err);
        return;
    }

    switch (frame.type) {
    case MsgType::Hello:
        handleHello(s, obj, false);
        break;
    case MsgType::HelloAck:
        handleHello(s, obj, true);
        break;
    case MsgType::ConnectRequest:
        handleConnectRequest(s, obj);
        break;
    case MsgType::ConnectDecision:
        handleConnectDecision(s, obj);
        break;
    case MsgType::SessionConfirmed:
        handleSessionConfirmed(s, obj);
        break;
    case MsgType::TransferOffer:
        handleTransferOffer(s, obj);
        break;
    case MsgType::TransferDecision:
        handleTransferDecision(s, obj);
        break;
    case MsgType::FileComplete:
        handleFileComplete(s, obj);
        break;
    case MsgType::TransferComplete:
        handleTransferComplete(s, obj);
        break;
    case MsgType::TransferCancel:
        handleTransferCancel(s, obj);
        break;
    case MsgType::FileRequest:
        handleFileRequest(s, obj);
        break;
    case MsgType::Ping:
        sendTlsFrame(s, Protocol::encodeJson(MsgType::Pong, QJsonObject{{QStringLiteral("ts"), QDateTime::currentSecsSinceEpoch()}}));
        break;
    case MsgType::Pong:
        break;
    case MsgType::Disconnect: {
        const QString reason = obj.value(QStringLiteral("reason")).toString(QStringLiteral("Cancelled by peer"));
        if (s->info.state == QLatin1String("pending")) {
            s->info.state = QStringLiteral("rejected");
            const QString sid = s->info.sessionId;
            const QString pname = s->info.peerDisplayName;
            emit connectionRejected(sid, pname, reason);
            cleanupSession(sid, false);
        } else {
            cleanupSession(s->info.sessionId, true);
        }
        break;
    }
    case MsgType::Error:
        failSession(s, obj.value(QStringLiteral("message")).toString(QStringLiteral("Peer reported protocol error")));
        break;
    default:
        failSession(s, QStringLiteral("Unexpected message type"));
        break;
    }
}

void TransferEngine::handleHello(SessionCtx* s, const QJsonObject& o, bool isAck) {
    const QString claimedId = o.value(QStringLiteral("device_id")).toString();
    const QString nonce = o.value(QStringLiteral("nonce")).toString();
    const qint64 ts = o.value(QStringLiteral("timestamp")).toInteger(0);

    // Claimed device_id MUST match TLS-authenticated SPKI fingerprint!
    if (claimedId.compare(s->info.peerDeviceId, Qt::CaseInsensitive) != 0) {
        failSession(s, QStringLiteral("Claimed identity does not match authenticated certificate"));
        return;
    }
    if (!m_replayGuard.accept(nonce, ts)) {
        failSession(s, QStringLiteral("Replay or stale timestamp detected in handshake"));
        return;
    }

    s->info.peerDisplayName = o.value(QStringLiteral("display_name")).toString(QStringLiteral("ZenDrop Device")).trimmed().left(48);
    if (s->info.peerDisplayName.isEmpty())
        s->info.peerDisplayName = QStringLiteral("ZenDrop Device");
    s->info.peerAvatarId = o.value(QStringLiteral("avatar_id")).toString(QStringLiteral("wave"));

    if (!isAck) {
        // Server received Hello -> check hidden-trusted-only policy & QR token
        const AppSettings cfg = m_config->settings();
        const QString tok = o.value(QStringLiteral("pair_token")).toString();
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (!tok.isEmpty() && !m_pairToken.isEmpty() && now < m_pairTokenExpiresAt && tok == m_pairToken)
            s->info.qrVerified = true;

        if (cfg.hiddenTrustedOnly && !s->info.trusted && !s->info.qrVerified) {
            sendTlsFrame(s, Protocol::encodeJson(MsgType::Error, QJsonObject{{QStringLiteral("message"), QStringLiteral("Peer only accepts trusted devices")}}));
            failSession(s, QStringLiteral("Rejected untrusted peer (hidden trusted-only mode)"));
            return;
        }

        s->helloDone = true;
        QJsonObject ack;
        ack[QStringLiteral("device_id")] = m_identity->deviceId();
        ack[QStringLiteral("display_name")] = cfg.deviceName;
        ack[QStringLiteral("avatar_id")] = cfg.avatarId;
        ack[QStringLiteral("nonce")] = Identity::randomHex(16);
        ack[QStringLiteral("timestamp")] = QDateTime::currentSecsSinceEpoch();
        sendTlsFrame(s, Protocol::encodeJson(MsgType::HelloAck, ack));
    } else {
        // Client received HelloAck -> immediately send ConnectRequest (with metadata-only file preview if staged; ZERO file content bytes!)
        s->helloDone = true;
        s->info.state = QStringLiteral("pending");
        QJsonObject req;
        req[QStringLiteral("purpose")] = QStringLiteral("share_session");
        req[QStringLiteral("timestamp")] = QDateTime::currentSecsSinceEpoch();
        if (s->info.previewFileCount > 0) {
            req[QStringLiteral("preview_file_count")] = s->info.previewFileCount;
            req[QStringLiteral("preview_total_bytes")] = s->info.previewTotalBytes;
            QJsonArray pArr;
            for (const QString& fn : std::as_const(s->info.previewFileNames))
                pArr.append(fn);
            req[QStringLiteral("preview_files")] = pArr;
        }
        sendTlsFrame(s, Protocol::encodeJson(MsgType::ConnectRequest, req));
    }
}

void TransferEngine::handleConnectRequest(SessionCtx* s, const QJsonObject& o) {
    if (!s->helloDone || s->info.initiator) {
        failSession(s, QStringLiteral("Unauthorized connection request state"));
        return;
    }

    const AppSettings cfg = m_config->settings();
    if (!cfg.zendropEnabled || !cfg.allowIncomingRequests) {
        QJsonObject dec{
            {QStringLiteral("accepted"), false},
            {QStringLiteral("reason"), QStringLiteral("Receiver is currently not accepting incoming requests")}
        };
        sendTlsFrame(s, Protocol::encodeJson(MsgType::ConnectDecision, dec));
        s->info.state = QStringLiteral("rejected");
        cleanupSession(s->info.sessionId, false, true);
        return;
    }

    // Sanitize optional metadata-only file preview (zero file bytes transmitted before explicit approval)
    const int pCount = o.value(QStringLiteral("preview_file_count")).toInt(0);
    const qint64 pBytes = o.value(QStringLiteral("preview_total_bytes")).toInteger(0);
    if (pCount > 0 && pCount <= kMaxFilesPerTransfer && pBytes >= 0 && pBytes <= kMaxSingleTransferBytes) {
        s->info.previewFileCount = pCount;
        s->info.previewTotalBytes = pBytes;
        const QJsonArray pArr = o.value(QStringLiteral("preview_files")).toArray();
        for (int i = 0; i < qMin<qsizetype>(8, pArr.size()); ++i) {
            QString clean;
            if (SafeFs::sanitizeRelativePath(pArr[i].toString(), &clean))
                s->info.previewFileNames.append(clean.left(96));
        }
    }

    s->info.state = QStringLiteral("pending");
    const QString sid = s->info.sessionId;

    // Expiring unanswered request guard (45s default)
    s->expiryTimer = new QTimer(this);
    s->expiryTimer->setSingleShot(true);
    s->expiryTimer->setInterval(m_requestExpiryMs);
    connect(s->expiryTimer, &QTimer::timeout, this, [this, sid]() {
        auto it = m_sessions.find(sid);
        if (it != m_sessions.end() && it.value()->info.state == QLatin1String("pending")) {
            QJsonObject dec{{QStringLiteral("accepted"), false}, {QStringLiteral("reason"), QStringLiteral("Connection request expired")}};
            sendTlsFrame(it.value().get(), Protocol::encodeJson(MsgType::ConnectDecision, dec));
            const QString pname = it.value()->info.peerDisplayName;
            it.value()->info.state = QStringLiteral("rejected");
            emit connectionRejected(sid, pname, QStringLiteral("Request expired"));
            cleanupSession(sid, false, true);
        }
    });
    s->expiryTimer->start();

    emit incomingConnectionRequest(s->info);
}

void TransferEngine::acceptConnection(const QString& sessionId, bool trustPeer, bool approvePreviewedTransfer) {
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end() || it.value()->info.state != QLatin1String("pending") || it.value()->info.initiator)
        return;
    auto s = it.value();
    if (s->expiryTimer) s->expiryTimer->stop();

    if (approvePreviewedTransfer && s->info.previewFileCount > 0) {
        s->singleUsePreviewApproved = true;
        s->approvedPreviewCount = s->info.previewFileCount;
        s->approvedPreviewBytes = s->info.previewTotalBytes;
        s->approvedPreviewNames = s->info.previewFileNames;
    }

    if (trustPeer || s->info.trusted) {
        TrustedPeer tp;
        m_config->findTrustedById(s->info.peerDeviceId, &tp);
        tp.deviceId = s->info.peerDeviceId;
        tp.fingerprint = s->info.peerFingerprint;
        tp.displayName = s->info.peerDisplayName;
        tp.avatarId = s->info.peerAvatarId;
        if (tp.addedAt <= 0)
            tp.addedAt = QDateTime::currentSecsSinceEpoch();
        tp.lastSeen = QDateTime::currentSecsSinceEpoch();
        m_config->upsertTrustedPeer(tp);
        s->info.trusted = true;
    }

    QJsonObject dec{{QStringLiteral("accepted"), true}, {QStringLiteral("trusted"), s->info.trusted}};
    sendTlsFrame(s.get(), Protocol::encodeJson(MsgType::ConnectDecision, dec));
}

void TransferEngine::declineConnection(const QString& sessionId) {
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) return;
    auto s = it.value();
    if (s->expiryTimer) s->expiryTimer->stop();
    QJsonObject dec{{QStringLiteral("accepted"), false}, {QStringLiteral("reason"), QStringLiteral("Declined by user")}};
    sendTlsFrame(s.get(), Protocol::encodeJson(MsgType::ConnectDecision, dec));
    s->info.state = QStringLiteral("rejected");
    const QString pname = s->info.peerDisplayName;
    emit connectionRejected(sessionId, pname, QStringLiteral("Declined"));
    cleanupSession(sessionId, false, true);
}

void TransferEngine::cancelPendingConnection(const QString& sessionId) {
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) return;
    auto s = it.value();
    sendTlsFrame(s.get(), Protocol::encodeJson(MsgType::Disconnect, QJsonObject{{QStringLiteral("reason"), QStringLiteral("Cancelled by sender")}}));
    const QString pname = s->info.peerDisplayName;
    emit connectionRejected(sessionId, pname, QStringLiteral("Cancelled"));
    cleanupSession(sessionId, false, true);
}

void TransferEngine::handleConnectDecision(SessionCtx* s, const QJsonObject& o) {
    if (!s->info.initiator || s->info.state != QLatin1String("pending")) {
        failSession(s, QStringLiteral("Unexpected ConnectDecision"));
        return;
    }
    const bool accepted = o.value(QStringLiteral("accepted")).toBool(false);
    if (!accepted) {
        const QString reason = o.value(QStringLiteral("reason")).toString(QStringLiteral("Declined by peer"));
        s->info.state = QStringLiteral("rejected");
        emit connectionRejected(s->info.sessionId, s->info.peerDisplayName, reason);
        cleanupSession(s->info.sessionId, false);
        return;
    }

    // Genuine authenticated confirmation: send SessionConfirmed so BOTH ends trigger synchronized confirmation wave!
    s->info.state = QStringLiteral("connected");
    sendTlsFrame(s, Protocol::encodeJson(MsgType::SessionConfirmed, QJsonObject{{QStringLiteral("ts"), QDateTime::currentSecsSinceEpoch()}}));
    emit connectionConfirmed(s->info);
}

void TransferEngine::handleSessionConfirmed(SessionCtx* s, const QJsonObject& /*o*/) {
    if (s->info.initiator || s->info.state != QLatin1String("pending"))
        return;
    s->info.state = QStringLiteral("connected");
    emit connectionConfirmed(s->info);
}

void TransferEngine::disconnectSession(const QString& sessionId) {
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) return;
    sendTlsFrame(it.value().get(), Protocol::encodeJson(MsgType::Disconnect, QJsonObject{{QStringLiteral("reason"), QStringLiteral("User disconnected")}}));
    cleanupSession(sessionId, true, true);
}

QString TransferEngine::sendFiles(const QString& sessionId, const QStringList& localPaths, QString* errorOut) {
    auto sIt = m_sessions.find(sessionId);
    if (sIt == m_sessions.end() || sIt.value()->info.state != QLatin1String("connected")) {
        if (errorOut) *errorOut = QStringLiteral("No active authorized session");
        return {};
    }

    QList<SafeFileCandidate> candidates;
    qint64 totalBytes = 0;
    if (!SafeFs::collectLocalSelection(localPaths, &candidates, &totalBytes, errorOut))
        return {};

    // Compute authentic streaming SHA-256 for every selected file
    TransferState ts;
    ts.transferId = Identity::randomHex(12);
    ts.sessionId = sessionId;
    ts.direction = QStringLiteral("send");
    ts.peerDeviceId = sIt.value()->info.peerDeviceId;
    ts.peerName = sIt.value()->info.peerDisplayName;
    ts.status = QStringLiteral("offered");
    ts.totalBytes = totalBytes;
    ts.createdAt = QDateTime::currentSecsSinceEpoch();

    QJsonArray filesArr;
    for (const auto& c : candidates) {
        QString hashErr;
        const QString digest = SafeFs::computeFileSha256(c.absolutePath, -1, &hashErr);
        if (digest.isEmpty()) {
            if (errorOut) *errorOut = hashErr;
            return {};
        }
        TransferFileSpec spec;
        spec.relativePath = c.relativePath;
        spec.localSourcePath = c.absolutePath;
        spec.size = c.size;
        spec.sha256 = digest;
        ts.files.append(spec);

        QJsonObject fo;
        fo[QStringLiteral("rel_path")] = spec.relativePath;
        fo[QStringLiteral("size")] = spec.size;
        fo[QStringLiteral("sha256")] = spec.sha256;
        filesArr.append(fo);
    }

    auto sctx = std::make_shared<ActiveSendCtx>();
    sctx->transferId = ts.transferId;
    sctx->sessionId = sessionId;
    sctx->awaitingDecision = true;

    m_transfers.insert(ts.transferId, ts);
    m_sendCtxs.insert(ts.transferId, sctx);

    QJsonObject offer;
    offer[QStringLiteral("transfer_id")] = ts.transferId;
    offer[QStringLiteral("total_bytes")] = ts.totalBytes;
    offer[QStringLiteral("files")] = filesArr;
    sendTlsFrame(sIt.value().get(), Protocol::encodeJson(MsgType::TransferOffer, offer));

    emit transferUpdated(ts);
    return ts.transferId;
}

void TransferEngine::handleTransferOffer(SessionCtx* s, const QJsonObject& o) {
    if (s->info.state != QLatin1String("connected")) {
        failSession(s, QStringLiteral("Unauthorized transfer offer on unauthenticated session"));
        return;
    }

    const QString tid = o.value(QStringLiteral("transfer_id")).toString();
    const QJsonArray filesArr = o.value(QStringLiteral("files")).toArray();
    if (tid.size() < 8 || tid.size() > 64 || filesArr.isEmpty() || filesArr.size() > kMaxFilesPerTransfer) {
        sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferDecision, QJsonObject{
            {QStringLiteral("transfer_id"), tid}, {QStringLiteral("accepted"), false},
            {QStringLiteral("reason"), QStringLiteral("Invalid or oversized file manifest")}
        }));
        return;
    }

    const AppSettings cfg = m_config->settings();
    TransferState ts;
    ts.transferId = tid;
    ts.sessionId = s->info.sessionId;
    ts.direction = QStringLiteral("receive");
    ts.peerDeviceId = s->info.peerDeviceId;
    ts.peerName = s->info.peerDisplayName;
    ts.status = QStringLiteral("offered");
    ts.createdAt = QDateTime::currentSecsSinceEpoch();

    qint64 totalBytes = 0;
    const QString tmpBase = cfg.receiveDir + QStringLiteral("/.zendrop-tmp");

    for (int i = 0; i < filesArr.size(); ++i) {
        const QJsonObject fo = filesArr[i].toObject();
        const QString rawRel = fo.value(QStringLiteral("rel_path")).toString();
        const qint64 sz = fo.value(QStringLiteral("size")).toInteger(-1);
        const QString sha = fo.value(QStringLiteral("sha256")).toString().toLower();

        QString cleanRel;
        QString destErr;
        if (!SafeFs::sanitizeRelativePath(rawRel, &cleanRel, &destErr) ||
            sz < 0 || sz > kMaxSingleTransferBytes ||
            totalBytes > (kMaxSingleTransferBytes - sz) ||
            sha.size() != 64) {
            sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferDecision, QJsonObject{
                {QStringLiteral("transfer_id"), tid}, {QStringLiteral("accepted"), false},
                {QStringLiteral("reason"), destErr.isEmpty() ? QStringLiteral("Invalid or oversized file entry metadata") : destErr}
            }));
            return;
        }

        // Verify safe destination containment & zero symlinks BEFORE offering
        QString fullDest;
        if (!SafeFs::resolveSafeDestination(cfg.receiveDir, cleanRel, &fullDest, &destErr)) {
            sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferDecision, QJsonObject{
                {QStringLiteral("transfer_id"), tid}, {QStringLiteral("accepted"), false},
                {QStringLiteral("reason"), destErr}
            }));
            return;
        }

        TransferFileSpec spec;
        spec.relativePath = cleanRel;
        spec.size = sz;
        spec.sha256 = sha;
        spec.finalPath = fullDest;
        // Bind partial resume file strictly to authenticated sender fingerprint + expected SHA-256!
        const QString resumeKey = QStringLiteral("%1_%2_%3")
            .arg(s->info.peerDeviceId.left(12), sha.left(16)).arg(i);
        spec.partPath = tmpBase + QLatin1Char('/') + resumeKey + QStringLiteral(".part");

        // Detect valid partial data for verified resume
        const QFileInfo pfi(spec.partPath);
        if (pfi.exists() && pfi.isFile() && !pfi.isSymLink() && pfi.size() > 0 && pfi.size() < spec.size) {
            const QString prefixHash = SafeFs::computeFileSha256(spec.partPath, pfi.size());
            if (prefixHash.size() == 64) {
                spec.resumeOffset = pfi.size();
                spec.resumePrefixSha256 = prefixHash;
            }
        }

        ts.files.append(spec);
        totalBytes += sz;
    }

    ts.totalBytes = totalBytes;
    ts.primaryDestPath = cfg.receiveDir;

    // Pre-check disk space cleanly (T34)
    qint64 avail = 0;
    if (!SafeFs::checkDiskSpace(cfg.receiveDir, totalBytes, &avail)) {
        const QString msg = QStringLiteral("Insufficient disk space in receiving directory");
        ts.status = QStringLiteral("failed");
        ts.errorMessage = msg;
        sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferDecision, QJsonObject{
            {QStringLiteral("transfer_id"), tid}, {QStringLiteral("accepted"), false}, {QStringLiteral("reason"), msg}
        }));
        finalizeTransferHistory(ts);
        emit transferFailed(ts);
        return;
    }

    m_transfers.insert(tid, ts);

    // 1. Single-use pre-approval check: ONLY if receiver already explicitly clicked Accept on the incoming
    //    connection request card showing this exact file count, exact total byte count, and exact file names
    //    (blocks any bait-and-switch manifest substitution automatically!).
    if (s->singleUsePreviewApproved) {
        s->singleUsePreviewApproved = false;
        bool exactMatch = (ts.files.size() == s->approvedPreviewCount &&
                           ts.totalBytes == s->approvedPreviewBytes &&
                           !s->approvedPreviewNames.isEmpty() &&
                           s->approvedPreviewNames.size() == qMin<qsizetype>(8, ts.files.size()));
        for (int i = 0; exactMatch && i < s->approvedPreviewNames.size(); ++i) {
            if (ts.files[i].relativePath.left(96) != s->approvedPreviewNames[i])
                exactMatch = false;
        }
        if (exactMatch) {
            acceptTransfer(tid);
            return;
        }
    }

    // 2. Auto-accept ONLY if receiver explicitly disabled requireTransferConfirm AND peer is trusted with autoAcceptTransfers
    TrustedPeer tp;
    if (!cfg.requireTransferConfirm && s->info.trusted &&
        m_config->findTrustedById(s->info.peerDeviceId, &tp) && tp.autoAcceptTransfers) {
        acceptTransfer(tid);
        return;
    }

    // 3. Secondary explicit transfer consent required -> emit offered state to UI/CLI
    emit incomingTransferOffer(ts);
}

void TransferEngine::acceptTransfer(const QString& transferId, const QString& conflictPolicyOverride) {
    auto tIt = m_transfers.find(transferId);
    if (tIt == m_transfers.end() || tIt->direction != QLatin1String("receive") || tIt->status != QLatin1String("offered"))
        return;
    auto sIt = m_sessions.find(tIt->sessionId);
    if (sIt == m_sessions.end() || sIt.value()->info.state != QLatin1String("connected"))
        return;

    const AppSettings cfg = m_config->settings();
    const QString tmpBase = cfg.receiveDir + QStringLiteral("/.zendrop-tmp");
    if (!QDir().mkpath(tmpBase)) {
        tIt->status = QStringLiteral("failed");
        tIt->errorMessage = QStringLiteral("Cannot create temporary transfer directory (permission or read-only filesystem)");
        sendTlsFrame(sIt.value().get(), Protocol::encodeJson(MsgType::TransferDecision, QJsonObject{
            {QStringLiteral("transfer_id"), transferId}, {QStringLiteral("accepted"), false}, {QStringLiteral("reason"), tIt->errorMessage}
        }));
        finalizeTransferHistory(*tIt);
        emit transferFailed(*tIt);
        return;
    }
    ::chmod(QFile::encodeName(tmpBase).constData(), 0700);

    auto rctx = std::make_shared<ActiveRecvCtx>();
    rctx->transferId = transferId;
    rctx->sessionId = tIt->sessionId;
    rctx->conflictPolicy = conflictPolicyOverride.isEmpty() ? cfg.conflictPolicy : conflictPolicyOverride;
    rctx->speedClock.start();
    m_recvCtxs.insert(transferId, rctx);

    tIt->status = QStringLiteral("active");

    QJsonArray resumeArr;
    for (int i = 0; i < tIt->files.size(); ++i) {
        const auto& f = tIt->files[i];
        QJsonObject ro;
        ro[QStringLiteral("index")] = i;
        ro[QStringLiteral("offset")] = f.resumeOffset;
        ro[QStringLiteral("prefix_sha256")] = f.resumePrefixSha256;
        resumeArr.append(ro);
    }

    sendTlsFrame(sIt.value().get(), Protocol::encodeJson(MsgType::TransferDecision, QJsonObject{
        {QStringLiteral("transfer_id"), transferId},
        {QStringLiteral("accepted"), true},
        {QStringLiteral("resume"), resumeArr}
    }));
    emit transferUpdated(*tIt);
}

void TransferEngine::declineTransfer(const QString& transferId) {
    auto tIt = m_transfers.find(transferId);
    if (tIt == m_transfers.end()) return;
    auto sIt = m_sessions.find(tIt->sessionId);
    if (sIt != m_sessions.end()) {
        sendTlsFrame(sIt.value().get(), Protocol::encodeJson(MsgType::TransferDecision, QJsonObject{
            {QStringLiteral("transfer_id"), transferId},
            {QStringLiteral("accepted"), false},
            {QStringLiteral("reason"), QStringLiteral("Declined by receiver")}
        }));
    }
    tIt->status = QStringLiteral("rejected");
    finalizeTransferHistory(*tIt);
    emit transferUpdated(*tIt);
}

void TransferEngine::handleTransferDecision(SessionCtx* s, const QJsonObject& o) {
    const QString tid = o.value(QStringLiteral("transfer_id")).toString();
    auto tIt = m_transfers.find(tid);
    auto scIt = m_sendCtxs.find(tid);
    if (tIt == m_transfers.end() || scIt == m_sendCtxs.end()) return;

    const bool accepted = o.value(QStringLiteral("accepted")).toBool(false);
    if (!accepted) {
        tIt->status = QStringLiteral("rejected");
        tIt->errorMessage = o.value(QStringLiteral("reason")).toString(QStringLiteral("Transfer declined"));
        finalizeTransferHistory(*tIt);
        m_sendCtxs.erase(scIt);
        emit transferFailed(*tIt);
        return;
    }

    // Verify receiver's proposed resume offsets cryptographically against local source prefix SHA-256!
    const QJsonArray resumeArr = o.value(QStringLiteral("resume")).toArray();
    qint64 resumedBytes = 0;
    for (const QJsonValue& v : resumeArr) {
        const QJsonObject ro = v.toObject();
        const int idx = ro.value(QStringLiteral("index")).toInt(-1);
        const qint64 off = ro.value(QStringLiteral("offset")).toInteger(0);
        const QString recvPrefixHash = ro.value(QStringLiteral("prefix_sha256")).toString().toLower();
        if (idx >= 0 && idx < tIt->files.size() && off > 0 && off < tIt->files[idx].size && recvPrefixHash.size() == 64) {
            const QString localPrefixHash = SafeFs::computeFileSha256(tIt->files[idx].localSourcePath, off);
            if (localPrefixHash == recvPrefixHash) {
                tIt->files[idx].resumeOffset = off;
                resumedBytes += off;
            } else {
                // Mismatched partial content rejected -> restart cleanly from offset 0!
                tIt->files[idx].resumeOffset = 0;
            }
        }
    }

    tIt->status = QStringLiteral("active");
    tIt->transferredBytes = resumedBytes;
    tIt->currentFileIndex = 0;
    scIt.value()->awaitingDecision = false;
    scIt.value()->speedClock.start();
    emit transferUpdated(*tIt);
    Q_UNUSED(s);
    pumpNextSendChunk(tid);
}

void TransferEngine::closeSendFd(ActiveSendCtx* sctx) {
    if (!sctx) return;
    if (sctx->fd >= 0) {
        ::close(sctx->fd);
        sctx->fd = -1;
    }
    if (sctx->throttleTimer) {
        sctx->throttleTimer->stop();
        sctx->throttleTimer->deleteLater();
        sctx->throttleTimer = nullptr;
    }
}

void TransferEngine::pumpNextSendChunk(const QString& transferId) {
    auto tIt = m_transfers.find(transferId);
    auto scIt = m_sendCtxs.find(transferId);
    if (tIt == m_transfers.end() || scIt == m_sendCtxs.end()) return;
    if (tIt->status != QLatin1String("active")) return;

    auto sIt = m_sessions.find(tIt->sessionId);
    if (sIt == m_sessions.end() || !sIt.value()->socket) return;
    auto s = sIt.value();
    auto sctx = scIt.value();

    // Respect socket backpressure (bounded <= 512 KiB in-flight socket buffer -> low constant RAM!)
    if (s->socket->bytesToWrite() > 512 * 1024)
        return;

    // Optional bandwidth limiter (KiB/s)
    const int limitKbps = m_config->settings().bandwidthLimitKbps;
    if (limitKbps > 0) {
        const qint64 elapsedMs = qMax<qint64>(1, sctx->speedClock.elapsed());
        const double allowedBytes = (static_cast<double>(limitKbps) * 1024.0) * (static_cast<double>(elapsedMs) / 1000.0);
        if (static_cast<double>(tIt->transferredBytes) > allowedBytes + kDefaultChunkBytes) {
            if (!sctx->throttleTimer) {
                sctx->throttleTimer = new QTimer(this);
                sctx->throttleTimer->setSingleShot(true);
                connect(sctx->throttleTimer, &QTimer::timeout, this, [this, transferId]() {
                    pumpNextSendChunk(transferId);
                });
            }
            if (!sctx->throttleTimer->isActive())
                sctx->throttleTimer->start(25);
            return;
        }
    }

    int chunksThisPump = 0;
    while (chunksThisPump < 4 && tIt->status == QLatin1String("active") && s->socket->bytesToWrite() <= 512 * 1024) {
        if (tIt->currentFileIndex >= tIt->files.size()) {
            closeSendFd(sctx.get());
            sendTlsFrame(s.get(), Protocol::encodeJson(MsgType::TransferComplete, QJsonObject{{QStringLiteral("transfer_id"), transferId}}));
            return;
        }

        const auto& fspec = tIt->files[tIt->currentFileIndex];
        if (sctx->fd < 0) {
            sctx->fd = ::open(QFile::encodeName(fspec.localSourcePath).constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
            if (sctx->fd < 0) {
                tIt->status = QStringLiteral("failed");
                tIt->errorMessage = QStringLiteral("Failed to open source file: ") + fspec.relativePath;
                sendTlsFrame(s.get(), Protocol::encodeJson(MsgType::TransferCancel, QJsonObject{{QStringLiteral("transfer_id"), transferId}, {QStringLiteral("reason"), tIt->errorMessage}}));
                finalizeTransferHistory(*tIt);
                emit transferFailed(*tIt);
                return;
            }
            sctx->currentFileOffset = fspec.resumeOffset;
            if (sctx->currentFileOffset > 0)
                ::lseek(sctx->fd, sctx->currentFileOffset, SEEK_SET);
        }

        QByteArray chunk(static_cast<qsizetype>(kDefaultChunkBytes), Qt::Uninitialized);
        const ssize_t n = ::read(sctx->fd, chunk.data(), static_cast<size_t>(chunk.size()));
        if (n < 0) {
            closeSendFd(sctx.get());
            tIt->status = QStringLiteral("failed");
            tIt->errorMessage = QStringLiteral("Read error on source file");
            finalizeTransferHistory(*tIt);
            emit transferFailed(*tIt);
            return;
        }

        if (n == 0) {
            // Reached EOF for current file
            ::close(sctx->fd);
            sctx->fd = -1;
            sendTlsFrame(s.get(), Protocol::encodeJson(MsgType::FileComplete, QJsonObject{
                {QStringLiteral("transfer_id"), transferId},
                {QStringLiteral("index"), tIt->currentFileIndex},
                {QStringLiteral("sha256"), fspec.sha256},
                {QStringLiteral("size"), fspec.size}
            }));
            tIt->currentFileIndex++;
            sctx->currentFileOffset = 0;
            tIt->currentFileTransferredBytes = 0;
            emit transferUpdated(*tIt);
            continue;
        }

        chunk.resize(static_cast<qsizetype>(n));
        if (m_testCorruptChunk && !chunk.isEmpty()) {
            chunk[0] = static_cast<char>(chunk[0] ^ 0xFF);
            m_testCorruptChunk = false;
        }

        const QByteArray payload = Protocol::encodeChunkPayload(
            transferId,
            static_cast<uint32_t>(tIt->currentFileIndex),
            static_cast<uint64_t>(sctx->currentFileOffset),
            chunk);
        sendTlsFrame(s.get(), Protocol::encodeFrame(MsgType::ChunkData, payload));
        sctx->currentFileOffset += n;
        tIt->currentFileTransferredBytes = sctx->currentFileOffset;
        tIt->transferredBytes += n;
        chunksThisPump++;

        const qint64 nowMs = sctx->speedClock.elapsed();
        if (nowMs - sctx->lastSpeedMs >= 200 || tIt->transferredBytes >= tIt->totalBytes) {
            const qint64 dMs = qMax<qint64>(1, nowMs - sctx->lastSpeedMs);
            tIt->speedBytesPerSec = static_cast<double>(tIt->transferredBytes - sctx->lastSpeedBytes) * 1000.0 / static_cast<double>(dMs);
            const qint64 rem = qMax<qint64>(0, tIt->totalBytes - tIt->transferredBytes);
            tIt->etaSeconds = (tIt->speedBytesPerSec > 10.0) ? static_cast<qint64>(static_cast<double>(rem) / tIt->speedBytesPerSec) : -1;
            sctx->lastSpeedMs = nowMs;
            sctx->lastSpeedBytes = tIt->transferredBytes;
            emit transferUpdated(*tIt);
        }
    }
}

void TransferEngine::closeReceiveFd(ActiveRecvCtx* rctx, bool unlinkPart) {
    if (!rctx) return;
    if (rctx->fd >= 0) {
        ::close(rctx->fd);
        rctx->fd = -1;
    }
    if (rctx->shaCtx) {
        EVP_MD_CTX_free(rctx->shaCtx);
        rctx->shaCtx = nullptr;
    }
    if (unlinkPart) {
        auto tIt = m_transfers.find(rctx->transferId);
        if (tIt != m_transfers.end() && tIt->currentFileIndex < tIt->files.size())
            QFile::remove(tIt->files[tIt->currentFileIndex].partPath);
    }
}

void TransferEngine::handleChunkData(SessionCtx* s, const QByteArray& payload) {
    QString tid;
    uint32_t fidx = 0;
    uint64_t offset = 0;
    QByteArray data;
    if (!Protocol::decodeChunkPayload(payload, &tid, &fidx, &offset, &data)) {
        failSession(s, QStringLiteral("Malformed chunk payload"));
        return;
    }

    // Locate exact receive transfer by multiplexed transferId on this session
    auto rIt = m_recvCtxs.find(tid);
    if (rIt == m_recvCtxs.end() || rIt.value()->sessionId != s->info.sessionId) {
        failSession(s, QStringLiteral("Unexpected chunk with no accepted transfer"));
        return;
    }
    auto rctx = rIt.value();
    auto tIt = m_transfers.find(rctx->transferId);
    if (tIt == m_transfers.end() || tIt->status != QLatin1String("active") ||
        static_cast<int>(fidx) >= tIt->files.size()) {
        return;
    }

    tIt->currentFileIndex = static_cast<int>(fidx);
    auto& fspec = tIt->files[tIt->currentFileIndex];

    if (rctx->fd < 0) {
        const QByteArray rawPart = QFile::encodeName(fspec.partPath);
        const bool resuming = (offset > 0 && static_cast<qint64>(offset) == fspec.resumeOffset);
        if (resuming) {
            rctx->fd = ::open(rawPart.constData(), O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
            if (rctx->fd >= 0) {
                ::lseek(rctx->fd, static_cast<off_t>(offset), SEEK_SET);
                // Seed incremental SHA-256 with verified existing prefix bytes!
                rctx->shaCtx = EVP_MD_CTX_new();
                EVP_DigestInit_ex(rctx->shaCtx, EVP_sha256(), nullptr);
                int rfd = ::open(rawPart.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
                if (rfd >= 0) {
                    char buf[65536];
                    qint64 rem = static_cast<qint64>(offset);
                    while (rem > 0) {
                        ssize_t rn = ::read(rfd, buf, static_cast<size_t>(std::min<qint64>(sizeof(buf), rem)));
                        if (rn <= 0) break;
                        EVP_DigestUpdate(rctx->shaCtx, buf, static_cast<size_t>(rn));
                        rem -= rn;
                    }
                    ::close(rfd);
                }
                rctx->currentFileOffset = static_cast<qint64>(offset);
                tIt->transferredBytes += static_cast<qint64>(offset);
            }
        } else {
            rctx->fd = ::open(rawPart.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
            rctx->shaCtx = EVP_MD_CTX_new();
            EVP_DigestInit_ex(rctx->shaCtx, EVP_sha256(), nullptr);
            rctx->currentFileOffset = 0;
        }
        if (rctx->fd < 0) {
            tIt->status = QStringLiteral("failed");
            tIt->errorMessage = QStringLiteral("Cannot open temporary file for writing");
            sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferCancel, QJsonObject{{QStringLiteral("transfer_id"), rctx->transferId}, {QStringLiteral("reason"), tIt->errorMessage}}));
            finalizeTransferHistory(*tIt);
            emit transferFailed(*tIt);
            return;
        }
    }

    // Strict sequential offset and size bound enforcement
    if (static_cast<qint64>(offset) != rctx->currentFileOffset ||
        rctx->currentFileOffset + data.size() > fspec.size) {
        closeReceiveFd(rctx.get(), true);
        tIt->status = QStringLiteral("failed");
        tIt->errorMessage = QStringLiteral("Transfer offset or file size boundary violation");
        sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferCancel, QJsonObject{{QStringLiteral("transfer_id"), rctx->transferId}, {QStringLiteral("reason"), tIt->errorMessage}}));
        finalizeTransferHistory(*tIt);
        emit transferFailed(*tIt);
        return;
    }

    if (!data.isEmpty()) {
        const ssize_t wn = ::write(rctx->fd, data.constData(), static_cast<size_t>(data.size()));
        if (wn != data.size()) {
            closeReceiveFd(rctx.get(), false); // Keep .part for safe resume on transient disk error
            tIt->status = QStringLiteral("failed");
            tIt->errorMessage = QStringLiteral("Disk write error (check available space and permissions)");
            sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferCancel, QJsonObject{{QStringLiteral("transfer_id"), rctx->transferId}, {QStringLiteral("reason"), tIt->errorMessage}}));
            finalizeTransferHistory(*tIt);
            emit transferFailed(*tIt);
            return;
        }
        EVP_DigestUpdate(rctx->shaCtx, data.constData(), static_cast<size_t>(data.size()));
        rctx->currentFileOffset += wn;
        tIt->currentFileTransferredBytes = rctx->currentFileOffset;
        tIt->transferredBytes += wn;
    }

    const qint64 nowMs = rctx->speedClock.elapsed();
    if (nowMs - rctx->lastSpeedMs >= 200 || tIt->transferredBytes >= tIt->totalBytes) {
        const qint64 dMs = qMax<qint64>(1, nowMs - rctx->lastSpeedMs);
        tIt->speedBytesPerSec = static_cast<double>(tIt->transferredBytes - rctx->lastSpeedBytes) * 1000.0 / static_cast<double>(dMs);
        const qint64 rem = qMax<qint64>(0, tIt->totalBytes - tIt->transferredBytes);
        tIt->etaSeconds = (tIt->speedBytesPerSec > 10.0) ? static_cast<qint64>(static_cast<double>(rem) / tIt->speedBytesPerSec) : -1;
        rctx->lastSpeedMs = nowMs;
        rctx->lastSpeedBytes = tIt->transferredBytes;
        emit transferUpdated(*tIt);
    }
}

void TransferEngine::handleFileComplete(SessionCtx* s, const QJsonObject& o) {
    const QString tid = o.value(QStringLiteral("transfer_id")).toString();
    const int idx = o.value(QStringLiteral("index")).toInt(-1);
    auto rIt = m_recvCtxs.find(tid);
    auto tIt = m_transfers.find(tid);
    if (rIt == m_recvCtxs.end() || tIt == m_transfers.end()) return;
    if (idx < 0 || idx >= tIt->files.size()) return;

    auto rctx = rIt.value();
    tIt->currentFileIndex = idx;
    auto& fspec = tIt->files[idx];

    // Handle 0-byte empty file cleanly (no ChunkData was sent)
    if (fspec.size == 0 && rctx->fd < 0) {
        rctx->fd = ::open(QFile::encodeName(fspec.partPath).constData(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        rctx->shaCtx = EVP_MD_CTX_new();
        EVP_DigestInit_ex(rctx->shaCtx, EVP_sha256(), nullptr);
        rctx->currentFileOffset = 0;
    }

    if (rctx->fd < 0 || !rctx->shaCtx || rctx->currentFileOffset != fspec.size) {
        closeReceiveFd(rctx.get(), true);
        tIt->status = QStringLiteral("failed");
        tIt->errorMessage = QStringLiteral("Incomplete file received: ") + fspec.relativePath;
        sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferCancel, QJsonObject{{QStringLiteral("transfer_id"), tid}, {QStringLiteral("reason"), tIt->errorMessage}}));
        finalizeTransferHistory(*tIt);
        emit transferFailed(*tIt);
        return;
    }

    // Finalize incremental SHA-256 and verify against authenticated manifest!
    unsigned char digest[32];
    unsigned int dlen = 0;
    EVP_DigestFinal_ex(rctx->shaCtx, digest, &dlen);
    EVP_MD_CTX_free(rctx->shaCtx);
    rctx->shaCtx = nullptr;
    ::fsync(rctx->fd);
    ::close(rctx->fd);
    rctx->fd = -1;

    const QString computedHex = QString::fromLatin1(
        QByteArray(reinterpret_cast<const char*>(digest), static_cast<qsizetype>(dlen)).toHex());
    if (computedHex.compare(fspec.sha256, Qt::CaseInsensitive) != 0) {
        QFile::remove(fspec.partPath);
        tIt->status = QStringLiteral("failed");
        tIt->errorMessage = QStringLiteral("SHA-256 integrity mismatch on ") + fspec.relativePath;
        sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferCancel, QJsonObject{{QStringLiteral("transfer_id"), tid}, {QStringLiteral("reason"), tIt->errorMessage}}));
        finalizeTransferHistory(*tIt);
        emit transferFailed(*tIt);
        return;
    }

    finishReceiveFile(rctx.get(), &(*tIt));
}

void TransferEngine::finishReceiveFile(ActiveRecvCtx* rctx, TransferState* ts) {
    auto& fspec = ts->files[ts->currentFileIndex];
    const QString baseDir = m_config->settings().receiveDir;
    const int slash = fspec.relativePath.lastIndexOf(QLatin1Char('/'));
    const QString relParent = (slash > 0) ? fspec.relativePath.left(slash) : QString();

    QString fsErr;
    if (!SafeFs::ensureSafeDirectoryNoSymlinks(baseDir, relParent, &fsErr) ||
        SafeFs::hasSymlinkInChain(baseDir, fspec.relativePath, &fsErr)) {
        QFile::remove(fspec.partPath);
        ts->status = QStringLiteral("failed");
        ts->errorMessage = fsErr;
        finalizeTransferHistory(*ts);
        emit transferFailed(*ts);
        return;
    }

    bool shouldSkip = false;
    const QString resolvedDest = SafeFs::resolveConflictPath(fspec.finalPath, rctx->conflictPolicy, &shouldSkip);
    if (shouldSkip) {
        QFile::remove(fspec.partPath);
        fspec.skipped = true;
    } else {
        ::chmod(QFile::encodeName(fspec.partPath).constData(), 0644);
        if (::rename(QFile::encodeName(fspec.partPath).constData(), QFile::encodeName(resolvedDest).constData()) != 0) {
            QFile::remove(fspec.partPath);
            ts->status = QStringLiteral("failed");
            ts->errorMessage = QStringLiteral("Failed to finalize received file (check permissions)");
            finalizeTransferHistory(*ts);
            emit transferFailed(*ts);
            return;
        }
        fspec.finalPath = resolvedDest;
    }
    rctx->currentFileOffset = 0;
}

void TransferEngine::handleTransferComplete(SessionCtx* s, const QJsonObject& o) {
    const QString tid = o.value(QStringLiteral("transfer_id")).toString();
    auto tIt = m_transfers.find(tid);
    if (tIt == m_transfers.end()) return;

    if (tIt->direction == QLatin1String("receive")) {
        if (tIt->status == QLatin1String("active")) {
            tIt->status = QStringLiteral("completed");
            tIt->etaSeconds = 0;
            m_recvCtxs.remove(tid);
            finalizeTransferHistory(*tIt);
            // Acknowledge verified completion back to sender!
            sendTlsFrame(s, Protocol::encodeJson(MsgType::TransferComplete, QJsonObject{{QStringLiteral("transfer_id"), tid}, {QStringLiteral("verified"), true}}));
            emit transferCompleted(*tIt);
        }
    } else if (tIt->direction == QLatin1String("send")) {
        if (o.value(QStringLiteral("verified")).toBool(false) && tIt->status == QLatin1String("active")) {
            tIt->status = QStringLiteral("completed");
            tIt->etaSeconds = 0;
            if (auto sc = m_sendCtxs.take(tid))
                closeSendFd(sc.get());
            finalizeTransferHistory(*tIt);
            emit transferCompleted(*tIt);
        }
    }
}

void TransferEngine::cancelTransfer(const QString& transferId) {
    auto tIt = m_transfers.find(transferId);
    if (tIt == m_transfers.end()) return;
    auto sIt = m_sessions.find(tIt->sessionId);
    if (sIt != m_sessions.end()) {
        sendTlsFrame(sIt.value().get(), Protocol::encodeJson(MsgType::TransferCancel, QJsonObject{
            {QStringLiteral("transfer_id"), transferId},
            {QStringLiteral("reason"), QStringLiteral("Cancelled by user")}
        }));
    }
    if (auto sc = m_sendCtxs.take(transferId))
        closeSendFd(sc.get());
    if (auto rc = m_recvCtxs.take(transferId))
        closeReceiveFd(rc.get(), false); // Keep .part for potential verified resume unless user cleans up
    tIt->status = QStringLiteral("cancelled");
    tIt->errorMessage = QStringLiteral("Cancelled");
    finalizeTransferHistory(*tIt);
    emit transferUpdated(*tIt);
}

void TransferEngine::handleTransferCancel(SessionCtx* /*s*/, const QJsonObject& o) {
    const QString tid = o.value(QStringLiteral("transfer_id")).toString();
    auto tIt = m_transfers.find(tid);
    if (tIt == m_transfers.end()) return;
    if (auto sc = m_sendCtxs.take(tid))
        closeSendFd(sc.get());
    if (auto rc = m_recvCtxs.take(tid))
        closeReceiveFd(rc.get(), false);
    const QString reason = o.value(QStringLiteral("reason")).toString(QStringLiteral("Cancelled by peer"));
    tIt->status = reason.contains(QLatin1String("SHA-256")) || reason.contains(QLatin1String("error")) ? QStringLiteral("failed") : QStringLiteral("cancelled");
    tIt->errorMessage = reason;
    finalizeTransferHistory(*tIt);
    if (tIt->status == QLatin1String("failed"))
        emit transferFailed(*tIt);
    else
        emit transferUpdated(*tIt);
}

void TransferEngine::requestFilesFromPeer(const QString& sessionId, const QString& note) {
    auto sIt = m_sessions.find(sessionId);
    if (sIt == m_sessions.end() || sIt.value()->info.state != QLatin1String("connected"))
        return;
    sendTlsFrame(sIt.value().get(), Protocol::encodeJson(MsgType::FileRequest, QJsonObject{
        {QStringLiteral("note"), note.trimmed().left(160)}
    }));
}

void TransferEngine::handleFileRequest(SessionCtx* s, const QJsonObject& o) {
    if (s->info.state != QLatin1String("connected"))
        return;
    // Never exposes remote filesystem — strictly notifies user to pick local files if they wish!
    emit peerRequestedFiles(s->info.sessionId, s->info.peerDisplayName, o.value(QStringLiteral("note")).toString().left(160));
}

void TransferEngine::finalizeTransferHistory(const TransferState& ts) {
    HistoryEntry h;
    h.transferId = ts.transferId;
    h.direction = ts.direction;
    h.peerId = ts.peerDeviceId;
    h.peerName = ts.peerName;
    h.fileSummary = formatFileSummary(ts.files);
    h.fileCount = ts.files.size();
    h.totalBytes = ts.totalBytes;
    h.transferredBytes = ts.transferredBytes;
    h.status = ts.status;
    h.sha256 = ts.files.isEmpty() ? QString() : ts.files.first().sha256;
    h.destPath = ts.files.size() == 1 ? ts.files.first().finalPath : ts.primaryDestPath;
    h.errorMessage = ts.errorMessage;
    h.createdAt = ts.createdAt;
    h.finishedAt = QDateTime::currentSecsSinceEpoch();
    m_config->recordHistory(h);
    // Prune older terminal entries asynchronously after caller finishes emitting transfer signals,
    // bounding in-memory m_transfers growth across multi-hour sessions while SQLite retains full history.
    QTimer::singleShot(0, this, &TransferEngine::pruneTerminalTransfers);
}

void TransferEngine::pruneTerminalTransfers() {
    static constexpr int kMaxRetainedTerminalTransfers = 16;
    QList<QPair<qint64, QString>> terminal;
    for (auto it = m_transfers.constBegin(); it != m_transfers.constEnd(); ++it) {
        if (it->status != QLatin1String("active") && it->status != QLatin1String("offered")) {
            terminal.append(qMakePair(it->createdAt, it.key()));
        }
    }
    if (terminal.size() <= kMaxRetainedTerminalTransfers)
        return;
    std::sort(terminal.begin(), terminal.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return a.second < b.second;
    });
    const int toDrop = terminal.size() - kMaxRetainedTerminalTransfers;
    for (int i = 0; i < toDrop; ++i) {
        m_transfers.remove(terminal[i].second);
    }
}

void TransferEngine::failSession(SessionCtx* s, const QString& reason) {
    if (!s || s->closing) return;
    const QString sid = s->info.sessionId;
    s->info.state = QStringLiteral("failed");
    emit connectionFailed(sid, reason);
    cleanupSession(sid, false);
}

void TransferEngine::cleanupSession(const QString& sid, bool notifyDisconnect, bool gracefulFlush) {
    auto it = m_sessions.find(sid);
    if (it == m_sessions.end()) return;
    auto s = it.value();
    if (s->closing) return;
    s->closing = true;

    const bool wasConnected = (s->info.state == QLatin1String("connected"));
    const QString peerName = s->info.peerDisplayName;

    // Interrupt any active transfers belonging to this dropped session (preserving .part for verified resume!)
    for (auto tIt = m_transfers.begin(); tIt != m_transfers.end(); ++tIt) {
        if (tIt->sessionId == sid && (tIt->status == QLatin1String("active") || tIt->status == QLatin1String("offered"))) {
            if (auto sc = m_sendCtxs.take(tIt.key()))
                closeSendFd(sc.get());
            if (auto rc = m_recvCtxs.take(tIt.key()))
                closeReceiveFd(rc.get(), false);
            tIt->status = QStringLiteral("failed");
            tIt->errorMessage = QStringLiteral("Connection interrupted");
            finalizeTransferHistory(*tIt);
            emit transferFailed(*tIt);
        }
    }

    if (s->expiryTimer) {
        s->expiryTimer->stop();
        s->expiryTimer->deleteLater();
        s->expiryTimer = nullptr;
    }
    if (s->ssl) {
        if (gracefulFlush && s->tlsHandshakeDone) {
            SSL_shutdown(s->ssl);
            flushBioWrite(s.get());
        }
        SSL_free(s->ssl); // frees attached rbio & wbio
        s->ssl = nullptr;
        s->rbio = nullptr;
        s->wbio = nullptr;
    }
    if (s->socket) {
        s->socket->disconnect(this);
        if (gracefulFlush) {
            s->socket->flush();
            s->socket->disconnectFromHost();
        } else {
            s->socket->abort();
        }
        s->socket->deleteLater();
        s->socket = nullptr;
    }

    m_sessions.remove(sid);
    if (notifyDisconnect && wasConnected)
        emit sessionDisconnected(sid, peerName);
}

QList<PeerSessionInfo> TransferEngine::activeSessions() const {
    QList<PeerSessionInfo> out;
    for (const auto& s : m_sessions)
        out.append(s->info);
    return out;
}

QList<TransferState> TransferEngine::activeTransfers() const {
    return m_transfers.values();
}

bool TransferEngine::findSession(const QString& sessionId, PeerSessionInfo* out) const {
    auto it = m_sessions.constFind(sessionId);
    if (it == m_sessions.constEnd()) return false;
    if (out) *out = it.value()->info;
    return true;
}

} // namespace zendrop
