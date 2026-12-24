#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QProcess>
#include <QSocketNotifier>
#include <QTimer>
#include <QUdpSocket>

namespace zendrop {

struct DiscoveredPeer {
    QString deviceId;
    QString displayName;
    QString customAlias;
    QString disambiguatedName;
    QString avatarId = QStringLiteral("wave");
    QString host;
    quint16 port = 0;
    int protocolVersion = 1;
    bool compatible = true;
    bool trusted = false;
    QString source; // avahi | lan_multicast | manual
    qint64 lastSeenMs = 0;
};

class DiscoveryService : public QObject {
    Q_OBJECT
public:
    explicit DiscoveryService(QObject* parent = nullptr);
    ~DiscoveryService() override;

    void configure(const QString& selfDeviceId,
                   const QString& displayName,
                   const QString& avatarId,
                   quint16 listenPort,
                   const QString& preferredInterface = {},
                   quint16 multicastPortOverride = 0);

    void setDiscoverable(bool enabled);
    void startBrowsing();
    void stopBrowsing();
    bool isBrowsing() const { return m_browsing; }
    void stopAll();

    void refreshNow();
    void handleNetworkInterfaceChange();
    void addManualPeer(const DiscoveredPeer& peer);
    void markTrustedState(const QHash<QString, bool>& trustedMap,
                          const QHash<QString, QString>& aliasMap = {});
    QList<DiscoveredPeer> peers() const;
    bool findPeer(const QString& deviceId, DiscoveredPeer* out) const;

    // Testability helper: directly process a wire beacon packet
    void ingestBeaconPacket(const QByteArray& datagram, const QHostAddress& sender);
    void expireStalePeers(qint64 nowMs = 0);

signals:
    void peersChanged();
    void peerDiscovered(const DiscoveredPeer& peer);
    void peerRemoved(const QString& deviceId);
    void networkInterfaceChanged();

private:
    void setupNetlinkWatcher();
    void teardownNetlinkWatcher();
    void rebindMulticastListener();
    void startAvahiPublish();
    void stopAvahiPublish();
    void startAvahiBrowse();
    void stopAvahiBrowse();
    void parseAvahiBrowseLine(const QString& line);
    void sendMulticastBeacon(bool goodbye = false);
    void onUdpReadyRead();
    void recomputeDisambiguatedNames();
    void upsertPeer(const DiscoveredPeer& incoming);

    QString m_selfId;
    QString m_displayName;
    QString m_avatarId = QStringLiteral("wave");
    quint16 m_listenPort = 0;
    QString m_preferredInterface;
    quint16 m_multicastPort = 41927;
    QHostAddress m_multicastGroup{QStringLiteral("239.255.77.88")};

    bool m_discoverable = false;
    bool m_browsing = false;

    QProcess* m_avahiPub = nullptr;
    QProcess* m_avahiBrowse = nullptr;
    QUdpSocket* m_udp = nullptr;
    QUdpSocket* m_beaconSender = nullptr;
    QTimer m_beaconTimer;
    QTimer m_expiryTimer;
    QTimer m_netlinkDebounceTimer;
    int m_netlinkFd = -1;
    QSocketNotifier* m_netlinkNotifier = nullptr;
    QHash<QString, DiscoveredPeer> m_peers;
    QHash<QString, bool> m_trustedMap;
    QHash<QString, QString> m_aliasMap;
};

} // namespace zendrop
