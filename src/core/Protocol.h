#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <cstdint>

namespace zendrop {

constexpr char kFrameMagic[4] = {'Z', 'D', 'R', 'P'};
constexpr uint8_t kProtocolVersion = 1;
constexpr uint32_t kFrameHeaderBytes = 10; // 4 magic + 1 ver + 1 type + 4 big-endian length
constexpr uint32_t kMaxControlFrameBytes = 256 * 1024;
constexpr uint32_t kMaxManifestFrameBytes = 2 * 1024 * 1024; // Bounded 2 MiB manifest cap for 3,000..10,000-file folders
constexpr uint32_t kMaxChunkFrameBytes = 256 * 1024;
constexpr uint32_t kDefaultChunkBytes = 64 * 1024;
constexpr int kMaxFilesPerTransfer = 10000;
constexpr qint64 kMaxSingleTransferBytes = 64LL * 1024 * 1024 * 1024; // 64 GiB manifest cap (overflow guard)
constexpr qint64 kTimestampSkewSec = 120;
constexpr int kRequestExpirySec = 45;

enum class MsgType : uint8_t {
    Hello = 0x01,
    HelloAck = 0x02,
    ConnectRequest = 0x03,
    ConnectDecision = 0x04,
    SessionConfirmed = 0x05,
    TransferOffer = 0x10,
    TransferDecision = 0x11,
    ChunkData = 0x12,
    FileComplete = 0x13,
    TransferComplete = 0x14,
    TransferCancel = 0x15,
    FileRequest = 0x16,
    TransferPause = 0x17,
    TransferResume = 0x18,
    Disconnect = 0x20,
    Ping = 0x21,
    Pong = 0x22,
    Error = 0x7F
};

struct Frame {
    uint8_t version = kProtocolVersion;
    MsgType type = MsgType::Error;
    QByteArray payload;
};

struct PairQrPayload {
    QString deviceId;
    QString fingerprint;
    QString displayName;
    QString host;
    quint16 port = 0;
    QString token;
    int protocolVersion = kProtocolVersion;
    bool valid = false;
};

class Protocol {
public:
    static QByteArray encodeFrame(MsgType type, const QByteArray& payload, uint8_t version = kProtocolVersion);
    static QByteArray encodeJson(MsgType type, const QJsonObject& obj, uint8_t version = kProtocolVersion);

    enum class DecodeStatus {
        NeedMoreData,
        Ok,
        InvalidMagic,
        UnsupportedVersion,
        OversizedFrame,
        InvalidMessageType
    };

    static DecodeStatus tryDecodeFrame(QByteArray& buffer, Frame* outFrame, QString* errorOut = nullptr);
    static bool parseJsonPayload(const QByteArray& payload, QJsonObject* outObj, QString* errorOut = nullptr);

    // Binary chunk payload: [uint8 tidLen][tid utf8][uint32_be fileIndex][uint64_be offset][raw data...]
    static QByteArray encodeChunkPayload(const QString& transferId, uint32_t fileIndex, uint64_t offset, const QByteArray& chunk);
    static bool decodeChunkPayload(const QByteArray& payload, QString* transferIdOut, uint32_t* fileIndexOut, uint64_t* offsetOut, QByteArray* dataOut);

    // Authenticated local QR pairing URI
    static QString encodePairQrUri(const PairQrPayload& p);
    static PairQrPayload decodePairQrUri(const QString& uri);
};

// Bounded anti-replay nonce & timestamp validator
class ReplayGuard {
public:
    bool accept(const QString& nonce, qint64 timestampSec, qint64 nowSec = 0);
    int size() const { return m_seen.size(); }

private:
    void prune(qint64 nowSec);
    QHash<QString, qint64> m_seen;
};

// Per-IP and global request rate limiter
class RateLimiter {
public:
    explicit RateLimiter(int maxPerPeerPerMin = 5, int maxGlobalPerMin = 20);
    bool allow(const QString& peerKey, qint64 nowSec = 0);

private:
    int m_maxPerPeer;
    int m_maxGlobal;
    QHash<QString, QList<qint64>> m_peerHits;
    QList<qint64> m_globalHits;
};

} // namespace zendrop
