#pragma once

#include <QByteArray>
#include <QDBusAbstractAdaptor>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace zendrop {

struct SniPixmap {
    int width = 0;
    int height = 0;
    QByteArray argb32NetworkOrder;
};
using SniPixmapList = QList<SniPixmap>;

struct SniToolTip {
    QString iconName;
    SniPixmapList iconPixmap;
    QString title;
    QString description;
};

struct SniMenuItem {
    int id = 0;
    QVariantMap properties;
};
using SniMenuItemList = QList<SniMenuItem>;

struct SniMenuLayoutItem {
    int id = 0;
    QVariantMap properties;
    QList<QDBusVariant> children;
};

} // namespace zendrop

Q_DECLARE_METATYPE(zendrop::SniPixmap)
Q_DECLARE_METATYPE(zendrop::SniPixmapList)
Q_DECLARE_METATYPE(zendrop::SniToolTip)
Q_DECLARE_METATYPE(zendrop::SniMenuItem)
Q_DECLARE_METATYPE(zendrop::SniMenuItemList)
Q_DECLARE_METATYPE(zendrop::SniMenuLayoutItem)

namespace zendrop {

QDBusArgument& operator<<(QDBusArgument& arg, const SniPixmap& p);
const QDBusArgument& operator>>(const QDBusArgument& arg, SniPixmap& p);
QDBusArgument& operator<<(QDBusArgument& arg, const SniToolTip& t);
const QDBusArgument& operator>>(const QDBusArgument& arg, SniToolTip& t);
QDBusArgument& operator<<(QDBusArgument& arg, const SniMenuItem& item);
const QDBusArgument& operator>>(const QDBusArgument& arg, SniMenuItem& item);
QDBusArgument& operator<<(QDBusArgument& arg, const SniMenuLayoutItem& item);
const QDBusArgument& operator>>(const QDBusArgument& arg, SniMenuLayoutItem& item);

// Native lightweight D-Bus StatusNotifierItem + com.canonical.dbusmenu tray service.
// Eliminates Qt6::Widgets (~3.6 MiB PSS + Fusion widget theme) from background receiver mode.
class SniTrayIcon : public QObject {
    Q_OBJECT
public:
    explicit SniTrayIcon(QObject* parent = nullptr);
    ~SniTrayIcon() override;

    static bool isWatcherAvailable();

    bool registerOnSessionBus();
    bool isRegistered() const { return m_registered; }

    void updateState(bool zendropEnabled,
                     bool nearbyVisible,
                     bool canToggleVisible,
                     const QString& statusLine,
                     bool darkTheme);

    // Accessors used by D-Bus adaptors
    QString statusLine() const { return m_statusLine; }
    SniPixmapList iconPixmaps() const { return m_pixmaps; }
    SniToolTip toolTip() const;
    uint menuRevision() const { return m_menuRevision; }
    SniMenuLayoutItem buildMenuLayout(int parentId, int recursionDepth) const;
    SniMenuItemList groupProperties(const QList<int>& ids) const;
    QVariant itemProperty(int id, const QString& prop) const;
    void triggerMenuItem(int id);
    void emitOpen() { emit openRequested(); }

signals:
    void openRequested();
    void toggleEnabledRequested(bool enabled);
    void toggleVisibleRequested(bool visible);
    void openReceivedRequested();
    void quitRequested();

    // Forwarded to D-Bus adaptors
    void dbusIconChanged();
    void dbusToolTipChanged();
    void dbusMenuLayoutUpdated(uint revision, int parent);

private:
    QVariantMap propsForItem(int id) const;
    static SniPixmap renderNegativeSpaceZPixmap(int px, bool darkTheme);

    QString m_connName;
    QString m_serviceName;
    QObject* m_itemNode = nullptr;
    QObject* m_menuNode = nullptr;
    bool m_registered = false;

    bool m_zendropEnabled = true;
    bool m_nearbyVisible = false;
    bool m_canToggleVisible = true;
    bool m_darkTheme = true;
    QString m_statusLine = QStringLiteral("Status: Ready");
    SniPixmapList m_pixmaps;
    uint m_menuRevision = 1;
};

} // namespace zendrop
