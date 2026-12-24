import QtQuick

QtObject {
    id: root

    readonly property var cfg: App ? App.settings : ({})
    readonly property var cael: App ? App.caelestiaTheme : null
    readonly property string mode: cfg.themeMode || "system"
    readonly property bool highContrast: Boolean(cfg.highContrast)
    readonly property bool isAdaptiveMode: mode === "adaptive" || mode === "wallpaper" || mode === "caelestia"
    readonly property bool useCaelestia: cael !== null && cael.available &&
                                         (isAdaptiveMode ||
                                          (mode === "system" && (cael.caelestiaPresent || cael.source === "xdg-portal" || cael.source === "kdeglobals")))
    readonly property bool systemIsDark: (cael !== null) ? cael.dark : (Qt.application.styleHints.colorScheme !== Qt.ColorScheme.Light)
    readonly property bool isDark: {
        if (mode === "light") return false
        if (mode === "dark") return true
        if (useCaelestia) return cael.dark
        return systemIsDark
    }
    readonly property bool reducedMotion: Boolean(cfg.reducedMotion)

    // Brand logo variant matched to light/dark appearance
    readonly property string appLogoSource: isDark ? "qrc:/icons/zendrop-dark.svg" : "qrc:/icons/zendrop-light.svg"

    // Surfaces (Wallpaper/Portal/Caelestia adaptive when enabled; restrained ocean-glass palette standalone)
    readonly property color bg: highContrast
        ? (isDark ? "#05090e" : "#ffffff")
        : (useCaelestia ? cael.surface : (isDark ? "#0b121a" : "#f3f7fb"))
    readonly property color sidebarBg: highContrast
        ? (isDark ? "#03060a" : "#f1f5f9")
        : (useCaelestia ? Qt.darker(cael.surface, isDark ? 1.12 : 1.02) : (isDark ? "#080e15" : "#e9f0f7"))
    readonly property color surface: highContrast
        ? (isDark ? "#0c141e" : "#ffffff")
        : (useCaelestia ? cael.surfaceContainer : (isDark ? "#111b26" : "#ffffff"))
    readonly property color surfaceElevated: highContrast
        ? (isDark ? "#132030" : "#eef4fa")
        : (useCaelestia ? cael.surfaceContainerHigh : (isDark ? "#172432" : "#f6fafd"))
    readonly property color border: highContrast
        ? (isDark ? "#5d7d9c" : "#4b647a")
        : (useCaelestia ? cael.outline : (isDark ? "#233446" : "#d0dee9"))
    readonly property color borderStrong: highContrast
        ? (isDark ? "#8fb3d6" : "#253b4e")
        : (useCaelestia ? cael.outline : (isDark ? "#2f465e" : "#b5c8d8"))
    readonly property color borderSubtle: Qt.rgba(border.r, border.g, border.b, highContrast ? 0.85 : (isDark ? 0.55 : 0.65))

    // Typography (WCAG AA+ standard; AAA-boosted in highContrast mode)
    readonly property color textPrimary: highContrast
        ? (isDark ? "#ffffff" : "#000000")
        : (useCaelestia ? cael.onSurface : (isDark ? "#edf4fa" : "#0c1723"))
    readonly property color textSecondary: highContrast
        ? (isDark ? "#d3e3f2" : "#1d3144")
        : (useCaelestia ? cael.onSurfaceVariant : (isDark ? "#8aa2b6" : "#4b6478"))
    readonly property color textMuted: Qt.rgba(textSecondary.r, textSecondary.g, textSecondary.b, highContrast ? 0.94 : 0.76)

    // Accents & theme-independent semantic colors (Section 7 — WCAG AA+ >= 4.6:1 clamped across all swatches in Dark & Light!)
    readonly property color accent: {
        if (useCaelestia) return cael.primary
        const raw = cfg.accentColor || "#38bdf8"
        if (cael !== null) return cael.clampAccent(raw, surface)
        if (!isDark) return "#0369a1"
        return raw
    }
    readonly property color accentSecondary: useCaelestia ? cael.tertiary : (isDark ? Qt.lighter(accent, 1.24) : Qt.darker(accent, 1.15))
    readonly property color accentSoft: Qt.rgba(accent.r, accent.g, accent.b, highContrast ? 0.24 : (isDark ? 0.15 : 0.11))
    readonly property color accentBorder: Qt.rgba(accent.r, accent.g, accent.b, highContrast ? 0.72 : (isDark ? 0.42 : 0.34))
    readonly property color onAccent: ((accent.r * 0.299 + accent.g * 0.587 + accent.b * 0.114) > 0.56) ? "#07111a" : "#ffffff"

    readonly property color success: isDark ? "#34d399" : "#047857"
    readonly property color warning: isDark ? "#fbbf24" : "#b45309"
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
