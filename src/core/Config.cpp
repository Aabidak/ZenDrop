#include "Config.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QStandardPaths>
#include <sys/stat.h>

namespace zendrop {

namespace {
constexpr int kCurrentDbVersion = 2;

QSet<QString> tableColumns(sqlite3* db, const char* tableName) {
    QSet<QString> cols;
    sqlite3_stmt* st = nullptr;
    const QByteArray sql = QByteArray("PRAGMA table_info(") + tableName + ");";
    if (sqlite3_prepare_v2(db, sql.constData(), -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char* cname = reinterpret_cast<const char*>(sqlite3_column_text(st, 1));
            if (cname)
                cols.insert(QString::fromUtf8(cname));
        }
        sqlite3_finalize(st);
    }
    return cols;
}
}

ConfigStore::~ConfigStore() {
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }
}

bool ConfigStore::init(const QString& customBaseDir, QString* errorOut) {
    const QString envOverride = qEnvironmentVariable("ZENDROP_HOME");
    const QString base = !customBaseDir.isEmpty() ? customBaseDir : envOverride;

    if (!base.isEmpty()) {
        m_configDir = base + QStringLiteral("/config");
        m_dataDir = base + QStringLiteral("/data");
        m_cacheDir = base + QStringLiteral("/cache");
    } else {
        const QString xdgCfg = qEnvironmentVariable("XDG_CONFIG_HOME",
                                                    QDir::homePath() + QStringLiteral("/.config"));
        const QString xdgData = qEnvironmentVariable("XDG_DATA_HOME",
                                                     QDir::homePath() + QStringLiteral("/.local/share"));
        const QString xdgCache = qEnvironmentVariable("XDG_CACHE_HOME",
                                                      QDir::homePath() + QStringLiteral("/.cache"));
        m_configDir = xdgCfg + QStringLiteral("/zendrop");
        m_dataDir = xdgData + QStringLiteral("/zendrop");
        m_cacheDir = xdgCache + QStringLiteral("/zendrop");
    }

    for (const QString& d : {m_configDir, m_dataDir, m_cacheDir}) {
        if (!QDir().mkpath(d)) {
            if (errorOut) *errorOut = QStringLiteral("Failed to create directory: ") + d;
            return false;
        }
    }
    ::chmod(QFile::encodeName(m_dataDir).constData(), 0700);

    // Default receiving directory
    const QString dl = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    m_settings.receiveDir = (!base.isEmpty())
        ? (base + QStringLiteral("/received"))
        : ((dl.isEmpty() ? QDir::homePath() + QStringLiteral("/Downloads") : dl) + QStringLiteral("/ZenDrop"));

    loadSettings();
    if (!openDatabase(errorOut))
        return false;
    pruneOldHistory();
    cleanupStaleTempFiles(24);
    return true;
}

bool ConfigStore::loadSettings() {
    QFile f(settingsPath());
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return false;

    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject())
        return false;

    const QJsonObject o = doc.object();
    const int loadedSchema = o.value(QStringLiteral("schemaVersion")).toInt(1);
    m_settings.schemaVersion = qMax(2, loadedSchema);
    m_settings.onboardingCompleted = o.value(QStringLiteral("onboardingCompleted")).toBool(false);
    m_settings.zendropEnabled = o.value(QStringLiteral("zendropEnabled")).toBool(true);
    m_settings.allowIncomingRequests = o.value(QStringLiteral("allowIncomingRequests")).toBool(true);
    const QString dname = o.value(QStringLiteral("deviceName")).toString().trimmed();
    if (!dname.isEmpty()) m_settings.deviceName = dname.left(48);
    m_settings.avatarId = o.value(QStringLiteral("avatarId")).toString(m_settings.avatarId);
    const QString rdir = o.value(QStringLiteral("receiveDir")).toString().trimmed();
    if (!rdir.isEmpty()) m_settings.receiveDir = rdir;
    m_settings.discoverable = o.value(QStringLiteral("discoverable")).toBool(false);
    m_settings.hiddenTrustedOnly = o.value(QStringLiteral("hiddenTrustedOnly")).toBool(false);
    m_settings.requireRequestConfirm = o.value(QStringLiteral("requireRequestConfirm")).toBool(true);
    m_settings.requireTransferConfirm = o.value(QStringLiteral("requireTransferConfirm")).toBool(true);
    m_settings.animationsEnabled = o.value(QStringLiteral("animationsEnabled")).toBool(true);
    const QString preset = o.value(QStringLiteral("animationPreset")).toString(QStringLiteral("signature")).trimmed().toLower();
    m_settings.animationPreset = (preset == QLatin1String("elegant") || preset == QLatin1String("cinematic"))
        ? preset
        : QStringLiteral("signature");
    m_settings.animationIntensity = qBound(0.25, o.value(QStringLiteral("animationIntensity")).toDouble(0.85), 1.0);
    m_settings.frostedBlurStrength = qBound(0.0, o.value(QStringLiteral("frostedBlurStrength")).toDouble(1.0), 1.5);
    m_settings.reducedMotion = o.value(QStringLiteral("reducedMotion")).toBool(false);
    m_settings.multiMonitorAnimation = o.value(QStringLiteral("multiMonitorAnimation")).toBool(false);
    m_settings.accentColor = o.value(QStringLiteral("accentColor")).toString(m_settings.accentColor);
    m_settings.themeMode = o.value(QStringLiteral("themeMode")).toString(m_settings.themeMode);
    m_settings.highContrast = o.value(QStringLiteral("highContrast")).toBool(false);
    if (loadedSchema < 2 && !o.contains(QStringLiteral("notificationSoundVolume"))) {
        // One-time v1 -> v2 Sonic Identity migration: pre-v2 configs had no UI sound control
        m_settings.notificationSounds = true;
    } else {
        m_settings.notificationSounds = o.value(QStringLiteral("notificationSounds")).toBool(true);
    }
    m_settings.notificationSoundVolume = qBound(0.0, o.value(QStringLiteral("notificationSoundVolume")).toDouble(0.85), 1.25);
    m_settings.respectDnd = o.value(QStringLiteral("respectDnd")).toBool(true);
    m_settings.respectFullscreen = o.value(QStringLiteral("respectFullscreen")).toBool(true);
    m_settings.maxConcurrentTransfers = qBound(1, o.value(QStringLiteral("maxConcurrentTransfers")).toInt(2), 4);
    m_settings.bandwidthLimitKbps = qMax(0, o.value(QStringLiteral("bandwidthLimitKbps")).toInt(0));
    m_settings.historyRetentionDays = qBound(1, o.value(QStringLiteral("historyRetentionDays")).toInt(30), 365);
    m_settings.autoStart = o.value(QStringLiteral("autoStart")).toBool(false);
    m_settings.backgroundReceiving = o.value(QStringLiteral("backgroundReceiving")).toBool(false);
    m_settings.conflictPolicy = o.value(QStringLiteral("conflictPolicy")).toString(m_settings.conflictPolicy);
    m_settings.preferredInterface = o.value(QStringLiteral("preferredInterface")).toString();
    m_settings.discoveryViewMode = o.value(QStringLiteral("discoveryViewMode")).toString(m_settings.discoveryViewMode);
    m_settings.listenPort = static_cast<quint16>(qBound(0, o.value(QStringLiteral("listenPort")).toInt(0), 65535));
    const QString rmb = o.value(QStringLiteral("remoteMailboxUrl")).toString().trimmed();
    if (!rmb.isEmpty()) m_settings.remoteMailboxUrl = rmb;
    if (o.contains(QStringLiteral("remoteTransitRelay")))
        m_settings.remoteTransitRelay = o.value(QStringLiteral("remoteTransitRelay")).toString().trimmed();
    m_settings.remoteAllowDirectP2p = o.value(QStringLiteral("remoteAllowDirectP2p")).toBool(true);
    m_settings.remoteAllowRelayFallback = o.value(QStringLiteral("remoteAllowRelayFallback")).toBool(true);
    m_settings.remoteCodeWords = qBound(2, o.value(QStringLiteral("remoteCodeWords")).toInt(2), 4);
    m_settings.remoteInviteExpirySec = qBound(5, o.value(QStringLiteral("remoteInviteExpirySec")).toInt(300), 1800);
    return true;
}

QJsonObject ConfigStore::settingsToJson() const {
    QJsonObject o;
    o[QStringLiteral("schemaVersion")] = m_settings.schemaVersion;
    o[QStringLiteral("onboardingCompleted")] = m_settings.onboardingCompleted;
    o[QStringLiteral("zendropEnabled")] = m_settings.zendropEnabled;
    o[QStringLiteral("allowIncomingRequests")] = m_settings.allowIncomingRequests;
    o[QStringLiteral("deviceName")] = m_settings.deviceName;
    o[QStringLiteral("avatarId")] = m_settings.avatarId;
    o[QStringLiteral("receiveDir")] = m_settings.receiveDir;
    o[QStringLiteral("discoverable")] = m_settings.discoverable;
    o[QStringLiteral("hiddenTrustedOnly")] = m_settings.hiddenTrustedOnly;
    o[QStringLiteral("requireRequestConfirm")] = m_settings.requireRequestConfirm;
    o[QStringLiteral("requireTransferConfirm")] = m_settings.requireTransferConfirm;
    o[QStringLiteral("animationsEnabled")] = m_settings.animationsEnabled;
    o[QStringLiteral("animationPreset")] = m_settings.animationPreset;
    o[QStringLiteral("animationIntensity")] = m_settings.animationIntensity;
    o[QStringLiteral("frostedBlurStrength")] = m_settings.frostedBlurStrength;
    o[QStringLiteral("reducedMotion")] = m_settings.reducedMotion;
    o[QStringLiteral("multiMonitorAnimation")] = m_settings.multiMonitorAnimation;
    o[QStringLiteral("accentColor")] = m_settings.accentColor;
    o[QStringLiteral("themeMode")] = m_settings.themeMode;
    o[QStringLiteral("highContrast")] = m_settings.highContrast;
    o[QStringLiteral("notificationSounds")] = m_settings.notificationSounds;
    o[QStringLiteral("notificationSoundVolume")] = m_settings.notificationSoundVolume;
    o[QStringLiteral("respectDnd")] = m_settings.respectDnd;
    o[QStringLiteral("respectFullscreen")] = m_settings.respectFullscreen;
    o[QStringLiteral("maxConcurrentTransfers")] = m_settings.maxConcurrentTransfers;
    o[QStringLiteral("bandwidthLimitKbps")] = m_settings.bandwidthLimitKbps;
    o[QStringLiteral("historyRetentionDays")] = m_settings.historyRetentionDays;
    o[QStringLiteral("autoStart")] = m_settings.autoStart;
    o[QStringLiteral("backgroundReceiving")] = m_settings.backgroundReceiving;
    o[QStringLiteral("conflictPolicy")] = m_settings.conflictPolicy;
    o[QStringLiteral("preferredInterface")] = m_settings.preferredInterface;
    o[QStringLiteral("discoveryViewMode")] = m_settings.discoveryViewMode;
    o[QStringLiteral("listenPort")] = m_settings.listenPort;
    o[QStringLiteral("remoteMailboxUrl")] = m_settings.remoteMailboxUrl;
    o[QStringLiteral("remoteTransitRelay")] = m_settings.remoteTransitRelay;
    o[QStringLiteral("remoteAllowDirectP2p")] = m_settings.remoteAllowDirectP2p;
    o[QStringLiteral("remoteAllowRelayFallback")] = m_settings.remoteAllowRelayFallback;
    o[QStringLiteral("remoteCodeWords")] = m_settings.remoteCodeWords;
    o[QStringLiteral("remoteInviteExpirySec")] = m_settings.remoteInviteExpirySec;
    return o;
}

bool ConfigStore::saveSettings(const AppSettings& s, QString* errorOut) {
    m_settings = s;
    m_settings.deviceName = m_settings.deviceName.trimmed().left(48);
    if (m_settings.deviceName.isEmpty())
        m_settings.deviceName = QStringLiteral("Linux Device");
    m_settings.animationIntensity = qBound(0.25, m_settings.animationIntensity, 1.0);
    m_settings.frostedBlurStrength = qBound(0.0, m_settings.frostedBlurStrength, 1.5);
    m_settings.notificationSoundVolume = qBound(0.0, m_settings.notificationSoundVolume, 1.25);
    const QString normPreset = m_settings.animationPreset.trimmed().toLower();
    m_settings.animationPreset = (normPreset == QLatin1String("elegant") || normPreset == QLatin1String("cinematic"))
        ? normPreset
        : QStringLiteral("signature");
    m_settings.maxConcurrentTransfers = qBound(1, m_settings.maxConcurrentTransfers, 4);
    m_settings.bandwidthLimitKbps = qMax(0, m_settings.bandwidthLimitKbps);
    m_settings.historyRetentionDays = qBound(1, m_settings.historyRetentionDays, 365);
    m_settings.remoteMailboxUrl = m_settings.remoteMailboxUrl.trimmed();
    if (m_settings.remoteMailboxUrl.isEmpty())
        m_settings.remoteMailboxUrl = QStringLiteral("wss://relay.magic-wormhole.io/v1");
    m_settings.remoteTransitRelay = m_settings.remoteTransitRelay.trimmed();
    m_settings.remoteCodeWords = qBound(2, m_settings.remoteCodeWords, 4);
    m_settings.remoteInviteExpirySec = qBound(5, m_settings.remoteInviteExpirySec, 1800);

    const QString tmpPath = settingsPath() + QStringLiteral(".tmp");
    QFile f(tmpPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to write settings file");
        return false;
    }
    const QByteArray bytes = QJsonDocument(settingsToJson()).toJson(QJsonDocument::Indented);
    if (f.write(bytes) != bytes.size() || !f.flush()) {
        f.close();
        QFile::remove(tmpPath);
        if (errorOut) *errorOut = QStringLiteral("Failed to flush settings file");
        return false;
    }
    f.close();
    ::chmod(QFile::encodeName(tmpPath).constData(), 0600);
    if (::rename(QFile::encodeName(tmpPath).constData(), QFile::encodeName(settingsPath()).constData()) != 0) {
        QFile::remove(tmpPath);
        if (errorOut) *errorOut = QStringLiteral("Atomic rename failed for settings");
        return false;
    }
    syncAutoStart(m_settings.autoStart);
    return true;
}

bool ConfigStore::updateSettingFromJson(const QString& key, const QJsonValue& val, QString* errorOut) {
    AppSettings next = m_settings;
    if (key == QLatin1String("deviceName")) next.deviceName = val.toString();
    else if (key == QLatin1String("zendropEnabled")) next.zendropEnabled = val.toBool(true);
    else if (key == QLatin1String("allowIncomingRequests")) next.allowIncomingRequests = val.toBool(true);
    else if (key == QLatin1String("avatarId")) next.avatarId = val.toString();
    else if (key == QLatin1String("receiveDir")) next.receiveDir = val.toString();
    else if (key == QLatin1String("discoverable")) next.discoverable = val.toBool();
    else if (key == QLatin1String("hiddenTrustedOnly")) next.hiddenTrustedOnly = val.toBool();
    else if (key == QLatin1String("onboardingCompleted")) next.onboardingCompleted = val.toBool();
    else if (key == QLatin1String("requireRequestConfirm")) next.requireRequestConfirm = val.toBool();
    else if (key == QLatin1String("requireTransferConfirm")) next.requireTransferConfirm = val.toBool();
    else if (key == QLatin1String("animationsEnabled")) next.animationsEnabled = val.toBool();
    else if (key == QLatin1String("animationPreset")) next.animationPreset = val.toString();
    else if (key == QLatin1String("animationIntensity")) next.animationIntensity = val.toDouble(0.85);
    else if (key == QLatin1String("frostedBlurStrength")) next.frostedBlurStrength = val.toDouble(1.0);
    else if (key == QLatin1String("reducedMotion")) next.reducedMotion = val.toBool();
    else if (key == QLatin1String("multiMonitorAnimation")) next.multiMonitorAnimation = val.toBool();
    else if (key == QLatin1String("accentColor")) next.accentColor = val.toString();
    else if (key == QLatin1String("themeMode")) next.themeMode = val.toString();
    else if (key == QLatin1String("highContrast")) next.highContrast = val.toBool(false);
    else if (key == QLatin1String("notificationSounds")) next.notificationSounds = val.toBool(true);
    else if (key == QLatin1String("notificationSoundVolume")) next.notificationSoundVolume = val.toDouble(0.85);
    else if (key == QLatin1String("respectDnd")) next.respectDnd = val.toBool();
    else if (key == QLatin1String("respectFullscreen")) next.respectFullscreen = val.toBool();
    else if (key == QLatin1String("maxConcurrentTransfers")) next.maxConcurrentTransfers = val.toInt(2);
    else if (key == QLatin1String("bandwidthLimitKbps")) next.bandwidthLimitKbps = val.toInt(0);
    else if (key == QLatin1String("historyRetentionDays")) next.historyRetentionDays = val.toInt(30);
    else if (key == QLatin1String("autoStart")) next.autoStart = val.toBool();
    else if (key == QLatin1String("backgroundReceiving")) next.backgroundReceiving = val.toBool();
    else if (key == QLatin1String("conflictPolicy")) next.conflictPolicy = val.toString();
    else if (key == QLatin1String("preferredInterface")) next.preferredInterface = val.toString();
    else if (key == QLatin1String("discoveryViewMode")) next.discoveryViewMode = val.toString();
    else if (key == QLatin1String("listenPort")) next.listenPort = static_cast<quint16>(qBound(0, val.toInt(0), 65535));
    else if (key == QLatin1String("remoteMailboxUrl")) next.remoteMailboxUrl = val.toString().trimmed();
    else if (key == QLatin1String("remoteTransitRelay")) next.remoteTransitRelay = val.toString().trimmed();
    else if (key == QLatin1String("remoteAllowDirectP2p")) next.remoteAllowDirectP2p = val.toBool(true);
    else if (key == QLatin1String("remoteAllowRelayFallback")) next.remoteAllowRelayFallback = val.toBool(true);
    else if (key == QLatin1String("remoteCodeWords")) next.remoteCodeWords = qBound(2, val.toInt(2), 4);
    else if (key == QLatin1String("remoteInviteExpirySec")) next.remoteInviteExpirySec = qBound(5, val.toInt(300), 1800);
    else {
        if (errorOut) *errorOut = QStringLiteral("Unknown setting key: ") + key;
        return false;
    }
    return saveSettings(next, errorOut);
}

bool ConfigStore::openDatabase(QString* errorOut) {
    if (sqlite3_open(QFile::encodeName(dbPath()).constData(), &m_db) != SQLITE_OK) {
        if (errorOut) *errorOut = QString::fromUtf8(sqlite3_errmsg(m_db));
        return false;
    }
    ::chmod(QFile::encodeName(dbPath()).constData(), 0600);
    sqlite3_exec(m_db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA cache_size=-512; PRAGMA temp_store=MEMORY; PRAGMA mmap_size=0;", nullptr, nullptr, nullptr);
    return migrateDatabase(errorOut);
}

bool ConfigStore::migrateDatabase(QString* errorOut) {
    int version = 0;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, "PRAGMA user_version;", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW)
            version = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }

    if (version < 1) {
        const char* ddl = R"SQL(
            CREATE TABLE IF NOT EXISTS trusted_peers (
                device_id TEXT PRIMARY KEY,
                fingerprint TEXT NOT NULL,
                display_name TEXT NOT NULL,
                custom_alias TEXT NOT NULL DEFAULT '',
                avatar_id TEXT NOT NULL DEFAULT 'wave',
                auto_accept INTEGER NOT NULL DEFAULT 0,
                added_at INTEGER NOT NULL,
                last_seen INTEGER NOT NULL
            );
            CREATE TABLE IF NOT EXISTS transfer_history (
                transfer_id TEXT PRIMARY KEY,
                direction TEXT NOT NULL,
                transport TEXT NOT NULL DEFAULT 'nearby',
                route_mode TEXT NOT NULL DEFAULT 'Direct TLS 1.3',
                peer_id TEXT NOT NULL,
                peer_name TEXT NOT NULL,
                file_summary TEXT NOT NULL,
                file_count INTEGER NOT NULL DEFAULT 1,
                total_bytes INTEGER NOT NULL DEFAULT 0,
                transferred_bytes INTEGER NOT NULL DEFAULT 0,
                status TEXT NOT NULL,
                verified INTEGER NOT NULL DEFAULT 0,
                is_text_note INTEGER NOT NULL DEFAULT 0,
                sha256 TEXT NOT NULL DEFAULT '',
                dest_path TEXT NOT NULL DEFAULT '',
                source_paths_json TEXT NOT NULL DEFAULT '[]',
                error_message TEXT NOT NULL DEFAULT '',
                created_at INTEGER NOT NULL,
                finished_at INTEGER NOT NULL
            );
            CREATE INDEX IF NOT EXISTS idx_history_created ON transfer_history(created_at DESC);
            PRAGMA user_version = 2;
        )SQL";
        char* errmsg = nullptr;
        if (sqlite3_exec(m_db, ddl, nullptr, nullptr, &errmsg) != SQLITE_OK) {
            if (errorOut) *errorOut = QString::fromUtf8(errmsg ? errmsg : "SQLite migration failed");
            sqlite3_free(errmsg);
            return false;
        }
        return true;
    }

    if (version < kCurrentDbVersion) {
        const QSet<QString> tpCols = tableColumns(m_db, "trusted_peers");
        if (!tpCols.contains(QStringLiteral("custom_alias"))) {
            sqlite3_exec(m_db, "ALTER TABLE trusted_peers ADD COLUMN custom_alias TEXT NOT NULL DEFAULT '';", nullptr, nullptr, nullptr);
        }
        const QSet<QString> thCols = tableColumns(m_db, "transfer_history");
        if (!thCols.contains(QStringLiteral("transport"))) {
            sqlite3_exec(m_db, "ALTER TABLE transfer_history ADD COLUMN transport TEXT NOT NULL DEFAULT 'nearby';", nullptr, nullptr, nullptr);
        }
        if (!thCols.contains(QStringLiteral("route_mode"))) {
            sqlite3_exec(m_db, "ALTER TABLE transfer_history ADD COLUMN route_mode TEXT NOT NULL DEFAULT 'Direct TLS 1.3';", nullptr, nullptr, nullptr);
        }
        if (!thCols.contains(QStringLiteral("verified"))) {
            sqlite3_exec(m_db, "ALTER TABLE transfer_history ADD COLUMN verified INTEGER NOT NULL DEFAULT 0;", nullptr, nullptr, nullptr);
            sqlite3_exec(m_db, "UPDATE transfer_history SET verified = CASE WHEN status = 'completed' AND length(sha256) = 64 THEN 1 ELSE 0 END;", nullptr, nullptr, nullptr);
        }
        if (!thCols.contains(QStringLiteral("is_text_note"))) {
            sqlite3_exec(m_db, "ALTER TABLE transfer_history ADD COLUMN is_text_note INTEGER NOT NULL DEFAULT 0;", nullptr, nullptr, nullptr);
        }
        if (!thCols.contains(QStringLiteral("source_paths_json"))) {
            sqlite3_exec(m_db, "ALTER TABLE transfer_history ADD COLUMN source_paths_json TEXT NOT NULL DEFAULT '[]';", nullptr, nullptr, nullptr);
        }
        sqlite3_exec(m_db, "PRAGMA user_version = 2;", nullptr, nullptr, nullptr);
    }
    return true;
}

QList<TrustedPeer> ConfigStore::listTrustedPeers() const {
    QList<TrustedPeer> out;
    if (!m_db) return out;
    sqlite3_stmt* st = nullptr;
    const char* sql = "SELECT device_id, fingerprint, display_name, custom_alias, avatar_id, auto_accept, added_at, last_seen FROM trusted_peers ORDER BY last_seen DESC;";
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            TrustedPeer p;
            p.deviceId = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, 0)));
            p.fingerprint = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, 1)));
            p.displayName = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, 2)));
            const char* aliasPtr = reinterpret_cast<const char*>(sqlite3_column_text(st, 3));
            p.customAlias = aliasPtr ? QString::fromUtf8(aliasPtr) : QString();
            p.avatarId = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, 4)));
            p.autoAcceptTransfers = sqlite3_column_int(st, 5) != 0;
            p.addedAt = sqlite3_column_int64(st, 6);
            p.lastSeen = sqlite3_column_int64(st, 7);
            out.append(p);
        }
        sqlite3_finalize(st);
    }
    return out;
}

bool ConfigStore::findTrustedById(const QString& deviceId, TrustedPeer* out) const {
    if (!m_db || deviceId.isEmpty()) return false;
    sqlite3_stmt* st = nullptr;
    const char* sql = "SELECT device_id, fingerprint, display_name, custom_alias, avatar_id, auto_accept, added_at, last_seen FROM trusted_peers WHERE device_id = ?;";
    bool found = false;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        const QByteArray idUtf = deviceId.toUtf8();
        sqlite3_bind_text(st, 1, idUtf.constData(), idUtf.size(), SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW) {
            found = true;
            if (out) {
                out->deviceId = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, 0)));
                out->fingerprint = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, 1)));
                out->displayName = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, 2)));
                const char* aliasPtr = reinterpret_cast<const char*>(sqlite3_column_text(st, 3));
                out->customAlias = aliasPtr ? QString::fromUtf8(aliasPtr) : QString();
                out->avatarId = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, 4)));
                out->autoAcceptTransfers = sqlite3_column_int(st, 5) != 0;
                out->addedAt = sqlite3_column_int64(st, 6);
                out->lastSeen = sqlite3_column_int64(st, 7);
            }
        }
        sqlite3_finalize(st);
    }
    return found;
}

bool ConfigStore::isTrusted(const QString& deviceId, const QString& fingerprint) const {
    TrustedPeer p;
    if (!findTrustedById(deviceId, &p))
        return false;
    return p.fingerprint.compare(fingerprint, Qt::CaseInsensitive) == 0;
}

bool ConfigStore::upsertTrustedPeer(const TrustedPeer& peer) {
    if (!m_db || peer.deviceId.isEmpty() || peer.fingerprint.size() != 64)
        return false;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    sqlite3_stmt* st = nullptr;
    const char* sql = R"SQL(
        INSERT INTO trusted_peers(device_id, fingerprint, display_name, custom_alias, avatar_id, auto_accept, added_at, last_seen)
        VALUES(?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT(device_id) DO UPDATE SET
            display_name = excluded.display_name,
            custom_alias = CASE WHEN excluded.custom_alias != '' THEN excluded.custom_alias ELSE trusted_peers.custom_alias END,
            avatar_id = excluded.avatar_id,
            auto_accept = excluded.auto_accept,
            last_seen = excluded.last_seen
        WHERE trusted_peers.fingerprint = excluded.fingerprint;
    )SQL";
    // Note: WHERE fingerprint = excluded.fingerprint prevents silent TOFU overwrite of a pinned key!
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK)
        return false;
    sqlite3_bind_text(st, 1, peer.deviceId.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer.fingerprint.toLower().toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, peer.displayName.trimmed().left(48).toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, peer.customAlias.trimmed().left(48).toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, peer.avatarId.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 6, peer.autoAcceptTransfers ? 1 : 0);
    sqlite3_bind_int64(st, 7, peer.addedAt > 0 ? peer.addedAt : now);
    sqlite3_bind_int64(st, 8, peer.lastSeen > 0 ? peer.lastSeen : now);
    const bool ok = sqlite3_step(st) == SQLITE_DONE;
    const int changed = sqlite3_changes(m_db);
    sqlite3_finalize(st);
    return ok && changed > 0;
}

bool ConfigStore::renameTrustedPeer(const QString& deviceId, const QString& customAlias) {
    if (!m_db || deviceId.isEmpty())
        return false;
    QString cleanAlias = customAlias.trimmed().left(48);
    for (QChar& c : cleanAlias) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7F)
            c = QLatin1Char(' ');
    }
    cleanAlias = cleanAlias.trimmed();

    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, "UPDATE trusted_peers SET custom_alias = ? WHERE device_id = ?;", -1, &st, nullptr) != SQLITE_OK)
        return false;
    const QByteArray aliasUtf = cleanAlias.toUtf8();
    const QByteArray idUtf = deviceId.toUtf8();
    sqlite3_bind_text(st, 1, aliasUtf.constData(), aliasUtf.size(), SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, idUtf.constData(), idUtf.size(), SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(st) == SQLITE_DONE;
    const int changed = sqlite3_changes(m_db);
    sqlite3_finalize(st);
    return ok && changed > 0;
}

bool ConfigStore::revokeTrustedPeer(const QString& deviceId) {
    if (!m_db) return false;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, "DELETE FROM trusted_peers WHERE device_id = ?;", -1, &st, nullptr) != SQLITE_OK)
        return false;
    sqlite3_bind_text(st, 1, deviceId.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(st) == SQLITE_DONE;
    const int changes = sqlite3_changes(m_db);
    sqlite3_finalize(st);
    return ok && changes > 0;
}

namespace {
HistoryEntry readHistoryRow(sqlite3_stmt* st) {
    HistoryEntry h;
    auto colStr = [st](int col) {
        const char* p = reinterpret_cast<const char*>(sqlite3_column_text(st, col));
        return p ? QString::fromUtf8(p) : QString();
    };
    h.transferId = colStr(0);
    h.direction = colStr(1);
    h.transport = colStr(2);
    if (h.transport.isEmpty())
        h.transport = (colStr(4) == QLatin1String("wormhole")) ? QStringLiteral("remote") : QStringLiteral("nearby");
    h.routeMode = colStr(3);
    if (h.routeMode.isEmpty())
        h.routeMode = (h.transport == QLatin1String("remote")) ? QStringLiteral("Encrypted Relay") : QStringLiteral("Direct TLS 1.3");
    h.peerId = colStr(4);
    h.peerName = colStr(5);
    h.fileSummary = colStr(6);
    h.fileCount = sqlite3_column_int(st, 7);
    h.totalBytes = sqlite3_column_int64(st, 8);
    h.transferredBytes = sqlite3_column_int64(st, 9);
    h.status = colStr(10);
    h.verified = sqlite3_column_int(st, 11) != 0;
    h.isTextNote = sqlite3_column_int(st, 12) != 0;
    h.sha256 = colStr(13);
    h.destPath = colStr(14);
    const QByteArray srcJson = colStr(15).toUtf8();
    if (!srcJson.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(srcJson);
        if (doc.isArray()) {
            for (const QJsonValue& v : doc.array()) {
                if (!v.toString().isEmpty())
                    h.sourcePaths.append(v.toString());
            }
        }
    }
    h.errorMessage = colStr(16);
    h.createdAt = sqlite3_column_int64(st, 17);
    h.finishedAt = sqlite3_column_int64(st, 18);
    return h;
}
} // namespace

QList<HistoryEntry> ConfigStore::listHistory(int limit) const {
    QList<HistoryEntry> out;
    if (!m_db) return out;
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "SELECT transfer_id, direction, transport, route_mode, peer_id, peer_name, file_summary, file_count, total_bytes, "
        "transferred_bytes, status, verified, is_text_note, sha256, dest_path, source_paths_json, error_message, created_at, finished_at "
        "FROM transfer_history ORDER BY created_at DESC LIMIT ?;";
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, qBound(1, limit, 500));
        while (sqlite3_step(st) == SQLITE_ROW) {
            out.append(readHistoryRow(st));
        }
        sqlite3_finalize(st);
    }
    return out;
}

bool ConfigStore::findHistoryById(const QString& transferId, HistoryEntry* out) const {
    if (!m_db || transferId.isEmpty()) return false;
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "SELECT transfer_id, direction, transport, route_mode, peer_id, peer_name, file_summary, file_count, total_bytes, "
        "transferred_bytes, status, verified, is_text_note, sha256, dest_path, source_paths_json, error_message, created_at, finished_at "
        "FROM transfer_history WHERE transfer_id = ?;";
    bool found = false;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        const QByteArray idUtf = transferId.toUtf8();
        sqlite3_bind_text(st, 1, idUtf.constData(), idUtf.size(), SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW) {
            found = true;
            if (out) *out = readHistoryRow(st);
        }
        sqlite3_finalize(st);
    }
    return found;
}

bool ConfigStore::recordHistory(const HistoryEntry& e) {
    if (!m_db || e.transferId.isEmpty()) return false;
    QJsonArray srcArr;
    for (const QString& sp : e.sourcePaths) {
        if (!sp.isEmpty())
            srcArr.append(sp);
    }
    const QByteArray srcJson = QJsonDocument(srcArr).toJson(QJsonDocument::Compact);

    sqlite3_stmt* st = nullptr;
    const char* sql = R"SQL(
        INSERT OR REPLACE INTO transfer_history(
            transfer_id, direction, transport, route_mode, peer_id, peer_name, file_summary, file_count,
            total_bytes, transferred_bytes, status, verified, is_text_note, sha256, dest_path,
            source_paths_json, error_message, created_at, finished_at
        ) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);
    )SQL";
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK)
        return false;
    const QString normTransport = e.transport.isEmpty() ? QStringLiteral("nearby") : e.transport;
    const QString normRoute = e.routeMode.isEmpty()
        ? (normTransport == QLatin1String("remote") ? QStringLiteral("Encrypted Relay") : QStringLiteral("Direct TLS 1.3"))
        : e.routeMode;

    sqlite3_bind_text(st, 1, e.transferId.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, e.direction.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, normTransport.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, normRoute.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, e.peerId.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 6, e.peerName.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 7, e.fileSummary.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 8, e.fileCount);
    sqlite3_bind_int64(st, 9, e.totalBytes);
    sqlite3_bind_int64(st, 10, e.transferredBytes);
    sqlite3_bind_text(st, 11, e.status.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 12, e.verified ? 1 : 0);
    sqlite3_bind_int(st, 13, e.isTextNote ? 1 : 0);
    sqlite3_bind_text(st, 14, e.sha256.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 15, e.destPath.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 16, srcJson.constData(), srcJson.size(), SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 17, e.errorMessage.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 18, e.createdAt);
    sqlite3_bind_int64(st, 19, e.finishedAt);
    const bool ok = sqlite3_step(st) == SQLITE_DONE;
    const int changed = sqlite3_changes(m_db);
    sqlite3_finalize(st);
    return ok && changed > 0;
}

void ConfigStore::cleanupStaleTempFiles(int maxAgeHours) {
    const qint64 cutoffSec = QDateTime::currentSecsSinceEpoch() - static_cast<qint64>(qMax(1, maxAgeHours)) * 3600;
    const QStringList tempDirs{
        m_settings.receiveDir + QStringLiteral("/.zendrop-tmp"),
        m_cacheDir + QStringLiteral("/staged-notes"),
        m_cacheDir
    };
    for (const QString& dpath : tempDirs) {
        QDir dir(dpath);
        if (!dir.exists()) continue;
        for (const QFileInfo& fi : dir.entryInfoList(QDir::Files | QDir::NoSymLinks)) {
            const QString fn = fi.fileName();
            const bool isTemp = fn.endsWith(QLatin1String(".part")) ||
                                fn.startsWith(QLatin1String("remote-bundle-")) ||
                                (dpath.endsWith(QLatin1String("/staged-notes")) && fn.endsWith(QLatin1String(".txt")));
            if (isTemp && fi.lastModified().toSecsSinceEpoch() < cutoffSec) {
                QFile::remove(fi.absoluteFilePath());
            }
        }
    }
}

bool ConfigStore::removeHistoryEntry(const QString& transferId) {
    if (!m_db) return false;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, "DELETE FROM transfer_history WHERE transfer_id = ?;", -1, &st, nullptr) != SQLITE_OK)
        return false;
    sqlite3_bind_text(st, 1, transferId.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(st) == SQLITE_DONE;
    const int changed = sqlite3_changes(m_db);
    sqlite3_finalize(st);
    return ok && changed > 0;
}

bool ConfigStore::clearHistory() {
    if (!m_db) return false;
    return sqlite3_exec(m_db, "DELETE FROM transfer_history;", nullptr, nullptr, nullptr) == SQLITE_OK;
}

void ConfigStore::pruneOldHistory() {
    if (!m_db) return;
    const qint64 cutoff = QDateTime::currentSecsSinceEpoch() - static_cast<qint64>(m_settings.historyRetentionDays) * 86400;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, "DELETE FROM transfer_history WHERE created_at < ?;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, cutoff);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
}

bool ConfigStore::syncAutoStart(bool enable) {
    // Only manage real user autostart when not in isolated ZENDROP_HOME test mode
    if (!qEnvironmentVariable("ZENDROP_HOME").isEmpty())
        return true;
    const QString autostartDir = qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + QStringLiteral("/.config"))
                                 + QStringLiteral("/autostart");
    const QString desktopFile = autostartDir + QStringLiteral("/io.github.zendrop.ZenDrop.desktop");
    if (!enable) {
        if (QFile::exists(desktopFile))
            return QFile::remove(desktopFile);
        return true;
    }
    if (!QDir().mkpath(autostartDir))
        return false;
    QString execBin = QStandardPaths::findExecutable(QStringLiteral("zendrop"));
    if (execBin.isEmpty()) {
        const QString appBin = QCoreApplication::applicationFilePath();
        if (!appBin.isEmpty() && QFileInfo(appBin).fileName() == QLatin1String("zendrop")) {
            execBin = appBin;
        } else {
            const QString localBin = QDir::homePath() + QStringLiteral("/.local/bin/zendrop");
            execBin = QFileInfo::exists(localBin) ? localBin : QStringLiteral("zendrop");
        }
    }
    if (execBin.contains(QLatin1Char(' '))) {
        execBin = QLatin1Char('"') + execBin + QLatin1Char('"');
    }
    QFile f(desktopFile);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray entry = QStringLiteral(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=ZenDrop\n"
        "Comment=ZenDrop Nearby File Sharing (Background Receiver)\n"
        "Exec=%1 --background\n"
        "Icon=io.github.zendrop.ZenDrop\n"
        "Terminal=false\n"
        "X-GNOME-Autostart-enabled=true\n").arg(execBin).toUtf8();
    f.write(entry);
    return true;
}

} // namespace zendrop
