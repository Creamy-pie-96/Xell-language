#pragma once

// =============================================================================
// settings/terminal_settings.hpp — User settings for terminal tabs
// =============================================================================
// Stored in <config dir>/terminal.json, separate from visual/theme settings.
// =============================================================================

#include "../term/emulator/terminal.hpp"
#include "../term/session/profile.hpp"
#include <string>
#include <vector>

namespace xterm
{

    struct TerminalSettingsData
    {
        /// Profile id for new tabs: "xell", "default" (login shell), "bash",
        /// "zsh", "pwsh", "cmd", ... or "custom".
        std::string defaultProfile = "xell";
        std::string customProgram;           // used when defaultProfile == "custom"
        std::vector<std::string> customArgs; // ditto
        int scrollbackLines = 10000;         // 0..200000
        bool preserveScrollbackOnClear = true;
        bool allowClipboardWrite = true;     // OSC 52
        bool copyOnSelect = false;
    };

    class TerminalSettings
    {
    public:
        static TerminalSettings &instance();

        const TerminalSettingsData &data() const { return data_; }
        void set(const TerminalSettingsData &d);

        void load();
        bool save() const;

        /// Engine options derived from the settings.
        term::TerminalOptions engineOptions() const;

        /// Every profile the user can pick: "xell" (if found), the login
        /// shell, detected shells, and "custom" when configured.
        std::vector<term::Profile> availableProfiles() const;
        /// The profile for new tabs (falls back to the login shell).
        term::Profile defaultProfile() const;
        /// A profile by id, or the default one if unknown.
        term::Profile profileById(const std::string &id) const;

        /// Locates the Xell REPL binary (env XELL_PATH, next to this exe,
        /// project build dirs, PATH). Empty if not found.
        static std::string findXellBinary();

    private:
        TerminalSettingsData data_;
    };

} // namespace xterm
