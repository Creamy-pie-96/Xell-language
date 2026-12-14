#pragma once

#include <SDL3/SDL.h>
#include <string>
#include <utility>
#include <vector>

namespace xterm
{
    enum class KeyAction
    {
        // File & Tabs
        Save,
        SaveAs,
        NewFile,
        OpenFile,
        OpenFolder,
        CloseTab,
        NextTab,
        PrevTab,

        // Edit
        Undo,
        Redo,
        Copy,
        Cut,
        Paste,
        SelectAll,
        DuplicateLine,
        DeleteLine,
        Indent,
        Outdent,
        Autocomplete,

        // Search & Navigation
        Find,
        FindReplace,
        GotoLine,
        GotoDefinition,
        FindReferences,
        HoverInfo,
        RenameSymbol,
        FormatDocument,
        CommandPalette,

        // Run & Debug
        RunFile,
        RunBuildTask,
        RunWith,
        RunSelection,
        DebugRun,
        InlineEval,
        EmergencyStop,
        DebugContinueOrStart,
        DebugToggleBreakpoint,
        DebugStepOver,
        DebugStepInto,
        DebugStepOut,
        DebugStop,

        // View & App
        ToggleSidebar,
        ToggleGitPanel,
        ToggleDashboard,
        ToggleBottomPanel,
        NextBottomTab,
        PrevBottomTab,
        ToggleAI,
        ToggleMarkdownPreview,
        OpenSettings,
        SwitchToTerminal,
        SwitchToIDE,
        ZoomIn,
        ZoomOut,
        ZoomReset,
        Quit,

        Count
    };

    struct KeyChord
    {
        SDL_Keycode key = SDLK_UNKNOWN;
        bool ctrl = false;
        bool shift = false;
        bool alt = false;

        bool valid() const { return key != SDLK_UNKNOWN; }
        bool matches(const SDL_KeyboardEvent &ev, bool allowShiftVariant = false) const;
        bool operator==(const KeyChord &o) const
        {
            return key == o.key && ctrl == o.ctrl && shift == o.shift && alt == o.alt;
        }
    };

    struct KeyBindingDef
    {
        KeyAction action = KeyAction::Save;
        std::string id;
        std::string label;
        std::string category;
        KeyChord defaultChord;
        KeyChord chord;
        KeyChord altChord;
    };

    // Decoupled, persistable keymap registry (~/.config/xell/keymaps.json).
    class KeymapManager
    {
    public:
        static KeymapManager &instance();

        void load();
        bool save() const;
        void resetToDefaults();

        bool matches(KeyAction action, const SDL_KeyboardEvent &ev) const;
        bool setBinding(KeyAction action, KeyChord chord);

        const std::vector<KeyBindingDef> &bindings() const { return bindings_; }
        std::string formatForAction(KeyAction action) const;
        std::vector<std::pair<std::string, std::string>> getHelpEntries() const;

        static std::string formatChord(const KeyChord &c);
        static bool parseChord(const std::string &str, KeyChord &out);
        static std::string keyName(SDL_Keycode key);
        static SDL_Keycode keyFromName(const std::string &name);

    private:
        KeymapManager();
        void initDefaults();

        std::vector<KeyBindingDef> bindings_;
    };
} // namespace xterm
