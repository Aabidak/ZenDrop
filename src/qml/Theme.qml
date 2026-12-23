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

    // Surfaces
    readonly property color bg: useCaelestia ? cael.surface : (isDark ? "#0e1418" : "#f3f6f8")
    readonly property color sidebarBg: useCaelestia ? Qt.darker(cael.surface, isDark ? 1.12 : 1.02) : (isDark ? "#0b1014" : "#e9eff2")
    readonly property color surface: useCaelestia ? cael.surfaceContainer : (isDark ? "#151d23" : "#ffffff")
    readonly property color surfaceElevated: useCaelestia ? cael.surfaceContainerHigh : (isDark ? "#1c262e" : "#f6f9fa")
    readonly property color border: useCaelestia ? cael.outline : (isDark ? "#26343d" : "#d4dfe5")
    readonly property color borderSubtle: Qt.rgba(border.r, border.g, border.b, isDark ? 0.55 : 0.65)

    // Typography
    readonly property color textPrimary: useCaelestia ? cael.onSurface : (isDark ? "#eef4f6" : "#101b22")
    readonly property color textSecondary: useCaelestia ? cael.onSurfaceVariant : (isDark ? "#8ea3ae" : "#516773")
    readonly property color textMuted: Qt.rgba(textSecondary.r, textSecondary.g, textSecondary.b, 0.72)

    // Accents & semantic colors
    readonly property color accent: useCaelestia ? cael.primary : (cfg.accentColor || (isDark ? "#2ed8a3" : "#0e9f74"))
    readonly property color accentSecondary: useCaelestia ? cael.tertiary : Qt.lighter(accent, 1.25)
    readonly property color accentSoft: Qt.rgba(accent.r, accent.g, accent.b, isDark ? 0.16 : 0.13)
    readonly property color accentBorder: Qt.rgba(accent.r, accent.g, accent.b, isDark ? 0.42 : 0.35)
    readonly property color onAccent: ((accent.r * 0.299 + accent.g * 0.587 + accent.b * 0.114) > 0.56) ? "#0b1316" : "#ffffff"

    readonly property color success: isDark ? "#34d399" : "#0d9468"
    readonly property color warning: isDark ? "#f59e0b" : "#c27803"
    readonly property color danger: isDark ? "#f87171" : "#dc2626"
    readonly property color dangerSoft: Qt.rgba(danger.r, danger.g, danger.b, isDark ? 0.15 : 0.10)

    // Consistent geometry tokens
    readonly property int radiusSm: 8
    readonly property int radiusMd: 12
    readonly property int radiusLg: 16
    readonly property int animMs: reducedMotion ? 1 : 180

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
        case "compass": return "#38bdf8"
        case "shield": return "#818cf8"
        case "terminal": return "#fbbf24"
        case "spark": return "#f472b6"
        case "leaf": return "#4ade80"
        default: return accent
        }
    }
}
