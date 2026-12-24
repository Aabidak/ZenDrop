import QtQuick

QtObject {
    id: root

    readonly property var cfg: App ? App.settings : ({})
    readonly property var cael: App ? App.caelestiaTheme : null
    readonly property string mode: cfg.themeMode || "system"
    readonly property bool useCaelestia: cael !== null && cael.available && (mode === "caelestia" || mode === "system")
    readonly property bool systemIsDark: Qt.application.styleHints.colorScheme !== Qt.ColorScheme.Light
    readonly property bool isDark: {
        if (useCaelestia) return cael.dark
        if (mode === "light") return false
        if (mode === "dark") return true
        return systemIsDark
    }
    readonly property bool reducedMotion: Boolean(cfg.reducedMotion)

    // Brand logo variant matched to light/dark appearance
    readonly property string appLogoSource: isDark ? "qrc:/icons/zendrop-dark.svg" : "qrc:/icons/zendrop-light.svg"

    // Surfaces (Caelestia wallpaper-adaptive on Caelestia; restrained ocean-glass blue/cyan standalone on XFCE/X11)
    readonly property color bg: useCaelestia ? cael.surface : (isDark ? "#0b121a" : "#f3f7fb")
    readonly property color sidebarBg: useCaelestia ? Qt.darker(cael.surface, isDark ? 1.12 : 1.02) : (isDark ? "#080e15" : "#e9f0f7")
    readonly property color surface: useCaelestia ? cael.surfaceContainer : (isDark ? "#111b26" : "#ffffff")
    readonly property color surfaceElevated: useCaelestia ? cael.surfaceContainerHigh : (isDark ? "#172432" : "#f6fafd")
    readonly property color border: useCaelestia ? cael.outline : (isDark ? "#233446" : "#d0dee9")
    readonly property color borderStrong: useCaelestia ? cael.outline : (isDark ? "#2f465e" : "#b5c8d8")
    readonly property color borderSubtle: Qt.rgba(border.r, border.g, border.b, isDark ? 0.55 : 0.65)

    // Typography (WCAG AA+ contrast verified across dark & light)
    readonly property color textPrimary: useCaelestia ? cael.onSurface : (isDark ? "#edf4fa" : "#0c1723")
    readonly property color textSecondary: useCaelestia ? cael.onSurfaceVariant : (isDark ? "#8aa2b6" : "#4b6478")
    readonly property color textMuted: Qt.rgba(textSecondary.r, textSecondary.g, textSecondary.b, 0.76)

    // Accents & semantic colors
    readonly property color accent: {
        if (useCaelestia) return cael.primary
        const raw = cfg.accentColor || "#38bdf8"
        if (!isDark && raw === "#38bdf8") return "#0284c7"
        return raw
    }
    readonly property color accentSecondary: useCaelestia ? cael.tertiary : (isDark ? Qt.lighter(accent, 1.24) : Qt.darker(accent, 1.15))
    readonly property color accentSoft: Qt.rgba(accent.r, accent.g, accent.b, isDark ? 0.15 : 0.11)
    readonly property color accentBorder: Qt.rgba(accent.r, accent.g, accent.b, isDark ? 0.42 : 0.34)
    readonly property color onAccent: ((accent.r * 0.299 + accent.g * 0.587 + accent.b * 0.114) > 0.56) ? "#07111a" : "#ffffff"

    readonly property color success: isDark ? "#34d399" : "#059669"
    readonly property color warning: isDark ? "#f59e0b" : "#b45309"
    readonly property color danger: isDark ? "#f87171" : "#dc2626"
    readonly property color dangerSoft: Qt.rgba(danger.r, danger.g, danger.b, isDark ? 0.15 : 0.10)

    // Consistent geometry tokens
    readonly property int radiusSm: 8
    readonly property int radiusMd: 12
    readonly property int radiusLg: 16
    readonly property int animMs: reducedMotion ? 1 : 170

    function avatarGlyph(avatarId) {
        switch (avatarId) {
        case "compass": return "◎"
        case "shield": return "◈"
        case "terminal": return ">_"
        case "spark": return "✦"
        case "leaf": return "❖"
        default: return "≋"
        }
    }

    function avatarTint(avatarId) {
        switch (avatarId) {
        case "compass": return isDark ? "#38bdf8" : "#0284c7"
        case "shield": return isDark ? "#7dd3fc" : "#0369a1"
        case "terminal": return isDark ? "#93c5fd" : "#1d4ed8"
        case "spark": return isDark ? "#67e8f9" : "#0891b2"
        case "leaf": return isDark ? "#34d399" : "#059669"
        default: return accent
        }
    }
}
