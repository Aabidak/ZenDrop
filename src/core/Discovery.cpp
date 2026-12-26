#include "Discovery.h"
#include "Protocol.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QStandardPaths>
#include <algorithm>
#include <fcntl.h>
#include <linux/rtnetlink.h>
#include <sys/socket.h>
#include <unistd.h>

namespace zendrop {

namespace {
constexpr qint64 kPeerTtlMs = 15000;
constexpr int kBeaconIntervalMs = 3500;
} // namespace

DiscoveryService::DiscoveryService(QObject* parent) : QObject(parent) {
    m_beaconTimer.setInterval(kBeaconIntervalMs);
    connect(&m_beaconTimer, &QTimer::timeout, this, [this]() {
        if (m_discoverable)
            sendMulticastBeacon(false);
    });

    m_expiryTimer.setInterval(3000);
    connect(&m_expiryTimer, &QTimer::timeout, this, [this]() {
        expireStalePeers();
    });

    m_netlinkDebounceTimer.setSingleShot(true);
    m_netlinkDebounceTimer.setInterval(600);
    connect(&m_netlinkDebounceTimer, &QTimer::timeout, this, &DiscoveryService::handleNetworkInterfaceChange);
}

DiscoveryService::~DiscoveryService() {
    stopAll();
}

void DiscoveryService::configure(const QString& selfDeviceId,
                                 const QString& displayName,
                                 const QString& avatarId,
                                 quint16 listenPort,
                                 const QString& preferredInterface,
                                 quint16 multicastPortOverride) {
    const bool changed = (m_displayName != displayName || m_avatarId != avatarId || m_listenPort != listenPort);
    m_selfId = selfDeviceId;
    m_displayName = displayName;
    m_avatarId = avatarId;
    m_listenPort = listenPort;
    m_preferredInterface = preferredInterface;
    if (multicastPortOverride > 0)
        m_multicastPort = multicastPortOverride;

    if (changed && m_discoverable) {
        stopAvahiPublish();
        startAvahiPublish();
        sendMulticastBeacon(false);
    }
}

void DiscoveryService::setDiscoverable(bool enabled) {
    if (m_discoverable == enabled)
        return;
    m_discoverable = enabled;
    if (enabled) {
        setupNetlinkWatcher();
        startAvahiPublish();
        sendMulticastBeacon(false);
        m_beaconTimer.start();
    } else {
        m_beaconTimer.stop();
        sendMulticastBeacon(true); // polite goodbye
        stopAvahiPublish();
        if (!m_browsing)
            teardownNetlinkWatcher();
    }
}

void DiscoveryService::rebindMulticastListener() {
    if (m_udp) {
        m_udp->disconnect(this);
        m_udp->close();
        m_udp->deleteLater();
        m_udp = nullptr;
    }
    m_udp = new QUdpSocket(this);
    if (m_udp->bind(QHostAddress::AnyIPv4, m_multicastPort,
                    QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        m_udp->setSocketOption(QAbstractSocket::MulticastTtlOption, 1); // Strictly local subnet only!
        m_udp->setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);
        bool joinedAny = false;
        for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
            const auto f = iface.flags();
            if (!f.testFlag(QNetworkInterface::IsUp) || !f.testFlag(QNetworkInterface::IsRunning) ||
                !f.testFlag(QNetworkInterface::CanMulticast)) {
                continue;
            }
            if (!m_preferredInterface.isEmpty() && iface.name() != m_preferredInterface)
                continue;
            if (m_udp->joinMulticastGroup(m_multicastGroup, iface))
                joinedAny = true;
        }
        if (!joinedAny)
            m_udp->joinMulticastGroup(m_multicastGroup);
        connect(m_udp, &QUdpSocket::readyRead, this, &DiscoveryService::onUdpReadyRead);
    }
}

void DiscoveryService::startBrowsing() {
    if (m_browsing)
        return;
    m_browsing = true;
    setupNetlinkWatcher();

    // Bind admin-scoped LAN multicast UDP listener (works offline on Wi-Fi, Ethernet, hotspot, and non-Avahi distros)
    if (!m_udp) {
        rebindMulticastListener();
    }

    startAvahiBrowse();
    if (!m_peers.isEmpty() && !m_expiryTimer.isActive())
        m_expiryTimer.start();
    if (m_discoverable)
        sendMulticastBeacon(false);
}

void DiscoveryService::stopBrowsing() {
    if (!m_browsing)
        return;
    m_browsing = false;
    m_expiryTimer.stop();
    stopAvahiBrowse();
    if (m_udp) {
        m_udp->close();
        m_udp->deleteLater();
        m_udp = nullptr;
    }
    if (!m_discoverable)
        teardownNetlinkWatcher();
}

void DiscoveryService::stopAll() {
    m_netlinkDebounceTimer.stop();
    setDiscoverable(false);
    stopBrowsing();
    teardownNetlinkWatcher();
    if (m_beaconSender) {
        m_beaconSender->close();
        m_beaconSender->deleteLater();
        m_beaconSender = nullptr;
    }
}

void DiscoveryService::setupNetlinkWatcher() {
    if (m_netlinkFd >= 0)
        return;
    const int fd = ::socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0)
        return;
    sockaddr_nl addr{};
    addr.nl_family = AF_NETLINK;
    addr.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return;
    }
    m_netlinkFd = fd;
    m_netlinkNotifier = new QSocketNotifier(m_netlinkFd, QSocketNotifier::Read, this);
    connect(m_netlinkNotifier, &QSocketNotifier::activated, this, [this](QSocketDescriptor, QSocketNotifier::Type) {
        if (m_netlinkFd < 0) return;
        char drainBuf[4096];
        bool sawNetChange = false;
        while (true) {
            const ssize_t n = ::recv(m_netlinkFd, drainBuf, sizeof(drainBuf), MSG_DONTWAIT);
            if (n <= 0) break;
            sawNetChange = true;
        }
        if (sawNetChange)
            m_netlinkDebounceTimer.start();
    });
}

void DiscoveryService::teardownNetlinkWatcher() {
    if (m_netlinkNotifier) {
        m_netlinkNotifier->setEnabled(false);
        m_netlinkNotifier->deleteLater();
        m_netlinkNotifier = nullptr;
    }
    if (m_netlinkFd >= 0) {
        ::close(m_netlinkFd);
        m_netlinkFd = -1;
    }
}

void DiscoveryService::handleNetworkInterfaceChange() {
    if (m_beaconSender) {
        m_beaconSender->close();
        m_beaconSender->deleteLater();
        m_beaconSender = nullptr;
    }
    if (m_browsing) {
        rebindMulticastListener();
        stopAvahiBrowse();
        startAvahiBrowse();
    }
    if (m_discoverable) {
        stopAvahiPublish();
        startAvahiPublish();
        sendMulticastBeacon(false);
    }
    expireStalePeers();
    emit networkInterfaceChanged();
}

void DiscoveryService::refreshNow() {
    expireStalePeers();
    if (m_browsing) {
        stopAvahiBrowse();
        startAvahiBrowse();
    }
    if (m_discoverable)
        sendMulticastBeacon(false);
}

void DiscoveryService::startAvahiPublish() {
    stopAvahiPublish();
    if (m_listenPort == 0 || m_selfId.isEmpty())
        return;
    const QString bin = QStandardPaths::findExecutable(QStringLiteral("avahi-publish-service"));
    if (bin.isEmpty())
        return;

    m_avahiPub = new QProcess(this);
    const QString svcName = QStringLiteral("ZenDrop-%1").arg(m_selfId.left(8));
    QStringList args{
        svcName,
        QStringLiteral("_zendrop._tcp"),
        QString::number(m_listenPort),
        QStringLiteral("id=") + m_selfId,
        QStringLiteral("name=") + m_displayName.left(40),
        QStringLiteral("avatar=") + m_avatarId,
        QStringLiteral("ver=%1").arg(kProtocolVersion)
    };
    m_avahiPub->start(bin, args);
}

void DiscoveryService::stopAvahiPublish() {
    if (!m_avahiPub)
        return;
    m_avahiPub->terminate();
    if (!m_avahiPub->waitForFinished(400))
        m_avahiPub->kill();
    m_avahiPub->deleteLater();
    m_avahiPub = nullptr;
}

void DiscoveryService::startAvahiBrowse() {
    stopAvahiBrowse();
    const QString bin = QStandardPaths::findExecutable(QStringLiteral("avahi-browse"));
    if (bin.isEmpty())
        return;

    m_avahiBrowse = new QProcess(this);
    connect(m_avahiBrowse, &QProcess::readyReadStandardOutput, this, [this]() {
        while (m_avahiBrowse && m_avahiBrowse->canReadLine()) {
            const QString line = QString::fromUtf8(m_avahiBrowse->readLine()).trimmed();
            parseAvahiBrowseLine(line);
        }
    });
    // Event-driven Avahi browser (zero polling)
    m_avahiBrowse->start(bin, QStringList{QStringLiteral("-r"), QStringLiteral("-p"), QStringLiteral("_zendrop._tcp")});
}

void DiscoveryService::stopAvahiBrowse() {
    if (!m_avahiBrowse)
        return;
    m_avahiBrowse->terminate();
    if (!m_avahiBrowse->waitForFinished(300))
        m_avahiBrowse->kill();
    m_avahiBrowse->deleteLater();
    m_avahiBrowse = nullptr;
}

void DiscoveryService::parseAvahiBrowseLine(const QString& line) {
    if (line.isEmpty()) return;
    const QStringList parts = line.split(QLatin1Char(';'));
    if (parts.isEmpty()) return;

    if (parts[0] == QLatin1String("-") && parts.size() >= 4) {
        const QString svc = parts[3];
        for (auto it = m_peers.begin(); it != m_peers.end();) {
            if (it->source == QLatin1String("avahi") && svc.contains(it->deviceId.left(8))) {
                const QString rid = it->deviceId;
                it = m_peers.erase(it);
                recomputeDisambiguatedNames();
                emit peerRemoved(rid);
                emit peersChanged();
                return;
            }
            ++it;
        }
        return;
    }

    if (parts[0] != QLatin1String("=") || parts.size() < 10)
        return;

    // =;iface;protocol;name;type;domain;hostname;address;port;txt
    const QString iface = parts[1].trimmed();
    const QString proto = parts[2].trimmed();
    const QString addr = parts[7].trimmed();
    const quint16 port = static_cast<quint16>(parts[8].toUInt());
    const QString txtRaw = parts.mid(9).join(QLatin1Char(';'));

    // Filter out local container/virtual bridge interfaces unless explicitly requested by user
    if (!m_preferredInterface.isEmpty()) {
        if (iface != m_preferredInterface)
            return;
    } else {
        static const QStringList virtualPrefixes{
            QStringLiteral("docker"), QStringLiteral("br-"), QStringLiteral("veth"),
            QStringLiteral("virbr"), QStringLiteral("lxc"), QStringLiteral("podman"),
            QStringLiteral("cni"), QStringLiteral("lo")
        };
        for (const QString& vp : virtualPrefixes) {
            if (iface == vp || iface.startsWith(vp))
                return;
        }
    }
    // Avoid unscoped link-local IPv6 addresses that cannot be connected without %iface
    if (proto == QLatin1String("IPv6") && addr.startsWith(QLatin1String("fe80:"), Qt::CaseInsensitive) && !addr.contains(QLatin1Char('%')))
        return;

    QHash<QString, QString> txt;
    for (QString tok : txtRaw.split(QLatin1String("\" \""), Qt::SkipEmptyParts)) {
        tok.remove(QLatin1Char('"'));
        const int eq = tok.indexOf(QLatin1Char('='));
        if (eq > 0)
            txt.insert(tok.left(eq), tok.mid(eq + 1));
    }

    const QString id = txt.value(QStringLiteral("id"));
    if (id.size() != 32 || id == m_selfId || port == 0 || addr.isEmpty())
        return;

    DiscoveredPeer p;
    p.deviceId = id;
    p.displayName = txt.value(QStringLiteral("name"), QStringLiteral("ZenDrop Device")).left(48);
    p.avatarId = txt.value(QStringLiteral("avatar"), QStringLiteral("wave"));
    p.host = addr;
    p.port = port;
    p.protocolVersion = txt.value(QStringLiteral("ver"), QStringLiteral("1")).toInt();
    p.compatible = (p.protocolVersion == kProtocolVersion);
    p.source = QStringLiteral("avahi");
    p.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
    upsertPeer(p);
}

void DiscoveryService::sendMulticastBeacon(bool goodbye) {
    if (m_selfId.isEmpty() || m_listenPort == 0)
        return;

    QJsonObject obj;
    obj[QStringLiteral("magic")] = QStringLiteral("ZDRP_DISC");
    obj[QStringLiteral("ver")] = static_cast<int>(kProtocolVersion);
    obj[QStringLiteral("id")] = m_selfId;
    obj[QStringLiteral("name")] = m_displayName.left(48);
    obj[QStringLiteral("avatar")] = m_avatarId;
    obj[QStringLiteral("port")] = static_cast<int>(m_listenPort);
    obj[QStringLiteral("bye")] = goodbye;

    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (!m_beaconSender) {
        m_beaconSender = new QUdpSocket(this);
        m_beaconSender->bind(QHostAddress::AnyIPv4, 0, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
        m_beaconSender->setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
        m_beaconSender->setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);
    }

    static const QStringList virtualPrefixes{
        QStringLiteral("docker"), QStringLiteral("br-"), QStringLiteral("veth"),
        QStringLiteral("virbr"), QStringLiteral("lxc"), QStringLiteral("podman"),
        QStringLiteral("cni"), QStringLiteral("lo")
    };
    bool sentAny = false;
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        const auto f = iface.flags();
        if (!f.testFlag(QNetworkInterface::IsUp) || !f.testFlag(QNetworkInterface::IsRunning) ||
            !f.testFlag(QNetworkInterface::CanMulticast)) {
            continue;
        }
        const QString iname = iface.name();
        if (!m_preferredInterface.isEmpty()) {
            if (iname != m_preferredInterface)
                continue;
        } else {
            bool isVirt = false;
            for (const QString& vp : virtualPrefixes) {
                if (iname == vp || iname.startsWith(vp)) {
                    isVirt = true;
                    break;
                }
            }
            if (isVirt)
                continue;
        }
        m_beaconSender->setMulticastInterface(iface);
        if (m_beaconSender->writeDatagram(payload, m_multicastGroup, m_multicastPort) >= 0)
            sentAny = true;
    }
    if (!sentAny) {
        m_beaconSender->writeDatagram(payload, m_multicastGroup, m_multicastPort);
    }
}

void DiscoveryService::onUdpReadyRead() {
    while (m_udp && m_udp->hasPendingDatagrams()) {
        QByteArray buf;
        buf.resize(static_cast<qsizetype>(qMin<qint64>(m_udp->pendingDatagramSize(), 2048)));
        QHostAddress sender;
        quint16 senderPort = 0;
        const qint64 n = m_udp->readDatagram(buf.data(), buf.size(), &sender, &senderPort);
        if (n > 0) {
            buf.resize(static_cast<qsizetype>(n));
            ingestBeaconPacket(buf, sender);
        }
    }
}

void DiscoveryService::ingestBeaconPacket(const QByteArray& datagram, const QHostAddress& sender) {
    if (datagram.size() > 1024)
        return;
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(datagram, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject())
        return;

    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("magic")).toString() != QLatin1String("ZDRP_DISC"))
        return;

    const QString id = o.value(QStringLiteral("id")).toString();
    if (id.size() != 32 || id == m_selfId)
        return;

    if (o.value(QStringLiteral("bye")).toBool(false)) {
        if (m_peers.remove(id) > 0) {
            recomputeDisambiguatedNames();
            emit peerRemoved(id);
            emit peersChanged();
        }
        return;
    }

    const int portNum = o.value(QStringLiteral("port")).toInt(0);
    if (portNum <= 0 || portNum > 65535)
        return;

    QString hostStr = sender.toString();
    if (hostStr.startsWith(QLatin1String("::ffff:")))
        hostStr = hostStr.mid(7);

    DiscoveredPeer p;
    p.deviceId = id;
    p.displayName = o.value(QStringLiteral("name")).toString(QStringLiteral("ZenDrop Device")).trimmed().left(48);
    if (p.displayName.isEmpty()) p.displayName = QStringLiteral("ZenDrop Device");
    p.avatarId = o.value(QStringLiteral("avatar")).toString(QStringLiteral("wave"));
    p.host = hostStr;
    p.port = static_cast<quint16>(portNum);
    p.protocolVersion = o.value(QStringLiteral("ver")).toInt(0);
    p.compatible = (p.protocolVersion == kProtocolVersion);
    p.source = QStringLiteral("lan_multicast");
    p.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
    upsertPeer(p);
}

void DiscoveryService::addManualPeer(const DiscoveredPeer& peer) {
    DiscoveredPeer copy = peer;
    copy.source = QStringLiteral("manual");
    copy.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
    if (copy.deviceId.isEmpty())
        copy.deviceId = QStringLiteral("manual-%1-%2").arg(copy.host).arg(copy.port);
    upsertPeer(copy);
}

void DiscoveryService::upsertPeer(const DiscoveredPeer& incoming) {
    const bool existed = m_peers.contains(incoming.deviceId);
    const DiscoveredPeer prev = m_peers.value(incoming.deviceId);

    DiscoveredPeer next = incoming;
    next.trusted = m_trustedMap.value(incoming.deviceId, false);
    next.customAlias = m_aliasMap.value(incoming.deviceId);
    m_peers.insert(next.deviceId, next);
    if (m_browsing && !m_expiryTimer.isActive())
        m_expiryTimer.start();

    const bool metadataChanged = !existed ||
        prev.displayName != next.displayName ||
        prev.customAlias != next.customAlias ||
        prev.host != next.host ||
        prev.port != next.port ||
        prev.compatible != next.compatible ||
        prev.trusted != next.trusted;

    if (metadataChanged) {
        recomputeDisambiguatedNames();
        if (!existed)
            emit peerDiscovered(m_peers.value(next.deviceId));
        emit peersChanged();
    }
}

void DiscoveryService::expireStalePeers(qint64 nowMs) {
    if (nowMs == 0)
        nowMs = QDateTime::currentMSecsSinceEpoch();
    QStringList removed;
    for (auto it = m_peers.begin(); it != m_peers.end();) {
        if (it->source != QLatin1String("manual") && (nowMs - it->lastSeenMs) > kPeerTtlMs) {
            removed.append(it->deviceId);
            it = m_peers.erase(it);
        } else {
            ++it;
        }
    }
    if (m_peers.isEmpty() && m_expiryTimer.isActive()) {
        m_expiryTimer.stop();
    }
    if (!removed.isEmpty()) {
        recomputeDisambiguatedNames();
        for (const QString& rid : removed)
            emit peerRemoved(rid);
        emit peersChanged();
    }
}

void DiscoveryService::markTrustedState(const QHash<QString, bool>& trustedMap,
                                        const QHash<QString, QString>& aliasMap) {
    m_trustedMap = trustedMap;
    m_aliasMap = aliasMap;
    bool changed = false;
    for (auto it = m_peers.begin(); it != m_peers.end(); ++it) {
        const bool t = m_trustedMap.value(it->deviceId, false);
        const QString al = m_aliasMap.value(it->deviceId);
        if (it->trusted != t || it->customAlias != al) {
            it->trusted = t;
            it->customAlias = al;
            changed = true;
        }
    }
    if (changed) {
        recomputeDisambiguatedNames();
        emit peersChanged();
    }
}

void DiscoveryService::recomputeDisambiguatedNames() {
    QHash<QString, int> nameCounts;
    for (const auto& p : std::as_const(m_peers)) {
        const QString base = !p.customAlias.trimmed().isEmpty() ? p.customAlias.trimmed() : p.displayName;
        nameCounts[base.toLower()]++;
    }

    for (auto it = m_peers.begin(); it != m_peers.end(); ++it) {
        const QString base = !it->customAlias.trimmed().isEmpty() ? it->customAlias.trimmed() : it->displayName;
        if (nameCounts.value(base.toLower()) > 1) {
            it->disambiguatedName = QStringLiteral("%1 (%2)")
                .arg(base, it->deviceId.left(4).toUpper());
        } else {
            it->disambiguatedName = base;
        }
    }
}

QList<DiscoveredPeer> DiscoveryService::peers() const {
    QList<DiscoveredPeer> out = m_peers.values();
    std::sort(out.begin(), out.end(), [](const DiscoveredPeer& a, const DiscoveredPeer& b) {
        if (a.trusted != b.trusted) return a.trusted;
        return a.disambiguatedName.localeAwareCompare(b.disambiguatedName) < 0;
    });
    return out;
}

bool DiscoveryService::findPeer(const QString& deviceId, DiscoveredPeer* out) const {
    auto it = m_peers.constFind(deviceId);
    if (it == m_peers.constEnd())
        return false;
    if (out) *out = it.value();
    return true;
}

} // namespace zendrop
