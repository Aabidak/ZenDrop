#pragma once

#include "Config.h"
#include "Identity.h"
#include "Protocol.h"
#include "SafeFs.h"

#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <memory>
#include <openssl/evp.h>
#include <openssl/ssl.h>

namespace zendrop {

struct PeerSessionInfo {
    QString sessionId;
    QString peerDeviceId;
    QString peerFingerprint;
    QString peerShortFingerprint;
    QString peerDisplayName;
    QString peerAvatarId;
    QString peerHost;
    quint16 peerPort = 0;
    QString sasCode;
    bool trusted = false;
    bool qrVerified = false;
    bool initiator = false;
    int previewFileCount = 0;
    qint64 previewTotalBytes = 0;
    QStringList previewFileNames;
    QString state; // handshaking | pending | connected | disconnected | rejected | failed
};

struct TransferFileSpec {
    QString relativePath;
    QString localSourcePath;
    qint64 size = 0;
    QString sha256;
    qint64 resumeOffset = 0;
    QString resumePrefixSha256;
    QString partPath;
    QString finalPath;
    bool isDirectory = false;
    bool skipped = false;
    bool completed = false;
};

struct TransferState {
    QString transferId;
    QString sessionId;
    QString direction; // send | receive
    QString peerDeviceId;
    QString peerFingerprint;
    QString peerName;
    QString peerHost;
    quint16 peerPort = 0;
    QString status; // queued | offered | active | paused | completed | cancelled | failed | rejected
    QString errorMessage;
    bool isTextNote = false;
    QStringList sourcePaths;
    QList<TransferFileSpec> files;
    int currentFileIndex = 0;
    qint64 currentFileTransferredBytes = 0;
    qint64 totalBytes = 0;
    qint64 transferredBytes = 0;
    double speedBytesPerSec = 0.0;
    qint64 etaSeconds = -1;
    QString primaryDestPath;
    qint64 createdAt = 0;
};

class TransferEngine : public QObject {
    Q_OBJECT
public:
    TransferEngine(Identity* identity, ConfigStore* config, QObject* parent = nullptr);
    ~TransferEngine() override;

    bool startListening(quint16 port = 0, QString* errorOut = nullptr);
    void stopListening();
    void stopAllAndClose(const QString& reason = QStringLiteral("ZenDrop disabled"));
    quint16 listenPort() const { return m_server ? m_server->serverPort() : 0; }
    bool isListening() const { return m_server && m_server->isListening(); }

    // QR one-time pairing token management (local pairing)
    QString currentPairToken();
    QString buildLocalPairQrUri(const QString& localHost);

    // Connection management
    QString connectToPeer(const QString& host,
                          quint16 port,
                          const QString& expectedDeviceId = {},
                          const QString& expectedFingerprint = {},
                          const QString& pairToken = {},
                          int previewFileCount = 0,
                          qint64 previewTotalBytes = 0,
                          const QStringList& previewFileNames = {});
    void acceptConnection(const QString& sessionId, bool trustPeer = false, bool approvePreviewedTransfer = false);
    void declineConnection(const QString& sessionId);
    void cancelPendingConnection(const QString& sessionId);
    void disconnectSession(const QString& sessionId);

    // Sharing actions (once connected)
    QString sendFiles(const QString& sessionId,
                      const QStringList& localPaths,
                      QString* errorOut = nullptr,
                      bool isTextNote = false);
    void acceptTransfer(const QString& transferId, const QString& conflictPolicyOverride = {});
    void declineTransfer(const QString& transferId);
    bool pauseTransfer(const QString& transferId);
    bool resumeTransfer(const QString& transferId);
    void cancelTransfer(const QString& transferId);
    QString retryTransfer(const QString& transferId, QString* errorOut = nullptr);
    bool promoteQueuedTransfer(const QString& transferId);
    void clearFinishedTransfers();
    void requestFilesFromPeer(const QString& sessionId, const QString& note = {});

    // Introspection
    QList<PeerSessionInfo> activeSessions() const;
    QList<TransferState> activeTransfers() const;
    bool findSession(const QString& sessionId, PeerSessionInfo* out) const;
    bool findConnectedSessionForPeer(const QString& peerDeviceId, QString* sessionIdOut) const;

    // Test hook: simulate corrupted byte injection on next outgoing chunk (default false)
    void setTestCorruptOutgoingChunk(bool enable) { m_testCorruptChunk = enable; }
    void setRequestExpiryMs(int ms) { m_requestExpiryMs = qBound(200, ms, 120000); }
    void setConnectTimeoutMs(int ms) { m_connectTimeoutMs = qBound(200, ms, 60000); }

signals:
    void incomingConnectionRequest(const PeerSessionInfo& session);
    void connectionConfirmed(const PeerSessionInfo& session);
    void connectionRejected(const QString& sessionId, const QString& peerName, const QString& reason);
    void connectionFailed(const QString& sessionId, const QString& reason);
    void sessionDisconnected(const QString& sessionId, const QString& peerName);

    void incomingTransferOffer(const TransferState& transfer);
    void transferUpdated(const TransferState& transfer);
    void transferCompleted(const TransferState& transfer);
    void transferFailed(const TransferState& transfer);
    void peerRequestedFiles(const QString& sessionId, const QString& peerName, const QString& note);

private:
    struct SessionCtx {
        PeerSessionInfo info;
        QTcpSocket* socket = nullptr;
        SSL* ssl = nullptr;
        BIO* rbio = nullptr;
        BIO* wbio = nullptr;
        bool tlsHandshakeDone = false;
        bool helloDone = false;
        QByteArray readBuf;
        QString expectedDeviceId;
        QString expectedFingerprint;
        QString outgoingPairToken;
        QString localNonce;
        bool singleUsePreviewApproved = false;
        int approvedPreviewCount = 0;
        qint64 approvedPreviewBytes = 0;
        QStringList approvedPreviewNames;
        QStringList autoSendPathsOnConfirm;
        bool autoSendIsTextNote = false;
        QTimer* connectTimer = nullptr;
        QTimer* expiryTimer = nullptr;
        bool closing = false;
    };

    struct ActiveSendCtx {
        QString transferId;
        QString sessionId;
        int fd = -1;
        qint64 currentFileOffset = 0;
        QElapsedTimer speedClock;
        qint64 lastSpeedBytes = 0;
        qint64 lastSpeedMs = 0;
        QTimer* throttleTimer = nullptr;
        bool awaitingDecision = true;
        bool queued = false;
    };

    struct ActiveRecvCtx {
        QString transferId;
        QString sessionId;
        int fd = -1;
        qint64 currentFileOffset = 0;
        EVP_MD_CTX* shaCtx = nullptr;
        QElapsedTimer speedClock;
        qint64 lastSpeedBytes = 0;
        qint64 lastSpeedMs = 0;
        QString conflictPolicy;
    };

    bool initSslContexts(QString* errorOut);
    void onIncomingTcp();
    void attachSocketHandlers(const QString& sid);
    void pumpTls(const QString& sid);
    void flushBioWrite(SessionCtx* s);
    void sendTlsFrame(SessionCtx* s, const QByteArray& rawFrame);
    void onTlsHandshakeEstablished(SessionCtx* s);
    void processDecryptedBuffer(SessionCtx* s);
    void handleFrame(SessionCtx* s, const Frame& frame);

    void handleHello(SessionCtx* s, const QJsonObject& o, bool isAck);
    void handleConnectRequest(SessionCtx* s, const QJsonObject& o);
    void handleConnectDecision(SessionCtx* s, const QJsonObject& o);
    void handleSessionConfirmed(SessionCtx* s, const QJsonObject& o);
    void handleTransferOffer(SessionCtx* s, const QJsonObject& o);
    void handleTransferDecision(SessionCtx* s, const QJsonObject& o);
    void handleChunkData(SessionCtx* s, const QByteArray& payload);
    void handleFileComplete(SessionCtx* s, const QJsonObject& o);
    void handleTransferComplete(SessionCtx* s, const QJsonObject& o);
    void handleTransferCancel(SessionCtx* s, const QJsonObject& o);
    void handleTransferPause(SessionCtx* s, const QJsonObject& o);
    void handleTransferResume(SessionCtx* s, const QJsonObject& o);
    void handleFileRequest(SessionCtx* s, const QJsonObject& o);

    void dispatchQueuedSendOffer(const QString& transferId);
    void pumpTransferQueue();
    int countRunningOutgoingTransfers() const;
    void pumpNextSendChunk(const QString& transferId);
    void finishReceiveFile(ActiveRecvCtx* rctx, TransferState* ts);
    void closeReceiveFd(ActiveRecvCtx* rctx, bool unlinkPart);
    void closeSendFd(ActiveSendCtx* sctx);
    void finalizeTransferHistory(const TransferState& ts);
    void pruneTerminalTransfers();
    void cleanupSession(const QString& sid, bool notifyDisconnect, bool gracefulFlush = false);
    void failSession(SessionCtx* s, const QString& reason);

    Identity* m_identity = nullptr;
    ConfigStore* m_config = nullptr;
    QTcpServer* m_server = nullptr;
    SSL_CTX* m_serverSslCtx = nullptr;
    SSL_CTX* m_clientSslCtx = nullptr;

    ReplayGuard m_replayGuard;
    RateLimiter m_rateLimiter{24, 60};
    QString m_pairToken;
    qint64 m_pairTokenExpiresAt = 0;
    int m_requestExpiryMs = kRequestExpirySec * 1000;
    int m_connectTimeoutMs = 12000;
    bool m_testCorruptChunk = false;
    QStringList m_sendQueueOrder;

    QHash<QString, std::shared_ptr<SessionCtx>> m_sessions;
    QHash<QString, TransferState> m_transfers;
    QHash<QString, std::shared_ptr<ActiveSendCtx>> m_sendCtxs;
    QHash<QString, std::shared_ptr<ActiveRecvCtx>> m_recvCtxs;
};

} // namespace zendrop
