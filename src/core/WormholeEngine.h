#pragma once

#include "Config.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <openssl/evp.h>

namespace zendrop {

struct RemoteOfferInfo {
    QString sessionId;
    QString senderName;
    QString verifierCode; // Derived from HKDF(masterKey, "wormhole:verifier")
    bool isDirectoryBundle = false;
    QString primaryName;
    int fileCount = 0;
    qint64 transferBytes = 0;     // Compressed/wire bytes over Transit
    qint64 uncompressedBytes = 0; // Original total bytes
    QString expectedSha256;       // Optional sender-advertised SHA-256 from app_versions.zendrop
    QStringList previewFileNames;
};

class WormholeEngine : public QObject {
    Q_OBJECT
public:
    enum class State {
        Idle = 0,
        ConnectingMailbox,
        InvitationReady,
        JoiningCode,
        PeerAuthenticatedPending,
        EstablishingTransit,
        ChannelConfirmed,
        Transferring,
        Completed,
        Declined,
        Expired,
        Cancelled,
        Failed
    };
    Q_ENUM(State)

    static constexpr const char* kDefaultAppId = "lothar.com/wormhole/text-or-file-xfer";

    explicit WormholeEngine(ConfigStore* config, QObject* parent = nullptr);
    ~WormholeEngine() override;

    // Cryptographic & PGP-code static utilities (exposed for unit & interop testing)
    static bool isCryptoAvailable(QString* detailOut = nullptr);
    static bool validateCodeSyntax(const QString& rawCode,
                                   QString* normalizedOut = nullptr,
                                   QString* nameplateOut = nullptr,
                                   QString* errorOut = nullptr);
    static QString generateWordsForBytes(const QByteArray& entropyBytes);
    static QStringList suggestWords(const QString& prefix, bool oddPosition, int maxResults = 6);

    static QByteArray hkdfSha256(const QByteArray& ikm,
                                 int outLen,
                                 const QByteArray& info,
                                 const QByteArray& salt = {});
    static QByteArray derivePhaseKey(const QByteArray& masterKey,
                                     const QString& sideHex,
                                     const QString& phase);
    static bool secretBoxSeal(const QByteArray& key32,
                              const QByteArray& nonce24,
                              const QByteArray& plaintext,
                              QByteArray* outNonceAndCipher);
    static bool secretBoxOpen(const QByteArray& key32,
                              const QByteArray& nonceAndCipher,
                              QByteArray* outPlaintext);
    static bool spake2SymmetricStart(const QByteArray& password,
                                     const QByteArray& appId,
                                     QByteArray* privScalarLe32Out,
                                     QByteArray* pubMsg33Out,
                                     QString* errOut = nullptr);
    static bool spake2SymmetricFinish(const QByteArray& password,
                                      const QByteArray& appId,
                                      const QByteArray& privScalarLe32,
                                      const QByteArray& ourPubMsg33,
                                      const QByteArray& peerPubMsg33,
                                      QByteArray* sharedKey32Out,
                                      QString* errOut = nullptr);

    // Runtime state accessors
    State state() const { return m_state; }
    QString stateString() const;
    bool isActive() const;
    bool isSender() const { return m_isSender; }
    QString sessionId() const { return m_sessionId; }
    QString invitationCode() const { return m_code; }
    int expiryRemainingSec() const;
    QString verifierCode() const { return m_verifierShort; }
    QString transportMode() const { return m_transportMode; } // "" | "Direct P2P" | "Encrypted Relay"
    QString peerDisplayName() const { return m_peerName; }
    QString statusDetail() const { return m_statusDetail; }
    QString lastError() const { return m_lastError; }
    RemoteOfferInfo currentOffer() const { return m_offer; }
    QStringList sourcePaths() const { return m_sourcePaths; }
    bool isTextNote() const { return m_isTextNote; }
    bool isPaused() const { return m_paused; }
    qint64 bytesTransferred() const { return m_bytesDone; }
    qint64 bytesTotal() const { return m_bytesTotal; }
    double speedBytesPerSec() const;

    // Sender & Receiver workflows
    bool startSendInvitation(const QStringList& localPaths, QString* errorOut = nullptr, bool isTextNote = false);
    bool startReceiveWithCode(const QString& rawCode, QString* errorOut = nullptr);
    void acceptIncomingOffer(const QString& conflictPolicy = {});
    void declineIncomingOffer();
    bool pauseTransfer();
    bool resumeTransfer();
    void cancelActiveSession();
    void releaseAllResources();

    // Test hook
    void setTestCorruptTransitByte(bool enable) { m_testCorruptByte = enable; }

signals:
    void stateChanged();
    void invitationCreated(const QString& code, int expirySec);
    // Fired on BOTH endpoints strictly when SPAKE2 + encrypted version/offer pass authentication:
    void senderPeerAuthenticated(const QString& sessionId,
                                 const QString& peerName,
                                 const QString& verifierCode,
                                 int fileCount,
                                 qint64 totalBytes,
                                 const QStringList& previewNames);
    void receiverOfferAuthenticated(const RemoteOfferInfo& offer);
    // Fired on BOTH endpoints strictly when recipient accepted AND authenticated Transit channel ("go\n") is ready:
    void connectionConfirmed(const QString& sessionId,
                             const QString& peerName,
                             const QString& transportMode);
    void progressUpdated(qint64 transferredBytes, qint64 totalBytes, double bytesPerSec);
    void transferSucceeded(const QString& sessionId,
                           bool wasSender,
                           const QString& peerName,
                           const QString& summary,
                           int fileCount,
                           qint64 totalBytes,
                           const QString& sha256Hex,
                           const QString& savedPath,
                           const QString& transportMode);
    void sessionEnded(State terminalState, const QString& reason);

private:
    struct TransitCandidate {
        QPointer<QTcpSocket> socket;
        bool isRelay = false;
        QString description;
        QByteArray recvBuf;
        QString step; // "relay" | "handshake" | "wait_go" | "records" | "closed"
    };

    bool prepareSendPayload(const QStringList& localPaths, QString* errorOut);
    bool connectMailboxSocket(const QString& urlStr, QString* errorOut);
    void onWsSocketConnected();
    void onWsSocketReadyRead();
    void sendWsJson(const QJsonObject& obj);
    void sendWsFrame(quint8 opcode, const QByteArray& payload);
    void handleMailboxJson(const QJsonObject& m);
    void sendMailboxAdd(const QString& phase, const QByteArray& rawBody);
    void sendEncryptedPhase(const QString& phase, const QJsonObject& obj);
    void processPeerMailboxMessage(const QString& peerSide, const QString& phase, const QByteArray& body);
    void drainOrderedPeerAppPhases();
    void handleDecryptedPeerAppJson(const QJsonObject& obj);

    QJsonObject buildOurTransitDict();
    void parsePeerTransitDict(const QJsonObject& transitObj);
    void startTransitEstablishment();
    void launchDirectTransitAttempts();
    void launchRelayTransitAttempts();
    void attachTransitSocket(QTcpSocket* sock, bool isRelay, const QString& desc);
    void onTransitCandidateReadyRead(TransitCandidate* cand);
    void promoteWinningTransit(TransitCandidate* winner);

    void beginAuthenticatedDataStream();
    void pumpNextSendRecord();
    void sendTransitRecord(const QByteArray& plaintext);
    void onWinningTransitReadyRead();
    void handleInboundTransitRecord(const QByteArray& plaintext);
    bool finalizeReceivedPayload(QString* finalDestOut, QString* shaHexOut, QString* errOut);

    void closeMailboxGracefully(const QString& mood);
    void transitionToTerminal(State termState, const QString& reason, const QString& mood);
    void wipeSensitiveKeys();

    ConfigStore* m_config = nullptr;
    State m_state = State::Idle;
    bool m_isSender = false;
    QString m_sessionId;
    QString m_appId;
    QString m_ourSide;
    QString m_peerSide;
    QString m_nameplate;
    bool m_nameplateReleased = false;
    QString m_mailboxId;
    bool m_mailboxClosed = false;
    QString m_code;
    QString m_peerName;
    QString m_statusDetail;
    QString m_lastError;
    QString m_transportMode;
    QString m_conflictPolicy;

    // WebSocket state
    QPointer<QTcpSocket> m_wsSocket; // QTcpSocket or QSslSocket
    QString m_wsHost;
    quint16 m_wsPort = 80;
    QString m_wsPath;
    bool m_wsUpgraded = false;
    QByteArray m_wsRecvBuf;
    int m_wsMsgSeq = 0;

    // SPAKE2 & subkeys
    QByteArray m_spakePrivLe32;
    QByteArray m_spakeOurPub33;
    QByteArray m_masterKey32;
    bool m_hasMasterKey = false;
    bool m_keyConfirmed = false;
    QString m_verifierShort;
    QByteArray m_transitKey32;
    QByteArray m_txRecordKey32;
    QByteArray m_rxRecordKey32;
    quint64 m_txRecordNonce = 0;
    quint64 m_rxExpectedNonce = 0;

    // Mailbox ordering
    int m_nextTxAppPhase = 0;
    int m_nextRxAppPhase = 0;
    QList<QPair<QString, QByteArray>> m_outboundPreVerifyQueue;
    QList<QPair<QString, QByteArray>> m_stashedPreKeyPeerMsgs; // (phase, body)
    QHash<int, QByteArray> m_pendingRxAppPhases;

    // Staging & Offer metadata
    RemoteOfferInfo m_offer;
    QStringList m_sourcePaths;
    bool m_isTextNote = false;
    bool m_paused = false;
    qint64 m_speedBaseBytes = 0;
    bool m_offerEmittedToUi = false;
    bool m_senderAuthEmitted = false;
    QString m_sendPayloadPath;
    bool m_sendPayloadIsTempZip = false;
    QFile m_streamFile;
    QString m_recvPartPath;
    EVP_MD_CTX* m_shaCtx = nullptr;
    QString m_computedStreamShaHex;
    qint64 m_bytesDone = 0;
    qint64 m_bytesTotal = 0;
    bool m_waitingFinalAck = false;
    bool m_testCorruptByte = false;

    // Transit listeners & candidates
    QTcpServer* m_directListener = nullptr;
    struct EndpointHint {
        QString host;
        quint16 port = 0;
        bool isRelay = false;
    };
    QList<EndpointHint> m_peerDirectHints;
    QList<EndpointHint> m_relayHints;
    QList<TransitCandidate*> m_candidates;
    TransitCandidate* m_winner = nullptr;
    QByteArray m_recordRecvBuf;

    // Timers
    QTimer m_mailboxConnectTimer;
    QTimer m_expiryTimer;
    QTimer m_relayDelayTimer;
    QTimer m_transitTimeoutTimer;
    QElapsedTimer m_expiryElapsed;
    int m_expiryTotalSec = 300;
    QElapsedTimer m_transferClock;
};

} // namespace zendrop
