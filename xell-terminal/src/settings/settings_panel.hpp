#pragma once

#include <SDL3/SDL.h>
#include <functional>
#include <string>
#include <vector>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"
#include "color_picker_popup.hpp"
#include "keymap_manager.hpp"
#include "theme_manager.hpp"
#ifdef XELL_ENABLE_PET
#include "pet_config.hpp"
#endif

namespace xterm
{
    // Sleek modular Settings overlay (Themes & Live Visual Editor + Keybindings).
    class SettingsPanel
    {
    public:
        enum class Category
        {
            Themes = 0,
            Keybindings = 1,
            Pet = 2, // only listed when the pet extension is built and running
            Terminal = 3
        };

        // The pet extension is running (shows the Pet category).
        void setPetAvailable(bool on) { petAvailable_ = on; }
        // Opens a file in the editor (used by "Open pets.json").
        std::function<void(const std::string &)> onOpenFile;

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

        // Settings > Terminal (terminal.json). Profiles are detected when the
        // category is opened, not every frame (it scans PATH).
        struct TermProfileRow
        {
            std::string id;
            std::string name;
            std::string program;
        };
        std::vector<TermProfileRow> termProfiles_;
        void refreshTerminalProfiles();

        bool petAvailable_ = false;
#ifdef XELL_ENABLE_PET
        // Settings > Pet edits pets.json; the pet controller hot-reloads it (one path for
        // hand edits and the sliders).
        xell::pets::PetConfig petDraft_{};
        int petSpecies_ = 0;           // tab: 0 cat, 1 fox, 2 owl
        int draggingPetField_ = -1;    // index into kPersonalityFields
        PixelRect petDragRect_{};
        Uint64 petLastSaveMs_ = 0;
        void loadPetDraft();
        void applyPetSliderFromMouseX(int mx, bool save);
        void savePetField(int fieldIdx);
        void resetPetSpecies();
#endif
    };
} // namespace xterm
