#include "SniTrayIcon.h"

#include <QCoreApplication>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QtEndian>

namespace zendrop {

QDBusArgument& operator<<(QDBusArgument& arg, const SniPixmap& p) {
    arg.beginStructure();
    arg << p.width << p.height << p.argb32NetworkOrder;
    arg.endStructure();
    return arg;
}

const QDBusArgument& operator>>(const QDBusArgument& arg, SniPixmap& p) {
    arg.beginStructure();
    arg >> p.width >> p.height >> p.argb32NetworkOrder;
    arg.endStructure();
    return arg;
}

QDBusArgument& operator<<(QDBusArgument& arg, const SniToolTip& t) {
    arg.beginStructure();
    arg << t.iconName << t.iconPixmap << t.title << t.description;
    arg.endStructure();
    return arg;
}

const QDBusArgument& operator>>(const QDBusArgument& arg, SniToolTip& t) {
    arg.beginStructure();
    arg >> t.iconName >> t.iconPixmap >> t.title >> t.description;
    arg.endStructure();
    return arg;
}

QDBusArgument& operator<<(QDBusArgument& arg, const SniMenuItem& item) {
    arg.beginStructure();
    arg << item.id << item.properties;
    arg.endStructure();
    return arg;
}

const QDBusArgument& operator>>(const QDBusArgument& arg, SniMenuItem& item) {
    arg.beginStructure();
    arg >> item.id >> item.properties;
    arg.endStructure();
    return arg;
}

QDBusArgument& operator<<(QDBusArgument& arg, const SniMenuLayoutItem& item) {
    arg.beginStructure();
    arg << item.id << item.properties << item.children;
    arg.endStructure();
    return arg;
}

const QDBusArgument& operator>>(const QDBusArgument& arg, SniMenuLayoutItem& item) {
    arg.beginStructure();
    arg >> item.id >> item.properties >> item.children;
    arg.endStructure();
    return arg;
}

namespace {

void registerSniMetaTypesOnce() {
    static bool done = false;
    if (done)
        return;
    done = true;
    qDBusRegisterMetaType<SniPixmap>();
    qDBusRegisterMetaType<SniPixmapList>();
    qDBusRegisterMetaType<SniToolTip>();
    qDBusRegisterMetaType<SniMenuItem>();
    qDBusRegisterMetaType<SniMenuItemList>();
    qDBusRegisterMetaType<SniMenuLayoutItem>();
}

class SniItemAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")
    Q_PROPERTY(QString Category READ category CONSTANT)
    Q_PROPERTY(QString Id READ id CONSTANT)
    Q_PROPERTY(QString Title READ title CONSTANT)
    Q_PROPERTY(QString Status READ status CONSTANT)
    Q_PROPERTY(int WindowId READ windowId CONSTANT)
    Q_PROPERTY(QString IconName READ iconName CONSTANT)
    Q_PROPERTY(zendrop::SniPixmapList IconPixmap READ iconPixmap)
    Q_PROPERTY(zendrop::SniToolTip ToolTip READ toolTip)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu CONSTANT)
    Q_PROPERTY(QDBusObjectPath Menu READ menu CONSTANT)

public:
    SniItemAdaptor(SniTrayIcon* owner, QObject* host)
        : QDBusAbstractAdaptor(host), m_owner(owner) {
        connect(m_owner, &SniTrayIcon::dbusIconChanged, this, &SniItemAdaptor::NewIcon);
        connect(m_owner, &SniTrayIcon::dbusToolTipChanged, this, &SniItemAdaptor::NewToolTip);
    }

    QString category() const { return QStringLiteral("ApplicationStatus"); }
    QString id() const { return QStringLiteral("io.github.zendrop.ZenDrop"); }
    QString title() const { return QStringLiteral("ZenDrop"); }
    QString status() const { return QStringLiteral("Active"); }
    int windowId() const { return 0; }
    QString iconName() const { return QStringLiteral("io.github.zendrop.ZenDrop"); }
    SniPixmapList iconPixmap() const { return m_owner->iconPixmaps(); }
    SniToolTip toolTip() const { return m_owner->toolTip(); }
    bool itemIsMenu() const { return false; }
    QDBusObjectPath menu() const { return QDBusObjectPath(QStringLiteral("/MenuBar")); }

public slots:
    void Activate(int /*x*/, int /*y*/) { m_owner->emitOpen(); }
    void SecondaryActivate(int /*x*/, int /*y*/) { m_owner->emitOpen(); }
    void ContextMenu(int /*x*/, int /*y*/) {}
    void Scroll(int /*delta*/, const QString& /*orientation*/) {}

signals:
    void NewTitle();
    void NewIcon();
    void NewAttentionIcon();
    void NewOverlayIcon();
    void NewToolTip();
    void NewStatus(const QString& status);

private:
    SniTrayIcon* m_owner = nullptr;
};

class SniMenuAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "com.canonical.dbusmenu")
    Q_PROPERTY(uint Version READ version CONSTANT)
    Q_PROPERTY(QString TextDirection READ textDirection CONSTANT)
    Q_PROPERTY(QString Status READ status CONSTANT)
    Q_PROPERTY(QStringList IconThemePath READ iconThemePath CONSTANT)

public:
    SniMenuAdaptor(SniTrayIcon* owner, QObject* host)
        : QDBusAbstractAdaptor(host), m_owner(owner) {
        connect(m_owner, &SniTrayIcon::dbusMenuLayoutUpdated, this, &SniMenuAdaptor::LayoutUpdated);
    }

    uint version() const { return 3; }
    QString textDirection() const { return QStringLiteral("ltr"); }
    QString status() const { return QStringLiteral("normal"); }
    QStringList iconThemePath() const { return {}; }

public slots:
    uint GetLayout(int parentId, int recursionDepth, const QStringList& /*propertyNames*/, zendrop::SniMenuLayoutItem& layout) {
        layout = m_owner->buildMenuLayout(parentId, recursionDepth);
        return m_owner->menuRevision();
    }

    zendrop::SniMenuItemList GetGroupProperties(const QList<int>& ids, const QStringList& /*propertyNames*/) {
        return m_owner->groupProperties(ids);
    }

    QDBusVariant GetProperty(int id, const QString& name) {
        return QDBusVariant(m_owner->itemProperty(id, name));
    }

    void Event(int id, const QString& eventId, const QDBusVariant& /*data*/, uint /*timestamp*/) {
        if (eventId == QLatin1String("clicked"))
            m_owner->triggerMenuItem(id);
    }

    bool AboutToShow(int /*id*/) { return false; }

signals:
    void LayoutUpdated(uint revision, int parent);

private:
    SniTrayIcon* m_owner = nullptr;
};

} // namespace

SniTrayIcon::SniTrayIcon(QObject* parent) : QObject(parent) {
    registerSniMetaTypesOnce();
    m_pixmaps = {
        renderNegativeSpaceZPixmap(24, true),
        renderNegativeSpaceZPixmap(32, true)
    };
    auto* watcher = new QDBusServiceWatcher(
        QStringLiteral("org.kde.StatusNotifierWatcher"),
        QDBusConnection::sessionBus(),
        QDBusServiceWatcher::WatchForRegistration,
        this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, [this](const QString&) {
        QTimer::singleShot(300, this, [this]() {
            if (!m_registered) {
                registerOnSessionBus();
            } else if (!m_connName.isEmpty() && !m_serviceName.isEmpty()) {
                QDBusConnection conn(m_connName);
                if (conn.isConnected()) {
                    QDBusInterface w(QStringLiteral("org.kde.StatusNotifierWatcher"),
                                     QStringLiteral("/StatusNotifierWatcher"),
                                     QStringLiteral("org.kde.StatusNotifierWatcher"),
                                     conn);
                    w.call(QStringLiteral("RegisterStatusNotifierItem"), m_serviceName);
                }
            }
        });
    });
}

SniTrayIcon::~SniTrayIcon() {
    if (m_registered && !m_connName.isEmpty()) {
        QDBusConnection conn(m_connName);
        if (conn.isConnected()) {
            conn.unregisterObject(QStringLiteral("/StatusNotifierItem"));
            conn.unregisterObject(QStringLiteral("/MenuBar"));
            if (!m_serviceName.isEmpty())
                conn.unregisterService(m_serviceName);
        }
        delete m_itemNode;
        m_itemNode = nullptr;
        delete m_menuNode;
        m_menuNode = nullptr;
        QDBusConnection::disconnectFromBus(m_connName);
        m_registered = false;
    }
}

bool SniTrayIcon::isWatcherAvailable() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface() ||
        !bus.interface()->isServiceRegistered(QStringLiteral("org.kde.StatusNotifierWatcher"))) {
        return false;
    }
    QDBusInterface watcher(QStringLiteral("org.kde.StatusNotifierWatcher"),
                           QStringLiteral("/StatusNotifierWatcher"),
                           QStringLiteral("org.kde.StatusNotifierWatcher"),
                           bus);
    if (!watcher.isValid())
        return false;
    return watcher.property("IsStatusNotifierHostRegistered").toBool();
}

bool SniTrayIcon::registerOnSessionBus() {
    if (m_registered)
        return true;
    if (!isWatcherAvailable())
        return false;

    m_connName = QStringLiteral("zendrop-sni-%1").arg(QCoreApplication::applicationPid());
    QDBusConnection conn = QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_connName);
    if (!conn.isConnected())
        return false;

    m_serviceName = QStringLiteral("org.freedesktop.StatusNotifierItem-%1-1").arg(QCoreApplication::applicationPid());
    if (!conn.registerService(m_serviceName)) {
        QDBusConnection::disconnectFromBus(m_connName);
        return false;
    }

    m_itemNode = new QObject();
    m_menuNode = new QObject();
    new SniItemAdaptor(this, m_itemNode);
    new SniMenuAdaptor(this, m_menuNode);

    if (!conn.registerObject(QStringLiteral("/StatusNotifierItem"), m_itemNode) ||
        !conn.registerObject(QStringLiteral("/MenuBar"), m_menuNode)) {
        delete m_itemNode;
        m_itemNode = nullptr;
        delete m_menuNode;
        m_menuNode = nullptr;
        conn.unregisterService(m_serviceName);
        QDBusConnection::disconnectFromBus(m_connName);
        return false;
    }

    QDBusInterface watcher(QStringLiteral("org.kde.StatusNotifierWatcher"),
                           QStringLiteral("/StatusNotifierWatcher"),
                           QStringLiteral("org.kde.StatusNotifierWatcher"),
                           conn);
    watcher.call(QStringLiteral("RegisterStatusNotifierItem"), m_serviceName);
    m_registered = true;
    return true;
}

void SniTrayIcon::updateState(bool zendropEnabled,
                              bool nearbyVisible,
                              bool canToggleVisible,
                              const QString& statusLine,
                              bool darkTheme) {
    const bool iconChanged = (m_darkTheme != darkTheme);
    const bool menuChanged = (m_zendropEnabled != zendropEnabled ||
                              m_nearbyVisible != nearbyVisible ||
                              m_canToggleVisible != canToggleVisible ||
                              m_statusLine != statusLine);
    m_zendropEnabled = zendropEnabled;
    m_nearbyVisible = nearbyVisible;
    m_canToggleVisible = canToggleVisible;
    m_statusLine = statusLine;
    m_darkTheme = darkTheme;

    if (iconChanged) {
        m_pixmaps = {
            renderNegativeSpaceZPixmap(24, darkTheme),
            renderNegativeSpaceZPixmap(32, darkTheme)
        };
        emit dbusIconChanged();
    }
    if (menuChanged) {
        ++m_menuRevision;
        emit dbusMenuLayoutUpdated(m_menuRevision, 0);
        emit dbusToolTipChanged();
    }
}

SniToolTip SniTrayIcon::toolTip() const {
    SniToolTip t;
    t.iconName = QStringLiteral("io.github.zendrop.ZenDrop");
    t.title = QStringLiteral("ZenDrop");
    t.description = m_statusLine;
    return t;
}

QVariantMap SniTrayIcon::propsForItem(int id) const {
    QVariantMap m;
    if (id == 0) {
        m[QStringLiteral("children-display")] = QStringLiteral("submenu");
        return m;
    }
    m[QStringLiteral("visible")] = true;
    switch (id) {
    case 1:
        m[QStringLiteral("label")] = QStringLiteral("Open ZenDrop");
        m[QStringLiteral("enabled")] = true;
        break;
    case 2:
    case 6:
        m[QStringLiteral("type")] = QStringLiteral("separator");
        break;
    case 3:
        m[QStringLiteral("label")] = QStringLiteral("ZenDrop Enabled");
        m[QStringLiteral("enabled")] = true;
        m[QStringLiteral("toggle-type")] = QStringLiteral("checkmark");
        m[QStringLiteral("toggle-state")] = m_zendropEnabled ? 1 : 0;
        break;
    case 4:
        m[QStringLiteral("label")] = QStringLiteral("Visible to Nearby Devices");
        m[QStringLiteral("enabled")] = m_canToggleVisible;
        m[QStringLiteral("toggle-type")] = QStringLiteral("checkmark");
        m[QStringLiteral("toggle-state")] = m_nearbyVisible ? 1 : 0;
        break;
    case 5:
        m[QStringLiteral("label")] = m_statusLine;
        m[QStringLiteral("enabled")] = false;
        break;
    case 7:
        m[QStringLiteral("label")] = QStringLiteral("Open Received Folder");
        m[QStringLiteral("enabled")] = true;
        break;
    case 8:
        m[QStringLiteral("label")] = QStringLiteral("Quit ZenDrop");
        m[QStringLiteral("enabled")] = true;
        break;
    default:
        break;
    }
    return m;
}

SniMenuLayoutItem SniTrayIcon::buildMenuLayout(int parentId, int recursionDepth) const {
    SniMenuLayoutItem root;
    root.id = parentId;
    root.properties = propsForItem(parentId);
    if (parentId == 0 && recursionDepth != 0) {
        for (int cid = 1; cid <= 8; ++cid) {
            SniMenuLayoutItem child;
            child.id = cid;
            child.properties = propsForItem(cid);
            root.children.append(QDBusVariant(QVariant::fromValue(child)));
        }
    }
    return root;
}

SniMenuItemList SniTrayIcon::groupProperties(const QList<int>& ids) const {
    SniMenuItemList out;
    for (int id : ids) {
        SniMenuItem item;
        item.id = id;
        item.properties = propsForItem(id);
        out.append(item);
    }
    return out;
}

QVariant SniTrayIcon::itemProperty(int id, const QString& prop) const {
    return propsForItem(id).value(prop);
}

void SniTrayIcon::triggerMenuItem(int id) {
    switch (id) {
    case 1: emit openRequested(); break;
    case 3: emit toggleEnabledRequested(!m_zendropEnabled); break;
    case 4: emit toggleVisibleRequested(!m_nearbyVisible); break;
    case 7: emit openReceivedRequested(); break;
    case 8: emit quitRequested(); break;
    default: break;
    }
}

SniPixmap SniTrayIcon::renderNegativeSpaceZPixmap(int px, bool darkTheme) {
    // Renders the approved ZenDrop Negative-Space Z tray glyph directly with QPainter
    // (zero libQt6Svg.so dependency, crisp antialiasing at 24px and 32px).
    QImage img(px, px, QImage::Format_ARGB32);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal s = px / 24.0;
    const QColor fg = darkTheme ? QColor(0x58, 0xCC, 0xFA) : QColor(0x0B, 0x6E, 0xA8);

    QPen pen(fg, 2.35 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    // Top bar + diagonal + bottom bar matching zendrop-tray-{dark,light}.svg Negative-Space Z
    QPainterPath path;
    path.moveTo(5.5 * s, 6.5 * s);
    path.lineTo(16.2 * s, 6.5 * s);
    path.quadTo(18.5 * s, 6.5 * s, 18.5 * s, 8.8 * s);
    path.quadTo(18.5 * s, 10.6 * s, 16.7 * s, 11.7 * s);
    path.lineTo(7.3 * s, 12.3 * s);
    path.quadTo(5.5 * s, 13.4 * s, 5.5 * s, 15.2 * s);
    path.quadTo(5.5 * s, 17.5 * s, 7.8 * s, 17.5 * s);
    path.lineTo(18.5 * s, 17.5 * s);
    p.drawPath(path);
    p.end();

    QByteArray netBytes;
    netBytes.resize(px * px * 4);
    auto* dst = reinterpret_cast<quint32*>(netBytes.data());
    for (int y = 0; y < px; ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < px; ++x) {
            dst[y * px + x] = qToBigEndian<quint32>(static_cast<quint32>(row[x]));
        }
    }

    SniPixmap out;
    out.width = px;
    out.height = px;
    out.argb32NetworkOrder = netBytes;
    return out;
}

} // namespace zendrop

#include "SniTrayIcon.moc"
