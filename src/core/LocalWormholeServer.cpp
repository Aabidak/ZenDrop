#include "LocalWormholeServer.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QHostAddress>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>
#include <QtEndian>
#include <openssl/rand.h>

namespace zendrop {

namespace {
double nowEpochSec() {
    return static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

QString randomHexId(int numBytes) {
    QByteArray b(numBytes, Qt::Uninitialized);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(b.data()), numBytes) != 1)
        b.fill(0x5a);
    return QString::fromLatin1(b.toHex());
}
} // namespace

LocalWormholeServer::LocalWormholeServer(QObject* parent) : QObject(parent) {}

LocalWormholeServer::~LocalWormholeServer() {
    stop();
}

bool LocalWormholeServer::start(quint16 mailboxPort, quint16 transitPort, QString* errorOut) {
    stop();
    m_mailboxServer = new QTcpServer(this);
    if (!m_mailboxServer->listen(QHostAddress::LocalHost, mailboxPort)) {
        if (errorOut) *errorOut = QStringLiteral("Mailbox listen failed: ") + m_mailboxServer->errorString();
        stop();
        return false;
    }
    connect(m_mailboxServer, &QTcpServer::newConnection, this, &LocalWormholeServer::onNewMailboxConnection);

    m_transitServer = new QTcpServer(this);
    if (!m_transitServer->listen(QHostAddress::LocalHost, transitPort)) {
        if (errorOut) *errorOut = QStringLiteral("Transit listen failed: ") + m_transitServer->errorString();
        stop();
        return false;
    }
    connect(m_transitServer, &QTcpServer::newConnection, this, &LocalWormholeServer::onNewTransitConnection);
    return true;
}

void LocalWormholeServer::stop() {
    for (WsClientCtx* c : std::as_const(m_wsClients)) {
        if (c && c->socket) {
            c->socket->disconnect(this);
            c->socket->abort();
            c->socket->deleteLater();
        }
        delete c;
    }
    m_wsClients.clear();

    for (RelayWaiter* w : std::as_const(m_relayClients)) {
        if (w && w->socket) {
            w->socket->disconnect(this);
            w->socket->abort();
            w->socket->deleteLater();
        }
        delete w;
    }
    m_relayClients.clear();
    m_waitingByToken.clear();
    m_activeRelayBridges = 0;

    m_nameplateToMailbox.clear();
    m_nameplateClaims.clear();
    m_mailboxes.clear();
    m_nextNameplate = 1;

    if (m_mailboxServer) {
        m_mailboxServer->close();
        m_mailboxServer->deleteLater();
        m_mailboxServer = nullptr;
    }
    if (m_transitServer) {
        m_transitServer->close();
        m_transitServer->deleteLater();
        m_transitServer = nullptr;
    }
}

bool LocalWormholeServer::isRunning() const {
    return m_mailboxServer && m_mailboxServer->isListening() && m_transitServer && m_transitServer->isListening();
}

quint16 LocalWormholeServer::mailboxPort() const {
    return m_mailboxServer ? m_mailboxServer->serverPort() : 0;
}

quint16 LocalWormholeServer::transitPort() const {
    return m_transitServer ? m_transitServer->serverPort() : 0;
}

QString LocalWormholeServer::mailboxUrl() const {
    return QStringLiteral("ws://127.0.0.1:%1/v1").arg(mailboxPort());
}

QString LocalWormholeServer::transitHelperSpec() const {
    return QStringLiteral("tcp:127.0.0.1:%1").arg(transitPort());
}

void LocalWormholeServer::forceDropTransitConnections() {
    QList<QPointer<QTcpSocket>> sockets;
    sockets.reserve(m_relayClients.size());
    for (RelayWaiter* w : std::as_const(m_relayClients)) {
        if (w && w->socket)
            sockets.append(w->socket);
    }
    for (const QPointer<QTcpSocket>& sock : sockets) {
        if (sock)
            sock->abort();
    }
}

void LocalWormholeServer::onNewMailboxConnection() {
    while (m_mailboxServer && m_mailboxServer->hasPendingConnections()) {
        QTcpSocket* sock = m_mailboxServer->nextPendingConnection();
        auto* ctx = new WsClientCtx();
        ctx->socket = sock;
        m_wsClients.append(ctx);

        connect(sock, &QTcpSocket::readyRead, this, [this, ctx]() {
            onMailboxReadyRead(ctx);
        });
        if (sock->bytesAvailable() > 0) {
            QTimer::singleShot(0, this, [this, ctx]() {
                if (m_wsClients.contains(ctx) && ctx->socket)
                    onMailboxReadyRead(ctx);
            });
        }
        connect(sock, &QTcpSocket::disconnected, this, [this, ctx]() {
            m_wsClients.removeOne(ctx);
            if (ctx->socket) ctx->socket->deleteLater();
            delete ctx;
        });
    }
}

void LocalWormholeServer::onMailboxReadyRead(WsClientCtx* ctx) {
    if (!ctx || !ctx->socket) return;
    ctx->recvBuf.append(ctx->socket->readAll());

    if (!ctx->wsUpgraded) {
        const int hdrEnd = ctx->recvBuf.indexOf("\r\n\r\n");
        if (hdrEnd < 0) {
            if (ctx->recvBuf.size() > 16384) ctx->socket->abort();
            return;
        }
        const QByteArray hdrs = ctx->recvBuf.left(hdrEnd);
        ctx->recvBuf.remove(0, hdrEnd + 4);

        QByteArray wsKey;
        for (const QByteArray& ln : hdrs.split('\n')) {
            const QByteArray t = ln.trimmed();
            if (t.toLower().startsWith("sec-websocket-key:")) {
                wsKey = t.mid(18).trimmed();
                break;
            }
        }
        if (wsKey.isEmpty()) {
            ctx->socket->abort();
            return;
        }
        const QByteArray acceptRaw = QCryptographicHash::hash(
            wsKey + QByteArrayLiteral("258EAFA5-E914-47DA-95CA-C5AB0DC85B11"),
            QCryptographicHash::Sha1).toBase64();

        const QByteArray resp =
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: " + acceptRaw + "\r\n\r\n";
        ctx->socket->write(resp);
        ctx->wsUpgraded = true;

        QJsonObject welcome;
        welcome[QStringLiteral("type")] = QStringLiteral("welcome");
        welcome[QStringLiteral("welcome")] = QJsonObject{};
        welcome[QStringLiteral("server_tx")] = nowEpochSec();
        sendWsTextFrame(ctx->socket, welcome);
    }

    // Parse RFC 6455 frames
    while (ctx->socket && ctx->recvBuf.size() >= 2) {
        const auto* b = reinterpret_cast<const uchar*>(ctx->recvBuf.constData());
        const quint8 opcode = b[0] & 0x0F;
        const bool masked = (b[1] & 0x80) != 0;
        quint64 payloadLen = b[1] & 0x7F;
        int offset = 2;

        if (payloadLen == 126) {
            if (ctx->recvBuf.size() < 4) return;
            payloadLen = qFromBigEndian<quint16>(b + 2);
            offset = 4;
        } else if (payloadLen == 127) {
            if (ctx->recvBuf.size() < 10) return;
            payloadLen = qFromBigEndian<quint64>(b + 2);
            offset = 10;
        }
        if (payloadLen > (1024 * 1024)) {
            ctx->socket->abort();
            return;
        }
        const int maskBytes = masked ? 4 : 0;
        if (static_cast<quint64>(ctx->recvBuf.size()) < static_cast<quint64>(offset + maskBytes) + payloadLen)
            return;

        uchar mask[4] = {0, 0, 0, 0};
        if (masked) {
            for (int i = 0; i < 4; ++i) mask[i] = b[offset + i];
            offset += 4;
        }
        QByteArray payload = ctx->recvBuf.mid(offset, static_cast<int>(payloadLen));
        ctx->recvBuf.remove(0, offset + static_cast<int>(payloadLen));
        if (masked) {
            for (int i = 0; i < payload.size(); ++i)
                payload[i] = static_cast<char>(static_cast<uchar>(payload[i]) ^ mask[i & 3]);
        }

        if (opcode == 0x8) { // Close
            sendWsRawFrame(ctx->socket, 0x8, QByteArray());
            ctx->socket->disconnectFromHost();
            return;
        } else if (opcode == 0x9) { // Ping -> Pong
            sendWsRawFrame(ctx->socket, 0xA, payload);
        } else if (opcode == 0x1) { // Text JSON
            handleWsTextFrame(ctx, payload);
        }
    }
}

void LocalWormholeServer::sendWsRawFrame(QTcpSocket* sock, quint8 opcode, const QByteArray& payload) {
    if (!sock || sock->state() != QAbstractSocket::ConnectedState) return;
    QByteArray frame;
    frame.append(static_cast<char>(0x80 | (opcode & 0x0F)));
    const int len = payload.size();
    if (len < 126) {
        frame.append(static_cast<char>(len));
    } else if (len <= 65535) {
        frame.append(static_cast<char>(126));
        quint16 be = qToBigEndian<quint16>(static_cast<quint16>(len));
        frame.append(reinterpret_cast<const char*>(&be), 2);
    } else {
        frame.append(static_cast<char>(127));
        quint64 be = qToBigEndian<quint64>(static_cast<quint64>(len));
        frame.append(reinterpret_cast<const char*>(&be), 8);
    }
    frame.append(payload);
    sock->write(frame);
}

void LocalWormholeServer::sendWsTextFrame(QTcpSocket* sock, const QJsonObject& obj) {
    sendWsRawFrame(sock, 0x1, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void LocalWormholeServer::handleWsTextFrame(WsClientCtx* ctx, const QByteArray& jsonPayload) {
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonPayload, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) return;
    const QJsonObject m = doc.object();
    const QString type = m.value(QStringLiteral("type")).toString();

    // Standard Mailbox v1 ack
    QJsonObject ack;
    ack[QStringLiteral("type")] = QStringLiteral("ack");
    ack[QStringLiteral("id")] = m.value(QStringLiteral("id"));
    ack[QStringLiteral("server_tx")] = nowEpochSec();
    sendWsTextFrame(ctx->socket, ack);

    if (type == QLatin1String("bind")) {
        ctx->appId = m.value(QStringLiteral("appid")).toString();
        ctx->side = m.value(QStringLiteral("side")).toString();
    } else if (type == QLatin1String("allocate")) {
        const QString np = QString::number(m_nextNameplate++);
        m_nameplateToMailbox.insert(np, QStringLiteral("mb-") + randomHexId(8));
        QJsonObject r;
        r[QStringLiteral("type")] = QStringLiteral("allocated");
        r[QStringLiteral("nameplate")] = np;
        r[QStringLiteral("server_tx")] = nowEpochSec();
        sendWsTextFrame(ctx->socket, r);
    } else if (type == QLatin1String("claim")) {
        const QString np = m.value(QStringLiteral("nameplate")).toString();
        QSet<QString>& claims = m_nameplateClaims[np];
        if (!claims.contains(ctx->side) && claims.size() >= 2) {
            QJsonObject err;
            err[QStringLiteral("type")] = QStringLiteral("error");
            err[QStringLiteral("error")] = QStringLiteral("crowded");
            err[QStringLiteral("orig")] = m;
            err[QStringLiteral("server_tx")] = nowEpochSec();
            sendWsTextFrame(ctx->socket, err);
            return;
        }
        claims.insert(ctx->side);
        if (!m_nameplateToMailbox.contains(np))
            m_nameplateToMailbox.insert(np, QStringLiteral("mb-") + randomHexId(8));
        const QString mbId = m_nameplateToMailbox.value(np);
        MailboxRoom& room = m_mailboxes[mbId];
        room.mailboxId = mbId;
        room.claimedSides.insert(ctx->side);

        QJsonObject r;
        r[QStringLiteral("type")] = QStringLiteral("claimed");
        r[QStringLiteral("mailbox")] = mbId;
        r[QStringLiteral("server_tx")] = nowEpochSec();
        sendWsTextFrame(ctx->socket, r);
    } else if (type == QLatin1String("open")) {
        const QString mbId = m.value(QStringLiteral("mailbox")).toString();
        ctx->openMailboxId = mbId;
        MailboxRoom& room = m_mailboxes[mbId];
        room.mailboxId = mbId;
        room.openSides.insert(ctx->side);
        for (const StoredMessage& sm : std::as_const(room.messages)) {
            QJsonObject msg;
            msg[QStringLiteral("type")] = QStringLiteral("message");
            msg[QStringLiteral("side")] = sm.side;
            msg[QStringLiteral("phase")] = sm.phase;
            msg[QStringLiteral("body")] = sm.bodyHex;
            msg[QStringLiteral("server_rx")] = sm.serverRx;
            msg[QStringLiteral("server_tx")] = nowEpochSec();
            sendWsTextFrame(ctx->socket, msg);
        }
    } else if (type == QLatin1String("add")) {
        if (ctx->openMailboxId.isEmpty()) return;
        MailboxRoom& room = m_mailboxes[ctx->openMailboxId];
        const QString phase = m.value(QStringLiteral("phase")).toString();
        const QString bodyHex = m.value(QStringLiteral("body")).toString();

        bool dup = false;
        for (const StoredMessage& sm : std::as_const(room.messages)) {
            if (sm.side == ctx->side && sm.phase == phase) {
                dup = true;
                break;
            }
        }
        const double rxTs = nowEpochSec();
        if (!dup) {
            room.messages.append(StoredMessage{ctx->side, phase, bodyHex, rxTs});
        }
        for (WsClientCtx* peer : std::as_const(m_wsClients)) {
            if (peer && peer->socket && peer->openMailboxId == ctx->openMailboxId && peer->appId == ctx->appId) {
                QJsonObject msg;
                msg[QStringLiteral("type")] = QStringLiteral("message");
                msg[QStringLiteral("side")] = ctx->side;
                msg[QStringLiteral("phase")] = phase;
                msg[QStringLiteral("body")] = bodyHex;
                msg[QStringLiteral("server_rx")] = rxTs;
                msg[QStringLiteral("server_tx")] = nowEpochSec();
                sendWsTextFrame(peer->socket, msg);
            }
        }
    } else if (type == QLatin1String("release")) {
        const QString np = m.value(QStringLiteral("nameplate")).toString();
        if (m_nameplateClaims.contains(np)) {
            m_nameplateClaims[np].remove(ctx->side);
            if (m_nameplateClaims[np].isEmpty()) {
                m_nameplateClaims.remove(np);
                m_nameplateToMailbox.remove(np);
            }
        }
        QJsonObject r;
        r[QStringLiteral("type")] = QStringLiteral("released");
        r[QStringLiteral("server_tx")] = nowEpochSec();
        sendWsTextFrame(ctx->socket, r);
    } else if (type == QLatin1String("close")) {
        const QString mbId = m.value(QStringLiteral("mailbox")).toString();
        if (m_mailboxes.contains(mbId)) {
            m_mailboxes[mbId].openSides.remove(ctx->side);
            if (m_mailboxes[mbId].openSides.isEmpty())
                m_mailboxes.remove(mbId);
        }
        if (ctx->openMailboxId == mbId)
            ctx->openMailboxId.clear();
        QJsonObject r;
        r[QStringLiteral("type")] = QStringLiteral("closed");
        r[QStringLiteral("server_tx")] = nowEpochSec();
        sendWsTextFrame(ctx->socket, r);
    } else if (type == QLatin1String("ping")) {
        QJsonObject r;
        r[QStringLiteral("type")] = QStringLiteral("pong");
        r[QStringLiteral("ping")] = m.value(QStringLiteral("ping"));
        r[QStringLiteral("server_tx")] = nowEpochSec();
        sendWsTextFrame(ctx->socket, r);
    }
}

void LocalWormholeServer::onNewTransitConnection() {
    while (m_transitServer && m_transitServer->hasPendingConnections()) {
        QTcpSocket* sock = m_transitServer->nextPendingConnection();
        auto* w = new RelayWaiter();
        w->socket = sock;
        m_relayClients.append(w);

        connect(sock, &QTcpSocket::readyRead, this, [this, w]() {
            onTransitReadyRead(w);
        });
        if (sock->bytesAvailable() > 0) {
            QTimer::singleShot(0, this, [this, w]() {
                if (m_relayClients.contains(w) && w->socket)
                    onTransitReadyRead(w);
            });
        }
        connect(sock, &QTcpSocket::disconnected, this, [this, w]() {
            if (!w->tokenHex.isEmpty() && m_waitingByToken.value(w->tokenHex) == w)
                m_waitingByToken.remove(w->tokenHex);
            if (w->peerSocket) {
                QPointer<QTcpSocket> peer = w->peerSocket;
                w->peerSocket = nullptr;
                if (m_activeRelayBridges > 0) --m_activeRelayBridges;
                if (peer) peer->disconnectFromHost();
            }
            m_relayClients.removeOne(w);
            if (w->socket) w->socket->deleteLater();
            delete w;
        });
    }
}

void LocalWormholeServer::onTransitReadyRead(RelayWaiter* w) {
    if (!w || !w->socket) return;
    if (w->handshakeDone) {
        const QByteArray chunk = w->socket->readAll();
        if (w->peerSocket && w->peerSocket->state() == QAbstractSocket::ConnectedState)
            w->peerSocket->write(chunk);
        return;
    }

    w->recvBuf.append(w->socket->readAll());
    const int nl = w->recvBuf.indexOf('\n');
    if (nl < 0) {
        if (w->recvBuf.size() > 512) w->socket->abort();
        return;
    }
    const QString line = QString::fromLatin1(w->recvBuf.left(nl));
    const QByteArray extra = w->recvBuf.mid(nl + 1);
    w->recvBuf.clear();

    static const QRegularExpression rx(QStringLiteral("^please relay ([0-9a-fA-F]{64})(?: for side ([0-9a-fA-F]{16}))?$"));
    const QRegularExpressionMatch m = rx.match(line);
    if (!m.hasMatch()) {
        w->socket->write("bad handshake\n");
        w->socket->disconnectFromHost();
        return;
    }
    w->tokenHex = m.captured(1).toLower();
    w->sideHex = m.captured(2).toLower();

    RelayWaiter* other = m_waitingByToken.value(w->tokenHex, nullptr);
    if (other && other != w && other->socket &&
        (w->sideHex.isEmpty() || other->sideHex.isEmpty() || other->sideHex != w->sideHex)) {
        m_waitingByToken.remove(w->tokenHex);
        w->handshakeDone = true;
        other->handshakeDone = true;
        w->peerSocket = other->socket;
        other->peerSocket = w->socket;
        ++m_activeRelayBridges;

        other->socket->write("ok\n");
        w->socket->write("ok\n");
        if (!other->recvBuf.isEmpty()) {
            w->socket->write(other->recvBuf);
            other->recvBuf.clear();
        }
        if (!extra.isEmpty()) {
            other->socket->write(extra);
        }
    } else {
        w->recvBuf = extra;
        m_waitingByToken.insert(w->tokenHex, w);
    }
}

} // namespace zendrop
