#pragma once

// =============================================================================
// theme.hpp — Strongly-typed UI & syntax theme system for Xell Terminal IDE
// =============================================================================
// Single source of truth for all colors, spacing, radii, and visual effects.
// =============================================================================

#include <array>
#include <string>
#include <vector>
#include "../terminal/types.hpp"

namespace xterm
{

    struct ThemeData;

    struct LayoutMetrics
    {
        int topBarHeight = 36;
        int statusBarHeight = 24;
        int activityBarWidth = 44;
        int tabBarHeight = 34;
        int breadcrumbHeight = 24;
        int panelHeaderHeight = 32;
        int treeRowHeight = 24;
        int treeIndent = 16;
        int accordionRowHeight = 32;
        int panelPadding = 12;
        int innerPadding = 8;
        int borderWidth = 1;
        int windowRadius = 10;
        int cardRadius = 8;
        int inputRadius = 8;
        int pillRadius = 4;
    };

    struct SurfaceColors
    {
        Color windowBackdrop;
        Color titleBarBg;
        Color activityBarBg;
        Color sidebarBg;
        Color editorBg;
        Color terminalBg;
        Color inspectorBg;
        Color aiPanelBg;
        Color statusBarBg;
        Color elevatedBg;
        Color borderSubtle;
        Color borderStrong;
        Color borderFocus;
    };

    struct TextColors
    {
        Color primary;
        Color secondary;
        Color muted;
        Color disabled;
        Color accent;
        Color onAccent;
    };

    struct ControlColors
    {
        Color itemHover;
        Color itemActive;
        Color itemSelected;
        Color tabActiveBg;
        Color tabInactiveBg;
        Color tabActiveIndicator;
        Color scrollbarTrack;
        Color scrollbarThumb;
        Color scrollbarThumbHover;
        Color buttonBg;
        Color buttonHover;
        Color inputBg;
        Color inputBorder;
        Color inputFocusBorder;
        Color windowClose = Color::fromHex(0xF08A84FF);
        Color windowMinimize = Color::fromHex(0xF3CA6EFF);
        Color windowMaximize = Color::fromHex(0x76D188FF);
    };

    struct SyntaxColors
    {
        Color keyword;
        Color preprocessor;
        Color type;
        Color function;
        Color variable;
        Color member;
        Color string;
        Color number;
        Color comment;
        Color operatorToken;
        Color punctuation;
        Color constant;
        Color errorUnderline;
        Color warningUnderline;
    };

    struct EditorColors
    {
        Color gutterBg;
        Color gutterText;
        Color gutterActiveText;
        Color activeLineBg;
        Color selectionBg;
        Color cursor;
        Color indentGuide;
        Color indentGuideActive;
        Color minimapBg;
        Color minimapSlider;
    };

    struct TerminalColors
    {
        Color bg;
        Color fg;
        Color cursor;
        Color selection;
        std::array<Color, 16> ansiPalette{};
    };

    struct DashboardColors
    {
        Color headerBg;
        Color accordionBg;
        Color accordionHoverBg;
        Color accordionDivider;
        Color chevronColor;
        Color badgeBg;
        Color badgeText;
        Color symbolFunction;
        Color symbolClass;
        Color symbolVariable;
        Color symbolImport;
    };

    struct AIPanelColors
    {
        Color bg;
        Color assistantAvatarBg;
        Color assistantText;
        Color userBubbleBg;
        Color userBubbleBorder;
        Color userText;
        Color codeBlockBg;
        Color codeBlockBorder;
        Color composerBg;
        Color composerBorder;
        Color composerFocusBorder;
        Color placeholderText;
        Color sendButtonBg;
        Color sendButtonHoverBg;
        Color sendIcon;
    };

    struct StatusColors
    {
        Color info;
        Color success;
        Color warning;
        Color error;
        Color gitAdded;
        Color gitModified;
        Color gitDeleted;
    };

    struct EffectSettings
    {
        float glassOpacity = 0.88f;
        float shadowOpacity = 0.45f;
        bool enableGlowAccents = true;
        bool enableRoundedCorners = true;
    };

    struct SectionOpacities
    {
        int titleBar = 100;    // 0..100 (multiplied by master glassOpacityPct)
        int statusBar = 100;   // 0..100
        int activityBar = 100; // 0..100
        int sidebar = 100;     // 0..100
        int editor = 100;      // 0..100
        int terminal = 100;    // 0..100
        int inspector = 100;   // 0..100
        int aiPanel = 100;     // 0..100
    };

    struct UITheme
    {
        std::string id;
        std::string displayName;
        bool isDark = true;

        LayoutMetrics metrics;
        SurfaceColors surfaces;
        TextColors text;
        ControlColors controls;
        SyntaxColors syntax;
        EditorColors editor;
        TerminalColors terminal;
        DashboardColors dashboard;
        AIPanelColors ai;
        StatusColors status;
        EffectSettings effects;
        SectionOpacities opacities;
    };

    /// Built-in theme factories
    UITheme makeMidnightGlassTheme();
    UITheme makeDeepObsidianTheme();

    /// Global theme registry
    class ThemeRegistry
    {
    public:
        static ThemeRegistry &instance();

        void registerTheme(UITheme theme);
        bool setActive(const std::string &id);
        const UITheme &active() const;
        UITheme &activeMutable();
        const UITheme *getTheme(const std::string &id) const;
        std::vector<std::string> listThemes() const;
        std::string cycleTheme();
        void applyThemeDataOverrides(const ThemeData &data);

    private:
        ThemeRegistry();

        std::vector<UITheme> themes_;
        size_t activeIndex_ = 0;
    };

} // namespace xterm
