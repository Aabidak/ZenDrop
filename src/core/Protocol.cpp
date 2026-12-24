#include "Protocol.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QUrl>
#include <QUrlQuery>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace zendrop {

namespace {
bool isKnownMsgType(uint8_t t) {
    switch (static_cast<MsgType>(t)) {
    case MsgType::Hello:
    case MsgType::HelloAck:
    case MsgType::ConnectRequest:
    case MsgType::ConnectDecision:
    case MsgType::SessionConfirmed:
    case MsgType::TransferOffer:
    case MsgType::TransferDecision:
    case MsgType::ChunkData:
    case MsgType::FileComplete:
    case MsgType::TransferComplete:
    case MsgType::TransferCancel:
    case MsgType::FileRequest:
    case MsgType::TransferPause:
    case MsgType::TransferResume:
    case MsgType::Disconnect:
    case MsgType::Ping:
    case MsgType::Pong:
    case MsgType::Error:
        return true;
    }
    return false;
}
} // namespace

QByteArray Protocol::encodeFrame(MsgType type, const QByteArray& payload, uint8_t version) {
    QByteArray out;
    out.resize(static_cast<qsizetype>(kFrameHeaderBytes) + payload.size());
    out[0] = kFrameMagic[0];
    out[1] = kFrameMagic[1];
    out[2] = kFrameMagic[2];
    out[3] = kFrameMagic[3];
    out[4] = static_cast<char>(version);
    out[5] = static_cast<char>(type);
    const uint32_t len = static_cast<uint32_t>(payload.size());
    qToBigEndian(len, reinterpret_cast<uchar*>(out.data() + 6));
    if (!payload.isEmpty())
        std::memcpy(out.data() + kFrameHeaderBytes, payload.constData(), static_cast<size_t>(payload.size()));
    return out;
}

QByteArray Protocol::encodeJson(MsgType type, const QJsonObject& obj, uint8_t version) {
    return encodeFrame(type, QJsonDocument(obj).toJson(QJsonDocument::Compact), version);
}

Protocol::DecodeStatus Protocol::tryDecodeFrame(QByteArray& buffer, Frame* outFrame, QString* errorOut) {
    if (buffer.size() < static_cast<qsizetype>(kFrameHeaderBytes))
        return DecodeStatus::NeedMoreData;

    if (buffer[0] != kFrameMagic[0] || buffer[1] != kFrameMagic[1] ||
        buffer[2] != kFrameMagic[2] || buffer[3] != kFrameMagic[3]) {
        if (errorOut) *errorOut = QStringLiteral("Invalid frame magic header");
        return DecodeStatus::InvalidMagic;
    }

    const uint8_t version = static_cast<uint8_t>(buffer[4]);
    if (version != kProtocolVersion) {
        if (errorOut) *errorOut = QStringLiteral("Incompatible protocol version: %1").arg(version);
        return DecodeStatus::UnsupportedVersion;
    }

    const uint8_t rawType = static_cast<uint8_t>(buffer[5]);
    if (!isKnownMsgType(rawType)) {
        if (errorOut) *errorOut = QStringLiteral("Unknown message type: 0x%1").arg(rawType, 2, 16, QLatin1Char('0'));
        return DecodeStatus::InvalidMessageType;
    }

    const uint32_t len = qFromBigEndian<uint32_t>(reinterpret_cast<const uchar*>(buffer.constData() + 6));
    const MsgType mt = static_cast<MsgType>(rawType);
    const uint32_t maxAllowed = (mt == MsgType::ChunkData)
        ? (kMaxChunkFrameBytes + 80)
        : ((mt == MsgType::TransferOffer || mt == MsgType::TransferDecision)
           ? kMaxManifestFrameBytes
           : kMaxControlFrameBytes);
    if (len > maxAllowed) {
        if (errorOut) *errorOut = QStringLiteral("Frame exceeds maximum allowed size (%1 bytes)").arg(len);
        return DecodeStatus::OversizedFrame;
    }

    const qsizetype totalLen = static_cast<qsizetype>(kFrameHeaderBytes) + static_cast<qsizetype>(len);
    if (buffer.size() < totalLen)
        return DecodeStatus::NeedMoreData;

    if (outFrame) {
        outFrame->version = version;
        outFrame->type = mt;
        outFrame->payload = buffer.mid(static_cast<qsizetype>(kFrameHeaderBytes), static_cast<qsizetype>(len));
    }
    buffer.remove(0, totalLen);
    return DecodeStatus::Ok;
}

bool Protocol::parseJsonPayload(const QByteArray& payload, QJsonObject* outObj, QString* errorOut) {
    if (payload.size() > static_cast<qsizetype>(kMaxManifestFrameBytes)) {
        if (errorOut) *errorOut = QStringLiteral("Control JSON payload too large");
        return false;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut) *errorOut = QStringLiteral("Malformed JSON payload");
        return false;
    }
    if (outObj) *outObj = doc.object();
    return true;
}

QByteArray Protocol::encodeChunkPayload(const QString& transferId, uint32_t fileIndex, uint64_t offset, const QByteArray& chunk) {
    const QByteArray tidBytes = transferId.toUtf8().left(64);
    const int hdr = 1 + tidBytes.size() + 12;
    QByteArray out;
    out.resize(hdr + chunk.size());
    out[0] = static_cast<char>(static_cast<uint8_t>(tidBytes.size()));
    if (!tidBytes.isEmpty())
        std::memcpy(out.data() + 1, tidBytes.constData(), static_cast<size_t>(tidBytes.size()));
    qToBigEndian(fileIndex, reinterpret_cast<uchar*>(out.data() + 1 + tidBytes.size()));
    qToBigEndian(offset, reinterpret_cast<uchar*>(out.data() + 1 + tidBytes.size() + 4));
    if (!chunk.isEmpty())
        std::memcpy(out.data() + hdr, chunk.constData(), static_cast<size_t>(chunk.size()));
    return out;
}

bool Protocol::decodeChunkPayload(const QByteArray& payload, QString* transferIdOut, uint32_t* fileIndexOut, uint64_t* offsetOut, QByteArray* dataOut) {
    if (payload.size() < 13)
        return false;
    const uint8_t tidLen = static_cast<uint8_t>(payload[0]);
    const int hdr = 1 + static_cast<int>(tidLen) + 12;
    if (tidLen == 0 || tidLen > 64 || payload.size() < hdr)
        return false;
    if (transferIdOut)
        *transferIdOut = QString::fromUtf8(payload.constData() + 1, tidLen);
    if (fileIndexOut)
        *fileIndexOut = qFromBigEndian<uint32_t>(reinterpret_cast<const uchar*>(payload.constData() + 1 + tidLen));
    if (offsetOut)
        *offsetOut = qFromBigEndian<uint64_t>(reinterpret_cast<const uchar*>(payload.constData() + 1 + tidLen + 4));
    if (dataOut)
        *dataOut = payload.mid(hdr);
    return true;
}

QString Protocol::encodePairQrUri(const PairQrPayload& p) {
    QUrl url;
    url.setScheme(QStringLiteral("zendrop"));
    url.setHost(QStringLiteral("pair"));
    url.setPath(QStringLiteral("/v1"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("id"), p.deviceId);
    q.addQueryItem(QStringLiteral("fp"), p.fingerprint.toLower());
    q.addQueryItem(QStringLiteral("name"), p.displayName.left(48));
    q.addQueryItem(QStringLiteral("host"), p.host);
    q.addQueryItem(QStringLiteral("port"), QString::number(p.port));
    q.addQueryItem(QStringLiteral("tok"), p.token);
    q.addQueryItem(QStringLiteral("v"), QString::number(p.protocolVersion));
    url.setQuery(q);
    return url.toString(QUrl::FullyEncoded);
}

PairQrPayload Protocol::decodePairQrUri(const QString& uri) {
    PairQrPayload p;
    const QUrl url(uri.trimmed());
    if (!url.isValid() || url.scheme() != QLatin1String("zendrop") ||
        url.host() != QLatin1String("pair") || url.path() != QLatin1String("/v1")) {
        return p;
    }
    const QUrlQuery q(url);
    p.deviceId = q.queryItemValue(QStringLiteral("id"), QUrl::FullyDecoded).trimmed();
    p.fingerprint = q.queryItemValue(QStringLiteral("fp"), QUrl::FullyDecoded).trimmed().toLower();
    p.displayName = q.queryItemValue(QStringLiteral("name"), QUrl::FullyDecoded).trimmed().left(48);
    p.host = q.queryItemValue(QStringLiteral("host"), QUrl::FullyDecoded).trimmed();
    bool portOk = false;
    const int portNum = q.queryItemValue(QStringLiteral("port")).toInt(&portOk);
    p.token = q.queryItemValue(QStringLiteral("tok"), QUrl::FullyDecoded).trimmed();
    p.protocolVersion = q.queryItemValue(QStringLiteral("v")).toInt();

    auto isHex = [](const QString& s, int expectedLen) {
        if (s.size() != expectedLen) return false;
        for (const QChar c : s) {
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
                return false;
        }
        return true;
    };

    if (p.protocolVersion == kProtocolVersion &&
        portOk && portNum > 0 && portNum <= 65535 &&
        !p.host.isEmpty() &&
        isHex(p.deviceId, 32) &&
        isHex(p.fingerprint, 64) &&
        p.fingerprint.startsWith(p.deviceId) &&
        p.token.size() >= 16 && p.token.size() <= 64) {
        p.port = static_cast<quint16>(portNum);
        p.valid = true;
    }
    return p;
}

bool ReplayGuard::accept(const QString& nonce, qint64 timestampSec, qint64 nowSec) {
    if (nonce.size() < 16 || nonce.size() > 128)
        return false;
    if (nowSec == 0)
        nowSec = QDateTime::currentSecsSinceEpoch();
    if (std::llabs(nowSec - timestampSec) > kTimestampSkewSec)
        return false;
    prune(nowSec);
    if (m_seen.contains(nonce))
        return false;
    if (m_seen.size() >= 4096)
        m_seen.clear();
    m_seen.insert(nonce, nowSec);
    return true;
}

void ReplayGuard::prune(qint64 nowSec) {
    for (auto it = m_seen.begin(); it != m_seen.end();) {
        if (nowSec - it.value() > kTimestampSkewSec * 2)
            it = m_seen.erase(it);
        else
            ++it;
    }
}

RateLimiter::RateLimiter(int maxPerPeerPerMin, int maxGlobalPerMin)
    : m_maxPerPeer(maxPerPeerPerMin), m_maxGlobal(maxGlobalPerMin) {}

bool RateLimiter::allow(const QString& peerKey, qint64 nowSec) {
    if (nowSec == 0)
        nowSec = QDateTime::currentSecsSinceEpoch();
    const qint64 windowStart = nowSec - 60;

    while (!m_globalHits.isEmpty() && m_globalHits.first() < windowStart)
        m_globalHits.removeFirst();
    if (m_globalHits.size() >= m_maxGlobal)
        return false;

    if (!m_peerHits.contains(peerKey) && m_peerHits.size() >= 1024) {
        for (auto it = m_peerHits.begin(); it != m_peerHits.end();) {
            while (!it.value().isEmpty() && it.value().first() < windowStart)
                it.value().removeFirst();
            if (it.value().isEmpty())
                it = m_peerHits.erase(it);
            else
                ++it;
        }
        if (m_peerHits.size() >= 1024)
            return false;
    }

    auto& hits = m_peerHits[peerKey];
    while (!hits.isEmpty() && hits.first() < windowStart)
        hits.removeFirst();
    if (hits.size() >= m_maxPerPeer)
        return false;

    hits.append(nowSec);
    m_globalHits.append(nowSec);
    return true;
}

} // namespace zendrop
