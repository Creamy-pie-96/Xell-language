#pragma once

#include <functional>
#include <string>
#include <vector>
#include "../theme/theme.hpp"

namespace xterm
{
    struct VisualSettings
    {
        int editorFontSize = 13;
        float uiFontScale = 1.0f;
        int glassOpacityPct = 76; // 35..100
        bool blurEnabled = true;  // Native OS blur hint
        bool wallpaperBlurMode = false; // false = OS Glass (real see-through), true = Wallpaper Blur
        int blurRadius = 18;      // 0..40
        int frostedGrainPct = 40; // 0..100
    };

    struct ThemeEntry
    {
        UITheme theme;
        VisualSettings visual;
        std::string filePath;
        bool builtIn = false;
    };

    // Modular theme & visual settings manager (.xell-theme.json + settings.json).
    class ThemeManager
    {
    public:
        static ThemeManager &instance();

        void loadAll();
        bool saveSettings();

        const std::vector<ThemeEntry> &themes() const { return themes_; }
        std::vector<ThemeEntry> &themesMut() { return themes_; }
        int activeIndex() const { return activeIdx_; }
        ThemeEntry *activeEntry();
        const ThemeEntry *activeEntry() const;
        const VisualSettings &visualSettings() const { return visual_; }

        bool selectTheme(const std::string &id);
        bool saveTheme(ThemeEntry &entry);
        ThemeEntry *createNewTheme(const std::string &displayName, const ThemeEntry *base = nullptr);
        bool deleteTheme(const std::string &id);

        void applyLive(const UITheme &theme, const VisualSettings &visual, bool persistSettings = true);

        std::function<void(const UITheme &, const VisualSettings &)> onLiveThemeApply;

        static std::string colorToHexRGBA(Color c);
        static bool parseHexColor(const std::string &hex, Color &out);
        static std::string slugify(const std::string &name);

    private:
        ThemeManager() = default;

        std::vector<ThemeEntry> themes_;
        int activeIdx_ = 0;
        VisualSettings visual_{};

        void loadThemeFile(const std::string &path, bool builtIn);
        void loadSettingsFile();
        static void applyGlassOpacity(UITheme &t, int opacityPct);
    };
} // namespace xterm
