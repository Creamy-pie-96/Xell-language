#include "theme.hpp"
#include "theme_loader.hpp"

namespace xterm
{

    UITheme makeMidnightGlassTheme()
    {
        UITheme t;
        t.id = "midnight-glass";
        t.displayName = "Midnight Glass";
        t.isDark = true;

        t.metrics = LayoutMetrics{};

        t.surfaces.windowBackdrop = Color::fromHex(0x070B12D8);
        t.surfaces.titleBarBg = Color::fromHex(0x0E1522E4);
        t.surfaces.activityBarBg = Color::fromHex(0x0C131FDC);
        t.surfaces.sidebarBg = Color::fromHex(0x111926D4);
        t.surfaces.editorBg = Color::fromHex(0x0B111CFF);
        t.surfaces.terminalBg = Color::fromHex(0x0D1420F0);
        t.surfaces.inspectorBg = Color::fromHex(0x111926D4);
        t.surfaces.aiPanelBg = Color::fromHex(0x111926D4);
        t.surfaces.statusBarBg = Color::fromHex(0x182842E8);
        t.surfaces.elevatedBg = Color::fromHex(0x162033F5);
        t.surfaces.borderSubtle = Color::fromHex(0xFFFFFF14);
        t.surfaces.borderStrong = Color::fromHex(0xFFFFFF26);
        t.surfaces.borderFocus = Color::fromHex(0x58A6FFFF);

        t.text.primary = Color::fromHex(0xE6EDF7FF);
        t.text.secondary = Color::fromHex(0x8B9BB4FF);
        t.text.muted = Color::fromHex(0x5A6B85FF);
        t.text.disabled = Color::fromHex(0x3D4C63FF);
        t.text.accent = Color::fromHex(0x58A6FFFF);
        t.text.onAccent = Color::fromHex(0x08101CFF);

        t.controls.itemHover = Color::fromHex(0xFFFFFF0D);
        t.controls.itemActive = Color::fromHex(0x58A6FF24);
        t.controls.itemSelected = Color::fromHex(0x1F3556CC);
        t.controls.tabActiveBg = Color::fromHex(0x0B111CFF);
        t.controls.tabInactiveBg = Color::fromHex(0x0E1522AA);
        t.controls.tabActiveIndicator = Color::fromHex(0x58A6FFFF);
        t.controls.scrollbarTrack = Color::fromHex(0x00000000);
        t.controls.scrollbarThumb = Color::fromHex(0x8B9BB440);
        t.controls.scrollbarThumbHover = Color::fromHex(0x8B9BB478);
        t.controls.buttonBg = Color::fromHex(0x1D2B42FF);
        t.controls.buttonHover = Color::fromHex(0x283B5AFF);
        t.controls.inputBg = Color::fromHex(0x0C1320E6);
        t.controls.inputBorder = Color::fromHex(0xFFFFFF1A);
        t.controls.inputFocusBorder = Color::fromHex(0x58A6FFFF);

        t.syntax.keyword = Color::fromHex(0xFF7B72FF);
        t.syntax.preprocessor = Color::fromHex(0xFF8E72FF);
        t.syntax.type = Color::fromHex(0x79C0FFFF);
        t.syntax.function = Color::fromHex(0xD2A8FFFF);
        t.syntax.variable = Color::fromHex(0xE6EDF7FF);
        t.syntax.member = Color::fromHex(0xA5D6FFFF);
        t.syntax.string = Color::fromHex(0xA5D6A7FF);
        t.syntax.number = Color::fromHex(0xF2CC60FF);
        t.syntax.comment = Color::fromHex(0x63738DFF);
        t.syntax.operatorToken = Color::fromHex(0x79C0FFFF);
        t.syntax.punctuation = Color::fromHex(0x8B9BB4FF);
        t.syntax.constant = Color::fromHex(0xD2A8FFFF);
        t.syntax.errorUnderline = Color::fromHex(0xF85149FF);
        t.syntax.warningUnderline = Color::fromHex(0xD29922FF);

        t.editor.gutterBg = Color::fromHex(0x0B111CFF);
        t.editor.gutterText = Color::fromHex(0x4E5E78FF);
        t.editor.gutterActiveText = Color::fromHex(0xC9D7ECFF);
        t.editor.activeLineBg = Color::fromHex(0xFFFFFF0A);
        t.editor.selectionBg = Color::fromHex(0x264F7880);
        t.editor.cursor = Color::fromHex(0x58A6FFFF);
        t.editor.indentGuide = Color::fromHex(0xFFFFFF12);
        t.editor.indentGuideActive = Color::fromHex(0x58A6FF4D);
        t.editor.minimapBg = Color::fromHex(0x0B111CCC);
        t.editor.minimapSlider = Color::fromHex(0x58A6FF26);

        t.terminal.bg = Color::fromHex(0x0D1420F0);
        t.terminal.fg = Color::fromHex(0xD8E2F0FF);
        t.terminal.cursor = Color::fromHex(0x58A6FFFF);
        t.terminal.selection = Color::fromHex(0x264F7880);
        t.terminal.ansiPalette = {{
            Color::fromHex(0x161E2EFF), // Black
            Color::fromHex(0xF85149FF), // Red
            Color::fromHex(0x3FB950FF), // Green
            Color::fromHex(0xD29922FF), // Yellow
            Color::fromHex(0x58A6FFFF), // Blue
            Color::fromHex(0xBC8CFFFF), // Magenta
            Color::fromHex(0x39C5CFFF), // Cyan
            Color::fromHex(0xB1BAC4FF), // White
            Color::fromHex(0x6E7681FF), // Bright Black
            Color::fromHex(0xFF7B72FF), // Bright Red
            Color::fromHex(0x56D364FF), // Bright Green
            Color::fromHex(0xE3B341FF), // Bright Yellow
            Color::fromHex(0x79C0FFFF), // Bright Blue
            Color::fromHex(0xD2A8FFFF), // Bright Magenta
            Color::fromHex(0x56D4DDFF), // Bright Cyan
            Color::fromHex(0xF0F6FCFF), // Bright White
        }};

        t.dashboard.headerBg = Color::fromHex(0x11192600);
        t.dashboard.accordionBg = Color::fromHex(0x141E2E80);
        t.dashboard.accordionHoverBg = Color::fromHex(0xFFFFFF0D);
        t.dashboard.accordionDivider = Color::fromHex(0xFFFFFF14);
        t.dashboard.chevronColor = Color::fromHex(0x8B9BB4FF);
        t.dashboard.badgeBg = Color::fromHex(0x58A6FF26);
        t.dashboard.badgeText = Color::fromHex(0x79C0FFFF);
        t.dashboard.symbolFunction = Color::fromHex(0xD2A8FFFF);
        t.dashboard.symbolClass = Color::fromHex(0x79C0FFFF);
        t.dashboard.symbolVariable = Color::fromHex(0xA5D6FFFF);
        t.dashboard.symbolImport = Color::fromHex(0x3FB950FF);

        t.ai.bg = Color::fromHex(0x111926E0);
        t.ai.assistantAvatarBg = Color::fromHex(0x233858FF);
        t.ai.assistantText = Color::fromHex(0xDCE5F2FF);
        t.ai.userBubbleBg = Color::fromHex(0x1B2B44CC);
        t.ai.userBubbleBorder = Color::fromHex(0x58A6FF33);
        t.ai.userText = Color::fromHex(0xE6EDF7FF);
        t.ai.codeBlockBg = Color::fromHex(0x090E17EB);
        t.ai.codeBlockBorder = Color::fromHex(0xFFFFFF1A);
        t.ai.composerBg = Color::fromHex(0x0D1524E6);
        t.ai.composerBorder = Color::fromHex(0xFFFFFF1F);
        t.ai.composerFocusBorder = Color::fromHex(0x58A6FFFF);
        t.ai.placeholderText = Color::fromHex(0x5A6B85FF);
        t.ai.sendButtonBg = Color::fromHex(0x233858FF);
        t.ai.sendButtonHoverBg = Color::fromHex(0x58A6FFFF);
        t.ai.sendIcon = Color::fromHex(0xE6EDF7FF);

        t.status.info = Color::fromHex(0x58A6FFFF);
        t.status.success = Color::fromHex(0x3FB950FF);
        t.status.warning = Color::fromHex(0xD29922FF);
        t.status.error = Color::fromHex(0xF85149FF);
        t.status.gitAdded = Color::fromHex(0x3FB950FF);
        t.status.gitModified = Color::fromHex(0xD29922FF);
        t.status.gitDeleted = Color::fromHex(0xF85149FF);

        t.effects.glassOpacity = 0.88f;
        t.effects.shadowOpacity = 0.45f;
        t.effects.enableGlowAccents = true;
        t.effects.enableRoundedCorners = true;

        return t;
    }

    UITheme makeDeepObsidianTheme()
    {
        UITheme t = makeMidnightGlassTheme();
        t.id = "deep-obsidian";
        t.displayName = "Deep Obsidian";
        t.isDark = true;

        t.surfaces.windowBackdrop = Color::fromHex(0x09090BFF);
        t.surfaces.titleBarBg = Color::fromHex(0x121216F2);
        t.surfaces.activityBarBg = Color::fromHex(0x101014EC);
        t.surfaces.sidebarBg = Color::fromHex(0x141419E6);
        t.surfaces.editorBg = Color::fromHex(0x0E0E12FF);
        t.surfaces.terminalBg = Color::fromHex(0x101014F2);
        t.surfaces.inspectorBg = Color::fromHex(0x141419E6);
        t.surfaces.aiPanelBg = Color::fromHex(0x141419E6);
        t.surfaces.statusBarBg = Color::fromHex(0x1B1B24FF);
        t.surfaces.elevatedBg = Color::fromHex(0x1C1C24F5);
        t.surfaces.borderFocus = Color::fromHex(0xA78BFAFF);

        t.text.accent = Color::fromHex(0xA78BFAFF);
        t.controls.tabActiveBg = Color::fromHex(0x0E0E12FF);
        t.controls.tabActiveIndicator = Color::fromHex(0xA78BFAFF);
        t.controls.itemSelected = Color::fromHex(0x2E2647CC);
        t.controls.inputFocusBorder = Color::fromHex(0xA78BFAFF);

        t.editor.gutterBg = Color::fromHex(0x0E0E12FF);
        t.editor.cursor = Color::fromHex(0xA78BFAFF);
        t.editor.minimapBg = Color::fromHex(0x0E0E12CC);

        t.terminal.bg = Color::fromHex(0x101014F2);
        t.terminal.cursor = Color::fromHex(0xA78BFAFF);

        t.ai.bg = Color::fromHex(0x141419E6);
        t.ai.userBubbleBg = Color::fromHex(0x231F33CC);
        t.ai.userBubbleBorder = Color::fromHex(0xA78BFA33);
        t.ai.composerFocusBorder = Color::fromHex(0xA78BFAFF);
        t.ai.sendButtonHoverBg = Color::fromHex(0xA78BFAFF);

        return t;
    }

    ThemeRegistry::ThemeRegistry()
    {
        themes_.push_back(makeMidnightGlassTheme());
        themes_.push_back(makeDeepObsidianTheme());
        activeIndex_ = 0;
    }

    ThemeRegistry &ThemeRegistry::instance()
    {
        static ThemeRegistry reg;
        return reg;
    }

    void ThemeRegistry::registerTheme(UITheme theme)
    {
        for (auto &existing : themes_)
        {
            if (existing.id == theme.id)
            {
                existing = std::move(theme);
                return;
            }
        }
        themes_.push_back(std::move(theme));
    }

    bool ThemeRegistry::setActive(const std::string &id)
    {
        for (size_t i = 0; i < themes_.size(); ++i)
        {
            if (themes_[i].id == id)
            {
                activeIndex_ = i;
                return true;
            }
        }
        return false;
    }

    const UITheme &ThemeRegistry::active() const
    {
        return themes_[activeIndex_];
    }

    UITheme &ThemeRegistry::activeMutable()
    {
        return themes_[activeIndex_];
    }

    const UITheme *ThemeRegistry::getTheme(const std::string &id) const
    {
        for (const auto &t : themes_)
        {
            if (t.id == id)
                return &t;
        }
        return nullptr;
    }

    std::vector<std::string> ThemeRegistry::listThemes() const
    {
        std::vector<std::string> ids;
        ids.reserve(themes_.size());
        for (const auto &t : themes_)
            ids.push_back(t.id);
        return ids;
    }

    std::string ThemeRegistry::cycleTheme()
    {
        if (themes_.empty())
            return "";
        activeIndex_ = (activeIndex_ + 1) % themes_.size();
        return themes_[activeIndex_].id;
    }

    void ThemeRegistry::applyThemeDataOverrides(const ThemeData &data)
    {
        if (!data.loaded)
            return;

        UITheme &t = activeMutable();
        auto overrideIf = [&](const char *key, Color &target)
        {
            auto it = data.ui.find(key);
            if (it != data.ui.end())
                target = it->second;
        };

        overrideIf("editor.background", t.surfaces.editorBg);
        overrideIf("editor.foreground", t.text.primary);
        overrideIf("editorGutter.background", t.editor.gutterBg);
        overrideIf("editorLineNumber.foreground", t.editor.gutterText);
        overrideIf("editorLineNumber.activeForeground", t.editor.gutterActiveText);
        overrideIf("editor.lineHighlightBackground", t.editor.activeLineBg);
        overrideIf("editor.selectionBackground", t.editor.selectionBg);
        overrideIf("editorCursor.foreground", t.editor.cursor);
        overrideIf("sideBar.background", t.surfaces.sidebarBg);
        overrideIf("statusBar.background", t.surfaces.statusBarBg);
        overrideIf("tab.activeBackground", t.controls.tabActiveBg);
        overrideIf("tab.inactiveBackground", t.controls.tabInactiveBg);
    }

} // namespace xterm
