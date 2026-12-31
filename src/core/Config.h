#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <sqlite3.h>

namespace zendrop {

struct AppSettings {
    int schemaVersion = 2;
    bool onboardingCompleted = false;
    bool zendropEnabled = true;          // Master ZenDrop On / Off switch (stops discovery & listener when false)
    bool allowIncomingRequests = true;   // Allow incoming connection/transfer requests
    QString deviceName = QStringLiteral("Linux Device");
    QString avatarId = QStringLiteral("wave"); // wave | compass | shield | terminal | spark | leaf
    QString receiveDir;
    bool discoverable = false; // privacy-first default until explicit user opt-in
    bool hiddenTrustedOnly = false;
    bool requireRequestConfirm = true;
    bool requireTransferConfirm = true;
    bool animationsEnabled = true;
    QString animationPreset = QStringLiteral("signature"); // elegant (1.60s) | signature (2.05s) | cinematic (2.40s)
    double animationIntensity = 0.85;
    double frostedBlurStrength = 1.00; // 0.00 (clear) .. 1.50 (deep frosted glass), default 1.00
    bool reducedMotion = false;
    bool multiMonitorAnimation = false;
    QString accentColor = QStringLiteral("#38bdf8");
    QString themeMode = QStringLiteral("system"); // system | dark | light | adaptive | caelestia
    bool highContrast = false;
    bool notificationSounds = true;
    double notificationSoundVolume = 0.85; // 0.00 (mute) .. 1.25 (125%), default 0.85
    bool respectDnd = true;
    bool respectFullscreen = true;
    int maxConcurrentTransfers = 2;
    int bandwidthLimitKbps = 0; // 0 = unlimited
    int historyRetentionDays = 30;
    bool autoStart = false;
    bool backgroundReceiving = false; // opt-in
    QString conflictPolicy = QStringLiteral("keep_both"); // keep_both | skip | replace
    QString preferredInterface; // empty = all LAN interfaces
    QString discoveryViewMode = QStringLiteral("radar"); // radar | list
    quint16 listenPort = 0; // 0 = ephemeral OS port (or fixed port if configured)

    // Optional Magic Wormhole Remote Sharing configuration (lazy-loaded only when Remote is used)
    QString remoteMailboxUrl = QStringLiteral("wss://relay.magic-wormhole.io/v1");
    QString remoteTransitRelay = QStringLiteral("tcp:transit.magic-wormhole.io:4001");
    bool remoteAllowDirectP2p = true;
    bool remoteAllowRelayFallback = true;
    int remoteCodeWords = 2;          // 2..4 PGP words (e.g. 7-guitarist-revenge)
    int remoteInviteExpirySec = 300;  // One-time invitation TTL in seconds
};

inline bool isRuntimeNetworkingPermitted(const AppSettings& s) {
    return s.zendropEnabled && (s.onboardingCompleted || s.backgroundReceiving);
}

struct TrustedPeer {
    QString deviceId;
    QString fingerprint;
    QString displayName;
    QString avatarId;
    bool autoAcceptTransfers = false;
    qint64 addedAt = 0;
    qint64 lastSeen = 0;
    QString customAlias;

    QString effectiveName() const {
        const QString alias = customAlias.trimmed();
        return alias.isEmpty() ? displayName : alias;
    }
};

struct HistoryEntry {
    QString transferId;
    QString direction; // send | receive
    QString transport = QStringLiteral("nearby"); // nearby | remote
    QString routeMode = QStringLiteral("Direct TLS 1.3"); // Direct TLS 1.3 | Direct P2P | Encrypted Relay
    QString peerId;
    QString peerName;
    QString fileSummary;
    int fileCount = 1;
    qint64 totalBytes = 0;
    qint64 transferredBytes = 0;
    QString status; // completed | failed | cancelled | rejected
    bool verified = false;
    bool isTextNote = false;
    QString sha256;
    QString destPath;
    QStringList sourcePaths;
    QString errorMessage;
    qint64 createdAt = 0;
    qint64 finishedAt = 0;
};

class ConfigStore {
public:
    ConfigStore() = default;
    ~ConfigStore();

    ConfigStore(const ConfigStore&) = delete;
    ConfigStore& operator=(const ConfigStore&) = delete;

    bool init(const QString& customBaseDir = {}, QString* errorOut = nullptr);

    QString configDir() const { return m_configDir; }
    QString dataDir() const { return m_dataDir; }
    QString cacheDir() const { return m_cacheDir; }
    QString identityDir() const { return m_dataDir + QStringLiteral("/identity"); }
    QString settingsPath() const { return m_configDir + QStringLiteral("/settings.json"); }
    QString dbPath() const { return m_dataDir + QStringLiteral("/zendrop.sqlite"); }

    AppSettings settings() const { return m_settings; }
    void setTransientSettings(const AppSettings& s) { m_settings = s; }
    void reload() { loadSettings(); }
    bool saveSettings(const AppSettings& s, QString* errorOut = nullptr);
    QJsonObject settingsToJson() const;
    bool updateSettingFromJson(const QString& key, const QJsonValue& val, QString* errorOut = nullptr);

    // Trusted peers
    QList<TrustedPeer> listTrustedPeers() const;
    bool isTrusted(const QString& deviceId, const QString& fingerprint) const;
    bool findTrustedById(const QString& deviceId, TrustedPeer* out) const;
    bool upsertTrustedPeer(const TrustedPeer& peer);
    bool renameTrustedPeer(const QString& deviceId, const QString& customAlias);
    bool revokeTrustedPeer(const QString& deviceId);

    // Transfer history
    QList<HistoryEntry> listHistory(int limit = 100) const;
    bool findHistoryById(const QString& transferId, HistoryEntry* out) const;
    bool recordHistory(const HistoryEntry& entry);
    bool removeHistoryEntry(const QString& transferId);
    bool clearHistory();
    void pruneOldHistory();
    void cleanupStaleTempFiles(int maxAgeHours = 24);

    // Autostart XDG entry helper (opt-in)
    bool syncAutoStart(bool enable);

private:
    bool loadSettings();
    bool openDatabase(QString* errorOut);
    bool migrateDatabase(QString* errorOut);

    QString m_configDir;
    QString m_dataDir;
    QString m_cacheDir;
    AppSettings m_settings;
    sqlite3* m_db = nullptr;
};

} // namespace zendrop
