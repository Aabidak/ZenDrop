#include "CaelestiaThemeAdapter.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStyleHints>
#include <QTimer>
#include <QUrl>

#include <cmath>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zendrop {

namespace {

double srgbChannelLinear(double c) {
    return (c <= 0.03928) ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4);
}

double relativeLuminance(const QColor& c) {
    return 0.2126 * srgbChannelLinear(c.redF()) +
           0.7152 * srgbChannelLinear(c.greenF()) +
           0.0722 * srgbChannelLinear(c.blueF());
}

bool queryXdgPortalAppearance(bool* hasColorScheme, bool* isDarkOut, QColor* portalAccentOut) {
    if (hasColorScheme) *hasColorScheme = false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface() ||
        !bus.interface()->isServiceRegistered(QStringLiteral("org.freedesktop.portal.Desktop"))) {
        return false;
    }

    bool any = false;
    // 1. color-scheme: 0 = no preference, 1 = prefer dark, 2 = prefer light
    {
        QDBusMessage call = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.portal.Desktop"),
            QStringLiteral("/org/freedesktop/portal/desktop"),
            QStringLiteral("org.freedesktop.portal.Settings"),
            QStringLiteral("ReadOne"));
        call.setAutoStartService(false);
        call << QStringLiteral("org.freedesktop.appearance") << QStringLiteral("color-scheme");
        const QDBusMessage msg = bus.call(call, QDBus::Block, 250);
        if (msg.type() == QDBusMessage::ReplyMessage && !msg.arguments().isEmpty()) {
            QVariant v = msg.arguments().first();
            if (v.canConvert<QDBusVariant>())
                v = v.value<QDBusVariant>().variant();
            if (v.canConvert<QDBusVariant>())
                v = v.value<QDBusVariant>().variant();
            bool ok = false;
            const uint cs = v.toUInt(&ok);
            if (ok && (cs == 1 || cs == 2)) {
                if (hasColorScheme) *hasColorScheme = true;
                if (isDarkOut) *isDarkOut = (cs == 1);
                any = true;
            }
        }
    }

    // 2. accent-color: (ddd) RGB tuple in [0.0, 1.0] (XDG Portal v1.17+: GNOME 47+, KDE Plasma 6+, COSMIC)
    if (portalAccentOut) {
        QDBusMessage call = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.portal.Desktop"),
            QStringLiteral("/org/freedesktop/portal/desktop"),
            QStringLiteral("org.freedesktop.portal.Settings"),
            QStringLiteral("ReadOne"));
        call.setAutoStartService(false);
        call << QStringLiteral("org.freedesktop.appearance") << QStringLiteral("accent-color");
        const QDBusMessage msg = bus.call(call, QDBus::Block, 250);
        if (msg.type() == QDBusMessage::ReplyMessage && !msg.arguments().isEmpty()) {
            QVariant v = msg.arguments().first();
            while (v.canConvert<QDBusVariant>())
                v = v.value<QDBusVariant>().variant();
            if (v.canConvert<QDBusArgument>()) {
                const QDBusArgument arg = v.value<QDBusArgument>();
                if (arg.currentType() == QDBusArgument::StructureType) {
                    double r = -1.0, g = -1.0, b = -1.0;
                    arg.beginStructure();
                    arg >> r >> g >> b;
                    arg.endStructure();
                    if (r >= 0.0 && r <= 1.0 && g >= 0.0 && g <= 1.0 && b >= 0.0 && b <= 1.0) {
                        *portalAccentOut = QColor::fromRgbF(static_cast<float>(r),
                                                            static_cast<float>(g),
                                                            static_cast<float>(b));
                        any = true;
                    }
                }
            }
        }
    }
    return any;
}

bool readKdeGlobalsTheme(const QString& homeDir, bool* hasDarkOut, bool* isDarkOut, QColor* accentOut) {
    QFile f(homeDir + QStringLiteral("/.config/kdeglobals"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    bool foundAny = false;
    QString section;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            section = line.mid(1, line.size() - 2);
            continue;
        }
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString k = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        if (section == QLatin1String("General") && k == QLatin1String("AccentColor") && accentOut) {
            const QStringList rgb = val.split(QLatin1Char(','));
            if (rgb.size() >= 3) {
                const QColor c(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt());
                if (c.isValid()) {
                    *accentOut = c;
                    foundAny = true;
                }
            }
        } else if (section == QLatin1String("Colors:View") && k == QLatin1String("BackgroundNormal")) {
            const QStringList rgb = val.split(QLatin1Char(','));
            if (rgb.size() >= 3) {
                const QColor bg(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt());
                if (bg.isValid()) {
                    if (hasDarkOut) *hasDarkOut = true;
                    if (isDarkOut) *isDarkOut = (relativeLuminance(bg) < 0.35);
                    foundAny = true;
                }
            }
        }
    }
    return foundAny;
}

bool readCosmicThemeMode(const QString& homeDir, bool* isDarkOut) {
    QFile f(homeDir + QStringLiteral("/.config/cosmic/com.system76.CosmicTheme.Mode/v1/is_dark"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    const QString s = QString::fromUtf8(f.readAll()).trimmed().toLower();
    if (s == QLatin1String("true") || s == QLatin1String("false")) {
        if (isDarkOut) *isDarkOut = (s == QLatin1String("true"));
        return true;
    }
    return false;
}

bool readGtkDarkPreference(const QString& homeDir, bool* isDarkOut) {
    for (const QString& rel : {QStringLiteral("/.config/gtk-4.0/settings.ini"),
                               QStringLiteral("/.config/gtk-3.0/settings.ini")}) {
        QFile f(homeDir + rel);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        while (!f.atEnd()) {
            const QString ln = QString::fromUtf8(f.readLine()).trimmed();
            if (ln.startsWith(QLatin1String("gtk-application-prefer-dark-theme"))) {
                const QString v = ln.section(QLatin1Char('='), 1).trimmed().toLower();
                if (isDarkOut) *isDarkOut = (v == QLatin1String("1") || v == QLatin1String("true"));
                return true;
            }
            if (ln.startsWith(QLatin1String("gtk-theme-name"))) {
                const QString v = ln.section(QLatin1Char('='), 1).trimmed().toLower();
                if (v.contains(QLatin1String("dark"))) {
                    if (isDarkOut) *isDarkOut = true;
                    return true;
                }
            }
        }
    }
    return false;
}

QString discoverConfiguredWallpaperPath(const QString& homeDir) {
    if (!qEnvironmentVariableIsEmpty("ZENDROP_WALLPAPER_PATH")) {
        const QString ov = qEnvironmentVariable("ZENDROP_WALLPAPER_PATH").trimmed();
        if (QFileInfo::exists(ov))
            return ov;
    }

    auto cleanCandidate = [](QString raw) -> QString {
        raw = raw.trimmed().remove(QLatin1Char('"')).remove(QLatin1Char('\''));
        if (raw.startsWith(QLatin1String("file://")))
            raw = QUrl(raw).toLocalFile();
        if (raw.startsWith(QLatin1String("~/")))
            raw = QDir::homePath() + raw.mid(1);
        const QFileInfo fi(raw);
        if (fi.exists() && fi.isFile())
            return fi.absoluteFilePath();
        return {};
    };

    // 1. KDE Plasma appletsrc (`Image=file:///...`)
    {
        QFile f(homeDir + QStringLiteral("/.config/plasma-org.kde.plasma.desktop-appletsrc"));
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            while (!f.atEnd()) {
                const QString ln = QString::fromUtf8(f.readLine()).trimmed();
                if (ln.startsWith(QLatin1String("Image="))) {
                    const QString c = cleanCandidate(ln.mid(6));
                    if (!c.isEmpty()) return c;
                }
            }
        }
    }

    // 2. Xfce (`xfce4-desktop.xml` `<property name="last-image" type="string" value="..."/>`)
    {
        QFile f(homeDir + QStringLiteral("/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-desktop.xml"));
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString xml = QString::fromUtf8(f.readAll());
            static const QRegularExpression rx(QStringLiteral("name=\"last-image\"[^>]*value=\"([^\"]+)\""));
            const auto m = rx.match(xml);
            if (m.hasMatch()) {
                const QString c = cleanCandidate(m.captured(1));
                if (!c.isEmpty()) return c;
            }
        }
    }

    // 3. LXQt (`pcmanfm-qt/lxqt/settings.conf` `Wallpaper=...`) & LXDE (`pcmanfm/LXDE/desktop-items-0.conf` `wallpaper=...`)
    for (const QString& rel : {QStringLiteral("/.config/pcmanfm-qt/lxqt/settings.conf"),
                               QStringLiteral("/.config/pcmanfm/LXDE/desktop-items-0.conf"),
                               QStringLiteral("/.config/pcmanfm/default/desktop-items-0.conf")}) {
        QFile f(homeDir + rel);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            while (!f.atEnd()) {
                const QString ln = QString::fromUtf8(f.readLine()).trimmed();
                if (ln.startsWith(QLatin1String("Wallpaper="), Qt::CaseInsensitive)) {
                    const QString c = cleanCandidate(ln.section(QLatin1Char('='), 1));
                    if (!c.isEmpty()) return c;
                }
            }
        }
    }

    // 4. COSMIC (`com.system76.CosmicBackground/v1/all` `Path("...")`)
    {
        QFile f(homeDir + QStringLiteral("/.config/cosmic/com.system76.CosmicBackground/v1/all"));
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString ron = QString::fromUtf8(f.readAll());
            static const QRegularExpression rx(QStringLiteral("Path\\(\"([^\"]+)\"\\)"));
            const auto m = rx.match(ron);
            if (m.hasMatch()) {
                const QString c = cleanCandidate(m.captured(1));
                if (!c.isEmpty()) return c;
            }
        }
    }

    // 5. i3 / Openbox (`~/.fehbg`) & Sway (`~/.config/sway/config` `output * bg <path>`)
    {
        QFile feh(homeDir + QStringLiteral("/.fehbg"));
        if (feh.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString txt = QString::fromUtf8(feh.readAll());
            static const QRegularExpression rx(QStringLiteral("'([^']+)'"));
            auto it = rx.globalMatch(txt);
            QString lastMatch;
            while (it.hasNext()) lastMatch = it.next().captured(1);
            const QString c = cleanCandidate(lastMatch);
            if (!c.isEmpty()) return c;
        }
        QFile sw(homeDir + QStringLiteral("/.config/sway/config"));
        if (sw.open(QIODevice::ReadOnly | QIODevice::Text)) {
            while (!sw.atEnd()) {
                const QString ln = QString::fromUtf8(sw.readLine()).trimmed();
                if (ln.startsWith(QLatin1String("output ")) && ln.contains(QLatin1String(" bg "))) {
                    const QString afterBg = ln.section(QStringLiteral(" bg "), 1).section(QLatin1Char(' '), 0, 0);
                    const QString c = cleanCandidate(afterBg);
                    if (!c.isEmpty()) return c;
                }
            }
        }
    }

    return {};
}

} // namespace

double CaelestiaThemeAdapter::wcagContrastRatio(const QColor& a, const QColor& b) {
    const double l1 = relativeLuminance(a);
    const double l2 = relativeLuminance(b);
    const double hi = std::max(l1, l2);
    const double lo = std::min(l1, l2);
    return (hi + 0.05) / (lo + 0.05);
}

QColor CaelestiaThemeAdapter::ensureReadableAccent(const QColor& raw, const QColor& surfaceBg) {
    QColor c = raw.isValid() ? raw : QColor(QStringLiteral("#38bdf8"));
    float h = 0.0f, s = 0.0f, l = 0.0f;
    c.getHslF(&h, &s, &l);
    if (h < 0.0f) h = 0.55f;
    s = std::clamp(s, 0.45f, 0.90f);
    const bool bgIsDark = relativeLuminance(surfaceBg) < 0.25;
    l = bgIsDark ? std::clamp(l, 0.56f, 0.78f) : std::clamp(l, 0.26f, 0.44f);
    c = QColor::fromHslF(h, s, l);

    // Guarantee >= 4.6:1 WCAG AA+ contrast against surfaceBg
    for (int step = 0; step < 24 && wcagContrastRatio(c, surfaceBg) < 4.6; ++step) {
        l = bgIsDark ? std::min(0.88f, l + 0.02f) : std::max(0.16f, l - 0.02f);
        c = QColor::fromHslF(h, s, l);
    }
    return c;
}

QColor CaelestiaThemeAdapter::extractReadableAccentFromWallpaper(const QString& imagePath,
                                                                 bool darkSurface,
                                                                 const QString& cacheFilePath) {
    const QColor surfaceBg = darkSurface ? QColor(QStringLiteral("#111b26")) : QColor(QStringLiteral("#ffffff"));
    const QFileInfo fi(imagePath);
    if (imagePath.isEmpty() || !fi.exists() || !fi.isFile() || fi.size() <= 0 || fi.size() > 32LL * 1024 * 1024)
        return {};
    const QString canon = fi.canonicalFilePath();
    if (canon.isEmpty())
        return {};
    // Refuse symlinks (including ancestor directory symlinks!) pointing outside /usr/share or /usr/local/share
    const bool hasAnySymlink = fi.isSymLink() || (QDir::cleanPath(fi.absoluteFilePath()) != canon);
    if (hasAnySymlink &&
        !canon.startsWith(QLatin1String("/usr/share/")) &&
        !canon.startsWith(QLatin1String("/usr/local/share/"))) {
        return {};
    }

    const QString cacheKey = QStringLiteral("%1|%2|%3|%4")
        .arg(canon)
        .arg(fi.lastModified().toSecsSinceEpoch())
        .arg(fi.size())
        .arg(darkSurface ? 1 : 0);

    QJsonObject cacheObj;
    if (!cacheFilePath.isEmpty()) {
        const QFileInfo cfi(cacheFilePath);
        if (cfi.isSymLink())
            return {};
        if (cfi.exists()) {
            QFile cf(cacheFilePath);
            if (cf.open(QIODevice::ReadOnly)) {
                const QJsonDocument doc = QJsonDocument::fromJson(cf.readAll());
                if (doc.isObject()) {
                    cacheObj = doc.object();
                    const QString hit = cacheObj.value(cacheKey).toString();
                    if (!hit.isEmpty() && QColor(hit).isValid())
                        return QColor(hit);
                }
            }
        }
    }

    QImageReader reader(canon);
    reader.setAutoTransform(true);
    reader.setScaledSize(QSize(48, 48));
    const QImage img = reader.read().convertToFormat(QImage::Format_RGB32);
    if (img.isNull())
        return {};

    // 12-bin hue histogram weighted by saturation & mid-luminance vibrancy
    double binWeight[12]{};
    double binR[12]{};
    double binG[12]{};
    double binB[12]{};

    for (int y = 0; y < img.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QColor px(row[x]);
            float h = 0.0f, s = 0.0f, l = 0.0f;
            px.getHslF(&h, &s, &l);
            if (h < 0.0f || s < 0.14f || l < 0.08f || l > 0.92f)
                continue;
            const int b = std::clamp(static_cast<int>(h * 12.0f), 0, 11);
            const double w = static_cast<double>(s) * (1.0 - std::abs(static_cast<double>(l) - 0.52));
            binWeight[b] += w;
            binR[b] += px.redF() * w;
            binG[b] += px.greenF() * w;
            binB[b] += px.blueF() * w;
        }
    }

    int bestBin = -1;
    double bestW = 0.0;
    for (int b = 0; b < 12; ++b) {
        if (binWeight[b] > bestW) {
            bestW = binWeight[b];
            bestBin = b;
        }
    }

    QColor rawAccent = (bestBin >= 0 && bestW > 0.05)
        ? QColor::fromRgbF(static_cast<float>(binR[bestBin] / bestW),
                           static_cast<float>(binG[bestBin] / bestW),
                           static_cast<float>(binB[bestBin] / bestW))
        : QColor(QStringLiteral("#38bdf8"));
    const QColor readable(ensureReadableAccent(rawAccent, surfaceBg).name(QColor::HexRgb));

    if (!cacheFilePath.isEmpty()) {
        const QFileInfo cfi(cacheFilePath);
        if (!cfi.isSymLink()) {
            QDir().mkpath(cfi.absolutePath());
            if (cacheObj.size() >= 16)
                cacheObj = QJsonObject{};
            cacheObj[cacheKey] = readable.name(QColor::HexRgb);
            const QByteArray payload = QJsonDocument(cacheObj).toJson(QJsonDocument::Compact);
            const QString tmpPath = QStringLiteral("%1/.%2.tmp.%3.%4")
                .arg(cfi.absolutePath(), cfi.fileName())
                .arg(::getpid())
                .arg(QDateTime::currentMSecsSinceEpoch());
            const int fd = ::open(QFile::encodeName(tmpPath).constData(),
                                  O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC,
                                  0600);
            if (fd >= 0) {
                (void)::fchmod(fd, 0600);
                const ssize_t wr = ::write(fd, payload.constData(), static_cast<size_t>(payload.size()));
                ::close(fd);
                if (wr == payload.size()) {
                    if (::rename(QFile::encodeName(tmpPath).constData(),
                                 QFile::encodeName(cacheFilePath).constData()) != 0) {
                        ::unlink(QFile::encodeName(tmpPath).constData());
                    }
                } else {
                    ::unlink(QFile::encodeName(tmpPath).constData());
                }
            }
        }
    }
    return readable;
}

CaelestiaThemeAdapter::CaelestiaThemeAdapter(QObject* parent) : QObject(parent) {
    m_homeDir = qEnvironmentVariable("ZENDROP_HOME").isEmpty()
        ? QDir::homePath()
        : qEnvironmentVariable("ZENDROP_HOME");
    m_schemePath = m_homeDir + QStringLiteral("/.local/state/caelestia/scheme.json");
    const QString cacheBase = qEnvironmentVariable("ZENDROP_HOME").isEmpty()
        ? (qEnvironmentVariable("XDG_CACHE_HOME", QDir::homePath() + QStringLiteral("/.cache")) + QStringLiteral("/zendrop"))
        : (m_homeDir + QStringLiteral("/cache"));
    m_cachePath = cacheBase + QStringLiteral("/wallpaper-palette.json");

    const QStringList watchCandidates{
        m_schemePath,
        m_homeDir + QStringLiteral("/.config/kdeglobals"),
        m_homeDir + QStringLiteral("/.config/cosmic/com.system76.CosmicTheme.Mode/v1/is_dark"),
        m_homeDir + QStringLiteral("/.config/gtk-3.0/settings.ini"),
        m_homeDir + QStringLiteral("/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-desktop.xml")
    };
    for (const QString& p : watchCandidates) {
        if (QFileInfo::exists(p))
            m_watcher.addPath(p);
    }
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString& changedPath) {
        QTimer::singleShot(140, this, [this, changedPath]() {
            if (QFileInfo::exists(changedPath) && !m_watcher.files().contains(changedPath))
                m_watcher.addPath(changedPath);
            reload();
        });
    });

    // Event-driven XDG Desktop Portal theme/accent subscription (zero polling!)
    QDBusConnection::sessionBus().connect(
        QStringLiteral("org.freedesktop.portal.Desktop"),
        QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.Settings"),
        QStringLiteral("SettingChanged"),
        this,
        SLOT(onPortalSettingChanged(QString,QString,QDBusVariant)));

    reload();
}

void CaelestiaThemeAdapter::onPortalSettingChanged(const QString& ns, const QString& /*key*/, const QDBusVariant& /*value*/) {
    if (ns == QLatin1String("org.freedesktop.appearance"))
        reload();
}

void CaelestiaThemeAdapter::applyDerivedPaletteFromAccent(const QColor& rawAccent, bool dark, const QString& sourceName) {
    m_dark = dark;
    if (dark) {
        m_surface = QColor(QStringLiteral("#0b121a"));
        m_surfaceContainer = QColor(QStringLiteral("#111b26"));
        m_surfaceContainerHigh = QColor(QStringLiteral("#172432"));
        m_onSurface = QColor(QStringLiteral("#edf4fa"));
        m_onSurfaceVariant = QColor(QStringLiteral("#8aa2b6"));
        m_outline = QColor(QStringLiteral("#233446"));
    } else {
        m_surface = QColor(QStringLiteral("#f3f7fb"));
        m_surfaceContainer = QColor(QStringLiteral("#ffffff"));
        m_surfaceContainerHigh = QColor(QStringLiteral("#f6fafd"));
        m_onSurface = QColor(QStringLiteral("#0c1723"));
        m_onSurfaceVariant = QColor(QStringLiteral("#4b6478"));
        m_outline = QColor(QStringLiteral("#d0dee9"));
    }
    m_primary = ensureReadableAccent(rawAccent, m_surfaceContainer);
    m_secondary = dark ? m_primary.darker(115) : m_primary.lighter(112);
    m_tertiary = dark ? m_primary.lighter(124) : m_primary.darker(118);
    m_source = sourceName;
}

bool CaelestiaThemeAdapter::tryLoadCaelestia() {
    QFile f(m_schemePath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return false;

    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return false;
    const QJsonObject root = doc.object();
    const QJsonObject cols = root.value(QStringLiteral("colours")).toObject();
    if (cols.isEmpty())
        return false;

    auto readHex = [&](const char* key, const QColor& fallback) -> QColor {
        const QString hex = cols.value(QLatin1String(key)).toString().trimmed();
        if (hex.size() == 6 || hex.size() == 8) {
            const QColor c(QStringLiteral("#") + hex);
            if (c.isValid()) return c;
        }
        return fallback;
    };

    m_caelestiaPresent = true;
    m_available = true;
    m_source = QStringLiteral("caelestia");
    m_dark = root.value(QStringLiteral("mode")).toString(QStringLiteral("dark")) != QLatin1String("light");
    m_primary = readHex("primary", m_primary);
    m_secondary = readHex("secondary", m_secondary);
    m_tertiary = readHex("tertiary", m_tertiary);
    m_surface = readHex("surface", m_surface);
    m_surfaceContainer = readHex("surfaceContainer", m_surfaceContainer);
    m_surfaceContainerHigh = readHex("surfaceContainerHigh", m_surfaceContainerHigh);
    m_onSurface = readHex("onSurface", m_onSurface);
    m_onSurfaceVariant = readHex("onSurfaceVariant", m_onSurfaceVariant);
    m_outline = readHex("outlineVariant", m_outline);
    return true;
}

bool CaelestiaThemeAdapter::tryLoadDesktopAndWallpaper() {
    m_caelestiaPresent = false;
    bool dark = true;
    if (qApp && QGuiApplication::styleHints())
        dark = (QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light);

    bool hasScheme = false;
    QColor portalAccent;
    queryXdgPortalAppearance(&hasScheme, &dark, &portalAccent);

    bool kdeHasDark = false;
    bool kdeDark = dark;
    QColor kdeAccent;
    const bool hasKde = readKdeGlobalsTheme(m_homeDir, &kdeHasDark, &kdeDark, &kdeAccent);
    if (!hasScheme && kdeHasDark) {
        dark = kdeDark;
        hasScheme = true;
    }

    bool cosmicDark = dark;
    if (!hasScheme && readCosmicThemeMode(m_homeDir, &cosmicDark)) {
        dark = cosmicDark;
        hasScheme = true;
    }

    bool gtkDark = dark;
    if (!hasScheme && readGtkDarkPreference(m_homeDir, &gtkDark)) {
        dark = gtkDark;
        hasScheme = true;
    }

    // Prefer authoritative XDG Portal / KDE Plasma system accent colors before wallpaper extraction so `"system"` mode reflects live desktop accents!
    if (portalAccent.isValid()) {
        m_available = true;
        applyDerivedPaletteFromAccent(portalAccent, dark, QStringLiteral("xdg-portal"));
        return true;
    }

    if (hasKde && kdeAccent.isValid()) {
        m_available = true;
        applyDerivedPaletteFromAccent(kdeAccent, dark, QStringLiteral("kdeglobals"));
        return true;
    }

    const QString wp = discoverConfiguredWallpaperPath(m_homeDir);
    if (!wp.isEmpty()) {
        const QColor wpAccent = extractReadableAccentFromWallpaper(wp, dark, m_cachePath);
        if (wpAccent.isValid()) {
            m_available = true;
            applyDerivedPaletteFromAccent(wpAccent, dark, QStringLiteral("wallpaper-adaptive"));
            return true;
        }
    }

    m_available = false;
    applyDerivedPaletteFromAccent(QColor(QStringLiteral("#38bdf8")), dark, QStringLiteral("zendrop-default"));
    return false;
}

void CaelestiaThemeAdapter::reload() {
    if (!tryLoadCaelestia())
        tryLoadDesktopAndWallpaper();
    emit paletteChanged();
}

} // namespace zendrop
