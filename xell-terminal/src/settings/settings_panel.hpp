#pragma once

#include <SDL3/SDL.h>
#include <string>
#include <vector>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"
#include "color_picker_popup.hpp"
#include "keymap_manager.hpp"
#include "theme_manager.hpp"

namespace xterm
{
    // Sleek modular Settings overlay (Themes & Live Visual Editor + Keybindings).
    class SettingsPanel
    {
    public:
        enum class Category
        {
            Themes = 0,
            Keybindings = 1
        };

        bool isOpen() const { return open_; }
        void open();
        void close();
        void toggle();

        bool handleEvent(const SDL_Event &event);
        void render(UIRenderer &ui, const PixelRect &bounds, const UITheme &theme);

    private:
        struct ClickRect
        {
            PixelRect rect{};
            int kind = 0;
            int index = 0;
            int sub = 0;
        };

        struct ColorFieldRef
        {
            const char *group;
            const char *label;
            Color *ptr;
        };

        bool open_ = false;
        Category category_ = Category::Themes;
        int scrollY_ = 0;
        int maxScrollY_ = 0;
        PixelRect lastBounds_{};

        // Hover & focus state
        int hoverPxX_ = -1;
        int hoverPxY_ = -1;
        Uint64 caretResetMs_ = 0;

        // Active text field editing (-1 = none, -2 = theme name, -3 = keymap filter, -4 = pet awareness radius, >=0 = color field index)
        int activeFieldIdx_ = -1;
        std::string fieldBuffer_;
        int fieldCursor_ = 0;
        int fieldSelAnchor_ = -1;

        // Keymap capture state
        int capturingKeyIdx_ = -1;
        std::string keyFilter_;

        // Working copy of active theme & visual settings for live editing
        UITheme draftTheme_{};
        VisualSettings draftVisual_{};
        bool hasDraft_ = false;
        int lastSyncedThemeIdx_ = -1;
        std::string statusBanner_;

        mutable std::vector<ClickRect> clickTargets_;
        ColorPickerPopup colorPicker_;
        int draggingOpacityIdx_ = -1; // -1 = none, 0 = master, 1..8 = sections
        PixelRect draggingSliderRect_{};

        void syncDraftFromManager();
        std::vector<ColorFieldRef> buildColorFields();
        void commitActiveTextField();
        void applyDraftLive(bool persist);
        void applyOpacityFromMouseX(int mx, bool persist);
    };
} // namespace xterm
