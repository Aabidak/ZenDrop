#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>

namespace zendrop {

// Isolated in-process Magic Wormhole v1 Mailbox (RFC 6455 WebSocket) + Transit Relay (TCP) server
// Used for authorized, bounded, zero-external-traffic verification and private LAN/self-hosted testing.
class LocalWormholeServer : public QObject {
    Q_OBJECT
public:
    explicit LocalWormholeServer(QObject* parent = nullptr);
    ~LocalWormholeServer() override;

    bool start(quint16 mailboxPort = 0, quint16 transitPort = 0, QString* errorOut = nullptr);
    void stop();

    bool isRunning() const;
    quint16 mailboxPort() const;
    quint16 transitPort() const;
    QString mailboxUrl() const;
    QString transitHelperSpec() const;

    // Test fault-injection helpers
    int activeMailboxClients() const { return m_wsClients.size(); }
    int activeTransitPipes() const { return m_activeRelayBridges; }
    void forceDropTransitConnections();

private:
    struct StoredMessage {
        QString side;
        QString phase;
        QString bodyHex;
        double serverRx = 0.0;
    };

    struct MailboxRoom {
        QString mailboxId;
        QSet<QString> claimedSides;
        QSet<QString> openSides;
        QList<StoredMessage> messages;
    };

    struct WsClientCtx {
        QPointer<QTcpSocket> socket;
        QByteArray recvBuf;
        bool wsUpgraded = false;
        QString appId;
        QString side;
        QString openMailboxId;
    };

    struct RelayWaiter {
        QPointer<QTcpSocket> socket;
        QByteArray recvBuf;
        QString tokenHex;
        QString sideHex;
        bool handshakeDone = false;
        QPointer<QTcpSocket> peerSocket;
    };

    void onNewMailboxConnection();
    void onMailboxReadyRead(WsClientCtx* ctx);
    void handleWsTextFrame(WsClientCtx* ctx, const QByteArray& jsonPayload);
    void sendWsTextFrame(QTcpSocket* sock, const QJsonObject& obj);
    void sendWsRawFrame(QTcpSocket* sock, quint8 opcode, const QByteArray& payload);

    void onNewTransitConnection();
    void onTransitReadyRead(RelayWaiter* w);

    QTcpServer* m_mailboxServer = nullptr;
    QTcpServer* m_transitServer = nullptr;

    int m_nextNameplate = 1;
    QHash<QString, QString> m_nameplateToMailbox; // "1" -> "mb-..."
    QHash<QString, QSet<QString>> m_nameplateClaims;
    QHash<QString, MailboxRoom> m_mailboxes;
    QList<WsClientCtx*> m_wsClients;

    QList<RelayWaiter*> m_relayClients;
    QHash<QString, RelayWaiter*> m_waitingByToken;
    int m_activeRelayBridges = 0;
};

} // namespace zendrop
