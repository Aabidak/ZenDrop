#pragma once

#include "../core/Config.h"
#include "../core/Discovery.h"
#include "../core/Environment.h"
#include "../core/Identity.h"
#include "../core/SingleInstance.h"
#include "../core/TransferEngine.h"
#include "../core/WormholeEngine.h"
#include "../desktop/FileManagerAdapter.h"
#include "../overlay/CaelestiaThemeAdapter.h"
#include "../overlay/IOverlayHost.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QWindow>
#include <functional>
#include <memory>

namespace zendrop {

class SniTrayIcon;

class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString deviceId READ deviceId CONSTANT)
    Q_PROPERTY(QString shortFingerprint READ shortFingerprint CONSTANT)
    Q_PROPERTY(QString localAddress READ localAddress NOTIFY networkChanged)
    Q_PROPERTY(int listenPort READ listenPort NOTIFY networkChanged)
    Q_PROPERTY(bool serviceActive READ serviceActive NOTIFY networkChanged)
    Q_PROPERTY(QString pairUri READ pairUri NOTIFY networkChanged)
    Q_PROPERTY(QString pairQrSvg READ pairQrSvg NOTIFY networkChanged)
    Q_PROPERTY(bool onboardingCompleted READ onboardingCompleted NOTIFY settingsChanged)
    Q_PROPERTY(QVariantMap settings READ settingsMap NOTIFY settingsChanged)
    Q_PROPERTY(QVariantMap envInfo READ envInfoMap CONSTANT)
    Q_PROPERTY(QVariantList peers READ peersList NOTIFY peersChanged)
    Q_PROPERTY(QVariantMap activeSession READ activeSessionMap NOTIFY sessionChanged)
    Q_PROPERTY(QVariantMap pendingRequest READ pendingRequestMap NOTIFY pendingRequestChanged)
    Q_PROPERTY(QVariantMap pendingTransferOffer READ pendingTransferOfferMap NOTIFY pendingOfferChanged)
    Q_PROPERTY(QVariantList transfers READ transfersList NOTIFY transfersChanged)
    Q_PROPERTY(QVariantList history READ historyList NOTIFY historyChanged)
    Q_PROPERTY(QVariantList trustedPeers READ trustedPeersList NOTIFY trustedChanged)
    Q_PROPERTY(QVariantList selectedFiles READ selectedFilesList NOTIFY selectionChanged)
    Q_PROPERTY(qint64 selectedTotalBytes READ selectedTotalBytes NOTIFY selectionChanged)
    Q_PROPERTY(QStringList selectedRecipients READ selectedRecipients NOTIFY recipientsChanged)
    Q_PROPERTY(QString bannerMessage READ bannerMessage NOTIFY bannerChanged)
    Q_PROPERTY(bool bannerIsError READ bannerIsError NOTIFY bannerChanged)
    Q_PROPERTY(bool thunarInstalled READ thunarInstalled NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList fileManagers READ fileManagersList NOTIFY settingsChanged)
    Q_PROPERTY(bool trayAvailable READ trayAvailable NOTIFY settingsChanged)
    Q_PROPERTY(QVariantMap remoteState READ remoteStateMap NOTIFY remoteChanged)
    Q_PROPERTY(bool remoteBackendLoaded READ remoteBackendLoaded NOTIFY remoteChanged)
    Q_PROPERTY(QObject* caelestiaTheme READ caelestiaTheme CONSTANT)

public:
    AppController(Identity* identity,
                  ConfigStore* config,
                  DiscoveryService* discovery,
                  TransferEngine* engine,
                  CaelestiaThemeAdapter* caelestia,
                  IOverlayHost* overlay,
                  const RuntimeEnvironment& env,
                  QObject* parent = nullptr);

    QString version() const { return QStringLiteral("1.1.0"); }
    QString deviceId() const { return m_identity->deviceId(); }
    QString shortFingerprint() const { return m_identity->shortFingerprint(); }
    QString localAddress() const;
    int listenPort() const { return m_engine->listenPort(); }
    bool serviceActive() const { return m_config->settings().zendropEnabled && m_engine->isListening(); }
    QString pairUri() const;
    QString pairQrSvg() const;
    bool onboardingCompleted() const { return m_config->settings().onboardingCompleted; }
    QVariantMap settingsMap() const { return m_config->settingsToJson().toVariantMap(); }
    QVariantMap envInfoMap() const { return EnvironmentDetector::toJson(m_env).toVariantMap(); }
    QVariantList peersList() const;
    QVariantMap activeSessionMap() const;
    QVariantMap pendingRequestMap() const;
    QVariantMap pendingTransferOfferMap() const;
    QVariantList transfersList() const;
    QVariantList historyList() const;
    QVariantList trustedPeersList() const;
    QVariantList selectedFilesList() const;
    qint64 selectedTotalBytes() const { return m_selectedTotalBytes; }
    QStringList selectedRecipients() const { return m_selectedRecipientIds; }
    QString bannerMessage() const { return m_bannerMessage; }
    bool bannerIsError() const { return m_bannerIsError; }
    bool thunarInstalled() const;
    QVariantList fileManagersList() const;
    bool trayAvailable() const;
    QVariantMap remoteStateMap() const;
    bool remoteBackendLoaded() const { return m_wormhole != nullptr; }
    QObject* caelestiaTheme() const { return m_caelestia; }

    using LegacyTraySetupFn = std::function<bool()>;
    using LegacyTraySyncFn = std::function<void(bool, bool, bool, const QString&)>;

    void setUiLoaderCallback(std::function<QWindow*()> loader);
    void setUiUnloaderCallback(std::function<void()> unloader);
    void setLegacyTrayCallbacks(LegacyTraySetupFn setupFn, LegacyTraySyncFn syncFn);
    void attachMainWindow(QWindow* mainWindow);
    void onMainWindowClosedToBackground();
    bool isMainWindowOpen() const { return m_mainWindow != nullptr && m_mainWindow->isVisible(); }
    void setupTray(QWindow* mainWindow = nullptr);
    void quitApplication();
    void applyRuntimeNetworkPolicy();
    void preloadSharedPaths(const QStringList& paths);
    QJsonObject liveStatusJson() const;
    QJsonArray liveTransfersJson() const;

    Q_INVOKABLE void completeOnboarding(const QString& deviceName,
                                        const QString& avatarId,
                                        const QString& receiveDir,
                                        bool discoverable,
                                        bool animationsEnabled,
                                        bool backgroundReceiving = false);
    Q_INVOKABLE void setSetting(const QString& key, const QVariant& value);
    Q_INVOKABLE void refreshDiscovery();
    Q_INVOKABLE void connectToDevice(const QString& deviceId);
    Q_INVOKABLE void connectManual(const QString& host, int port);
    Q_INVOKABLE void connectPairQr(const QString& uri);
    Q_INVOKABLE void acceptIncomingRequest(const QString& sessionId, bool trustPeer);
    Q_INVOKABLE void declineIncomingRequest(const QString& sessionId);
    Q_INVOKABLE void cancelOutgoingConnection();
    Q_INVOKABLE void disconnectSession();

    Q_INVOKABLE void addLocalUrls(const QVariantList& urls);
    Q_INVOKABLE void addLocalPaths(const QStringList& paths);
    Q_INVOKABLE bool stageTextNote(const QString& text);
    Q_INVOKABLE bool stageClipboardText();
    Q_INVOKABLE bool copyTextFileContent(const QString& path);
    Q_INVOKABLE void removeSelectedFile(int index);
    Q_INVOKABLE void clearSelectedFiles();
    Q_INVOKABLE void toggleRecipientSelection(const QString& deviceId);
    Q_INVOKABLE void clearRecipientSelection();
    Q_INVOKABLE void sendSelectedFiles();
    Q_INVOKABLE void sendToSelectedRecipients();
    Q_INVOKABLE void requestFilesFromPeer(const QString& note);
    Q_INVOKABLE void acceptTransferOffer(const QString& transferId, const QString& conflictPolicy);
    Q_INVOKABLE void declineTransferOffer(const QString& transferId);
    Q_INVOKABLE bool pauseTransfer(const QString& transferId);
    Q_INVOKABLE bool resumeTransfer(const QString& transferId);
    Q_INVOKABLE void cancelTransfer(const QString& transferId);
    Q_INVOKABLE void retryTransfer(const QString& transferId);
    Q_INVOKABLE bool promoteQueuedTransfer(const QString& transferId);
    Q_INVOKABLE void clearFinishedTransfers();

    Q_INVOKABLE bool renameTrustedPeer(const QString& deviceId, const QString& customAlias);
    Q_INVOKABLE void revokeTrustedPeer(const QString& deviceId);
    Q_INVOKABLE void setTrustedAutoAccept(const QString& deviceId, bool autoAccept);
    Q_INVOKABLE void removeHistoryItem(const QString& transferId);
    Q_INVOKABLE void clearHistory();
    Q_INVOKABLE void openReceivedFolder();
    Q_INVOKABLE void openLocalPath(const QString& path);
    Q_INVOKABLE void openContainingFolder(const QString& path);
    Q_INVOKABLE void clearBanner();
    Q_INVOKABLE void previewFluidWave(int mode, int freezeAtMs = -1);
    Q_INVOKABLE void previewSound(const QString& kind);
    Q_INVOKABLE void dismissActiveOverlay();
    Q_INVOKABLE bool installThunarIntegration();
    Q_INVOKABLE bool uninstallThunarIntegration();
    Q_INVOKABLE bool installFileManagerIntegration(const QString& fmId);
    Q_INVOKABLE bool uninstallFileManagerIntegration(const QString& fmId);
    Q_INVOKABLE int installDetectedFileManagers();
    Q_INVOKABLE void quitZenDrop() { quitApplication(); }
    Q_INVOKABLE QString formatBytes(qint64 bytes) const;
    Q_INVOKABLE void showMainWindow();
    Q_INVOKABLE bool requestCloseMainWindowToBackground();
    Q_INVOKABLE void copyToClipboard(const QString& text);

    // Lazy-loaded Magic Wormhole Remote Sharing workflows
    Q_INVOKABLE void createRemoteInvitation();
    Q_INVOKABLE void joinRemoteCode(const QString& code);
    Q_INVOKABLE void cancelRemoteSession();
    Q_INVOKABLE void resetRemoteState();

    void sendDesktopNotification(const QString& title, const QString& body);
    void sendInteractiveRequestNotification(const QString& sessionId, const QString& title, const QString& body);

signals:
    void networkChanged();
    void settingsChanged();
    void peersChanged();
    void sessionChanged();
    void pendingRequestChanged();
    void pendingOfferChanged();
    void transfersChanged();
    void historyChanged();
    void trustedChanged();
    void selectionChanged();
    void recipientsChanged();
    void bannerChanged();
    void remoteChanged();
    void requestShowWindow();
    void navigateToTab(int tabIndex);

private slots:
    void onPrepareForSleep(bool sleeping);
    void onNotificationActionInvoked(uint notifId, const QString& actionKey);

private:
    WormholeEngine* ensureWormholeEngine();
    void syncTrustToDiscovery();
    void syncTrayState();
    void setBanner(const QString& msg, bool isError = false);
    void playFallbackSound(int eventCode);
    void recomputeSelectedSize();
    void collectStagedPreview(int* countOut, qint64* totalBytesOut, QStringList* namesOut) const;

    Identity* m_identity = nullptr;
    ConfigStore* m_config = nullptr;
    DiscoveryService* m_discovery = nullptr;
    TransferEngine* m_engine = nullptr;
    CaelestiaThemeAdapter* m_caelestia = nullptr;
    IOverlayHost* m_overlay = nullptr;
    RuntimeEnvironment m_env;

    std::function<QWindow*()> m_uiLoader;
    std::function<void()> m_uiUnloader;
    QPointer<QWindow> m_mainWindow;

    QString m_activeSessionId;
    PeerSessionInfo m_activeSession;
    bool m_hasActiveSession = false;
    bool m_autoSendStagedOnConfirm = false;

    PeerSessionInfo m_pendingRequest;
    bool m_hasPendingRequest = false;
    bool m_pendingRequestIsRemote = false;
    bool m_pendingRequestOverlayShown = false;

    std::unique_ptr<WormholeEngine> m_wormhole;
    QTimer m_remoteCountdownTimer;
    OverlayMetrics m_lastRemoteOverlayMetrics;
    int m_remoteOverlayCount = 0;

    TransferState m_pendingOffer;
    bool m_hasPendingOffer = false;

    QStringList m_selectedPaths;
    QSet<QString> m_stagedTextNotePaths;
    QVariantList m_selectedMeta;
    qint64 m_selectedTotalBytes = 0;
    QStringList m_selectedRecipientIds;
    QHash<QString, QStringList> m_multiSendSessionPaths;
    QHash<QString, bool> m_multiSendSessionIsText;
    QHash<uint, QString> m_activeNotifSessions;

    QString m_bannerMessage;
    bool m_bannerIsError = false;
    SniTrayIcon* m_sniTray = nullptr;
    bool m_legacyTrayActive = false;
    LegacyTraySetupFn m_legacyTraySetup;
    LegacyTraySyncFn m_legacyTraySync;
};

} // namespace zendrop
