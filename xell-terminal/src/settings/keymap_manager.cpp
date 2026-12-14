#include "keymap_manager.hpp"
#include "settings_paths.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <unordered_map>

namespace xterm
{
    namespace
    {
        std::string trimWs(const std::string &s)
        {
            size_t a = 0;
            while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
                ++a;
            size_t b = s.size();
            while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
                --b;
            return s.substr(a, b - a);
        }

        std::string toLowerCopy(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
    } // namespace

    bool KeyChord::matches(const SDL_KeyboardEvent &ev, bool allowShiftVariant) const
    {
        if (key == SDLK_UNKNOWN)
            return false;
        bool evCtrl = (ev.mod & SDL_KMOD_CTRL) != 0;
        bool evShift = (ev.mod & SDL_KMOD_SHIFT) != 0;
        bool evAlt = (ev.mod & SDL_KMOD_ALT) != 0;

        if (evCtrl != ctrl || evAlt != alt)
            return false;
        if (!allowShiftVariant && evShift != shift)
            return false;

        if (ev.key == key)
            return true;

        // Equivalence for zoom / numpad keys
        if (key == SDLK_EQUALS && (ev.key == SDLK_PLUS || ev.key == SDLK_KP_PLUS))
            return true;
        if (key == SDLK_MINUS && ev.key == SDLK_KP_MINUS)
            return true;
        if (key == SDLK_0 && ev.key == SDLK_KP_0)
            return true;
        if ((key == SDLK_RETURN && ev.key == SDLK_KP_ENTER) ||
            (key == SDLK_KP_ENTER && ev.key == SDLK_RETURN))
            return true;
        return false;
    }

    KeymapManager &KeymapManager::instance()
    {
        static KeymapManager inst;
        return inst;
    }

    KeymapManager::KeymapManager()
    {
        initDefaults();
    }

    void KeymapManager::initDefaults()
    {
        bindings_.clear();
        auto add = [&](KeyAction act, const char *id, const char *label, const char *cat,
                       KeyChord def, KeyChord alt = {})
        {
            bindings_.push_back({act, id, label, cat, def, def, alt});
        };

        // File & Tabs
        add(KeyAction::Save, "file.save", "Save File", "File & Tabs", {SDLK_S, true, false, false});
        add(KeyAction::SaveAs, "file.saveAs", "Save File As", "File & Tabs", {SDLK_S, true, true, false});
        add(KeyAction::NewFile, "file.new", "New File", "File & Tabs", {SDLK_N, true, false, false});
        add(KeyAction::OpenFile, "file.open", "Open File", "File & Tabs", {SDLK_O, true, false, false});
        add(KeyAction::OpenFolder, "file.openFolder", "Open Folder / Workspace", "File & Tabs", {SDLK_O, true, true, false});
        add(KeyAction::CloseTab, "tab.close", "Close Tab", "File & Tabs", {SDLK_W, true, false, false});
        add(KeyAction::NextTab, "tab.next", "Next Editor Tab", "File & Tabs", {SDLK_TAB, true, false, false});
        add(KeyAction::PrevTab, "tab.prev", "Previous Editor Tab", "File & Tabs", {SDLK_TAB, true, true, false});

        // Edit
        add(KeyAction::Undo, "edit.undo", "Undo", "Edit", {SDLK_Z, true, false, false});
        add(KeyAction::Redo, "edit.redo", "Redo", "Edit", {SDLK_Y, true, false, false}, {SDLK_Z, true, true, false});
        add(KeyAction::Copy, "edit.copy", "Copy", "Edit", {SDLK_C, true, false, false}, {SDLK_C, true, true, false});
        add(KeyAction::Cut, "edit.cut", "Cut", "Edit", {SDLK_X, true, false, false});
        add(KeyAction::Paste, "edit.paste", "Paste", "Edit", {SDLK_V, true, false, false});
        add(KeyAction::SelectAll, "edit.selectAll", "Select All", "Edit", {SDLK_A, true, false, false}, {SDLK_A, true, true, false});
        add(KeyAction::DuplicateLine, "edit.duplicateLine", "Duplicate Line", "Edit", {SDLK_D, true, false, false});
        add(KeyAction::DeleteLine, "edit.deleteLine", "Delete Line / Clear Output", "Edit", {SDLK_L, true, false, false});
        add(KeyAction::Indent, "edit.indent", "Indent Line", "Edit", {SDLK_RIGHTBRACKET, true, false, false});
        add(KeyAction::Outdent, "edit.outdent", "Outdent Line", "Edit", {SDLK_LEFTBRACKET, true, false, false});
        add(KeyAction::Autocomplete, "edit.autocomplete", "Trigger Autocomplete", "Edit", {SDLK_SPACE, true, false, false});

        // Search & Navigation
        add(KeyAction::Find, "search.find", "Find", "Search & Navigation", {SDLK_F, true, false, false});
        add(KeyAction::FindReplace, "search.replace", "Find & Replace", "Search & Navigation", {SDLK_H, true, false, false});
        add(KeyAction::GotoLine, "nav.gotoLine", "Go to Line", "Search & Navigation", {SDLK_G, true, false, false});
        add(KeyAction::GotoDefinition, "lsp.gotoDefinition", "Go to Definition", "Search & Navigation", {SDLK_F12, false, false, false});
        add(KeyAction::FindReferences, "lsp.findReferences", "Find All References", "Search & Navigation", {SDLK_F12, false, true, false});
        add(KeyAction::HoverInfo, "lsp.hoverInfo", "Hover Documentation (Ctrl+K Ctrl+I)", "Search & Navigation", {SDLK_K, true, false, false});
        add(KeyAction::RenameSymbol, "lsp.renameSymbol", "Rename Symbol", "Edit", {SDLK_F2, false, false, false});
        add(KeyAction::FormatDocument, "edit.formatDocument", "Format Document", "Edit", {SDLK_I, true, true, false});
        add(KeyAction::CommandPalette, "nav.commandPalette", "Command Palette", "Search & Navigation", {SDLK_P, true, true, false});

        // Run & Debug
        add(KeyAction::RunFile, "run.file", "Run Current File", "Run & Debug", {SDLK_R, true, false, false});
        add(KeyAction::RunBuildTask, "run.buildTask", "Run Build Task", "Run & Debug", {SDLK_B, true, true, false});
        add(KeyAction::RunWith, "run.with", "Run With / Tasks...", "Run & Debug", {SDLK_R, true, false, true});
        add(KeyAction::RunSelection, "run.selection", "Run Selection in REPL", "Run & Debug", {SDLK_RETURN, true, false, false});
        add(KeyAction::DebugRun, "run.debugRun", "Debug Run (Lifecycle)", "Run & Debug", {SDLK_R, true, true, false});
        add(KeyAction::InlineEval, "run.inlineEval", "Inline Evaluate", "Run & Debug", {SDLK_E, true, true, false});
        add(KeyAction::EmergencyStop, "run.stop", "Emergency Stop", "Run & Debug", {SDLK_K, true, true, false}, {SDLK_Q, true, true, false});
        add(KeyAction::DebugContinueOrStart, "debug.continue", "Debug Start / Continue", "Run & Debug", {SDLK_F5, false, false, false});
        add(KeyAction::DebugToggleBreakpoint, "debug.breakpoint", "Toggle Breakpoint", "Run & Debug", {SDLK_F9, false, false, false});
        add(KeyAction::DebugStepOver, "debug.stepOver", "Step Over", "Run & Debug", {SDLK_F10, false, false, false});
        add(KeyAction::DebugStepInto, "debug.stepInto", "Step Into", "Run & Debug", {SDLK_F11, false, false, false});
        add(KeyAction::DebugStepOut, "debug.stepOut", "Step Out", "Run & Debug", {SDLK_F11, false, true, false});
        add(KeyAction::DebugStop, "debug.stop", "Stop Debug Session", "Run & Debug", {SDLK_F12, false, false, false});

        // View & Application
        add(KeyAction::ToggleSidebar, "view.sidebar", "Toggle Sidebar", "View & App", {SDLK_B, true, false, false});
        add(KeyAction::ToggleGitPanel, "view.git", "Toggle Git Panel", "View & App", {SDLK_G, true, true, false});
        add(KeyAction::ToggleDashboard, "view.inspector", "Toggle Inspector Panel", "View & App", {SDLK_D, true, true, false});
        add(KeyAction::ToggleBottomPanel, "view.bottomPanel", "Toggle Bottom Panel", "View & App", {SDLK_GRAVE, true, false, false});
        add(KeyAction::NextBottomTab, "view.nextBottomTab", "Next Bottom Tab", "View & App", {SDLK_PAGEDOWN, true, false, false});
        add(KeyAction::PrevBottomTab, "view.prevBottomTab", "Previous Bottom Tab", "View & App", {SDLK_PAGEUP, true, false, false});
        add(KeyAction::ToggleAI, "view.ai", "Toggle AI Assistant", "View & App", {SDLK_I, true, true, false});
        add(KeyAction::ToggleMarkdownPreview, "view.markdownPreview", "Toggle Markdown Preview", "View & App", {SDLK_V, true, true, false});
        add(KeyAction::OpenSettings, "app.settings", "Open Settings", "View & App", {SDLK_COMMA, true, false, false});
        add(KeyAction::SwitchToTerminal, "app.terminal", "Switch to Terminal Mode", "View & App", {SDLK_T, true, false, false}, {SDLK_GRAVE, true, true, false});
        // Terminal window -> IDE. A Ctrl+Shift chord so it never steals a key a program needs.
        add(KeyAction::SwitchToIDE, "app.ide", "Switch to IDE Mode (from terminal)", "View & App", {SDLK_GRAVE, true, true, false});
        add(KeyAction::ZoomIn, "app.zoomIn", "Zoom In", "View & App", {SDLK_EQUALS, true, false, false});
        add(KeyAction::ZoomOut, "app.zoomOut", "Zoom Out", "View & App", {SDLK_MINUS, true, false, false});
        add(KeyAction::ZoomReset, "app.zoomReset", "Reset Zoom", "View & App", {SDLK_0, true, false, false});
        add(KeyAction::Quit, "app.quit", "Quit Xell IDE", "View & App", {SDLK_Q, true, false, false});
    }

    void KeymapManager::load()
    {
        initDefaults();
        std::ifstream f(settings_paths::getKeymapsFilePath());
        if (!f.is_open())
            return;

        std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        size_t pos = 0;
        while (pos < src.size())
        {
            size_t q1 = src.find('"', pos);
            if (q1 == std::string::npos)
                break;
            size_t q2 = src.find('"', q1 + 1);
            if (q2 == std::string::npos)
                break;
            std::string key = src.substr(q1 + 1, q2 - q1 - 1);
            size_t colon = src.find(':', q2 + 1);
            if (colon == std::string::npos)
                break;
            size_t vq1 = src.find('"', colon + 1);
            if (vq1 == std::string::npos)
                break;
            size_t vq2 = src.find('"', vq1 + 1);
            if (vq2 == std::string::npos)
                break;
            std::string val = src.substr(vq1 + 1, vq2 - vq1 - 1);
            pos = vq2 + 1;

            KeyChord parsed;
            if (parseChord(val, parsed))
            {
                for (auto &b : bindings_)
                {
                    if (b.id == key)
                    {
                        b.chord = parsed;
                        break;
                    }
                }
            }
        }
    }

    bool KeymapManager::save() const
    {
        if (!settings_paths::ensureUserDirs())
            return false;
        std::ofstream f(settings_paths::getKeymapsFilePath());
        if (!f.is_open())
            return false;
        f << "{\n";
        for (size_t i = 0; i < bindings_.size(); ++i)
        {
            f << "  \"" << bindings_[i].id << "\": \"" << formatChord(bindings_[i].chord) << "\"";
            if (i + 1 < bindings_.size())
                f << ",";
            f << "\n";
        }
        f << "}\n";
        return f.good();
    }

    void KeymapManager::resetToDefaults()
    {
        for (auto &b : bindings_)
            b.chord = b.defaultChord;
        save();
    }

    bool KeymapManager::matches(KeyAction action, const SDL_KeyboardEvent &ev) const
    {
        size_t idx = static_cast<size_t>(action);
        if (idx >= bindings_.size())
            return false;
        const auto &b = bindings_[idx];
        // Allow Shift+= (i.e. Ctrl++) for ZoomIn when default/bound key is '='
        bool allowShift = (action == KeyAction::ZoomIn && b.chord.key == SDLK_EQUALS);
        if (b.chord.matches(ev, allowShift))
            return true;
        if (b.altChord.valid() && b.altChord.matches(ev, false))
            return true;
        return false;
    }

    bool KeymapManager::setBinding(KeyAction action, KeyChord chord)
    {
        size_t idx = static_cast<size_t>(action);
        if (idx >= bindings_.size() || !chord.valid())
            return false;
        bindings_[idx].chord = chord;
        return save();
    }

    std::string KeymapManager::formatForAction(KeyAction action) const
    {
        size_t idx = static_cast<size_t>(action);
        if (idx >= bindings_.size())
            return "";
        return formatChord(bindings_[idx].chord);
    }

    std::vector<std::pair<std::string, std::string>> KeymapManager::getHelpEntries() const
    {
        std::vector<std::pair<std::string, std::string>> out;
        std::string lastCat;
        for (const auto &b : bindings_)
        {
            if (b.category != lastCat)
            {
                if (!lastCat.empty())
                    out.push_back({"", ""});
                out.push_back({"-- " + b.category + " --", ""});
                lastCat = b.category;
            }
            out.push_back({formatChord(b.chord), b.label});
        }
        return out;
    }

    std::string KeymapManager::keyName(SDL_Keycode key)
    {
        switch (key)
        {
        case SDLK_SPACE: return "Space";
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return "Enter";
        case SDLK_TAB: return "Tab";
        case SDLK_ESCAPE: return "Esc";
        case SDLK_BACKSPACE: return "Backspace";
        case SDLK_DELETE: return "Delete";
        case SDLK_GRAVE: return "`";
        case SDLK_COMMA: return ",";
        case SDLK_PERIOD: return ".";
        case SDLK_SLASH: return "/";
        case SDLK_SEMICOLON: return ";";
        case SDLK_EQUALS:
        case SDLK_PLUS:
        case SDLK_KP_PLUS: return "+";
        case SDLK_MINUS:
        case SDLK_KP_MINUS: return "-";
        case SDLK_LEFTBRACKET: return "[";
        case SDLK_RIGHTBRACKET: return "]";
        case SDLK_PAGEUP: return "PageUp";
        case SDLK_PAGEDOWN: return "PageDown";
        case SDLK_HOME: return "Home";
        case SDLK_END: return "End";
        case SDLK_UP: return "Up";
        case SDLK_DOWN: return "Down";
        case SDLK_LEFT: return "Left";
        case SDLK_RIGHT: return "Right";
        case SDLK_F1: return "F1";
        case SDLK_F2: return "F2";
        case SDLK_F3: return "F3";
        case SDLK_F4: return "F4";
        case SDLK_F5: return "F5";
        case SDLK_F6: return "F6";
        case SDLK_F7: return "F7";
        case SDLK_F8: return "F8";
        case SDLK_F9: return "F9";
        case SDLK_F10: return "F10";
        case SDLK_F11: return "F11";
        case SDLK_F12: return "F12";
        default: break;
        }
        if (key >= SDLK_A && key <= SDLK_Z)
            return std::string(1, static_cast<char>('A' + (key - SDLK_A)));
        if (key >= SDLK_0 && key <= SDLK_9)
            return std::string(1, static_cast<char>('0' + (key - SDLK_0)));
        const char *sdlName = SDL_GetKeyName(key);
        return (sdlName && *sdlName) ? std::string(sdlName) : "Unknown";
    }

    SDL_Keycode KeymapManager::keyFromName(const std::string &raw)
    {
        std::string s = toLowerCopy(trimWs(raw));
        if (s == "space") return SDLK_SPACE;
        if (s == "enter" || s == "return") return SDLK_RETURN;
        if (s == "tab") return SDLK_TAB;
        if (s == "esc" || s == "escape") return SDLK_ESCAPE;
        if (s == "backspace") return SDLK_BACKSPACE;
        if (s == "delete" || s == "del") return SDLK_DELETE;
        if (s == "`" || s == "grave") return SDLK_GRAVE;
        if (s == ",") return SDLK_COMMA;
        if (s == ".") return SDLK_PERIOD;
        if (s == "/") return SDLK_SLASH;
        if (s == ";") return SDLK_SEMICOLON;
        if (s == "+" || s == "=") return SDLK_EQUALS;
        if (s == "-") return SDLK_MINUS;
        if (s == "[") return SDLK_LEFTBRACKET;
        if (s == "]") return SDLK_RIGHTBRACKET;
        if (s == "pageup") return SDLK_PAGEUP;
        if (s == "pagedown") return SDLK_PAGEDOWN;
        if (s == "home") return SDLK_HOME;
        if (s == "end") return SDLK_END;
        if (s == "up") return SDLK_UP;
        if (s == "down") return SDLK_DOWN;
        if (s == "left") return SDLK_LEFT;
        if (s == "right") return SDLK_RIGHT;
        if (s == "f1") return SDLK_F1;
        if (s == "f2") return SDLK_F2;
        if (s == "f3") return SDLK_F3;
        if (s == "f4") return SDLK_F4;
        if (s == "f5") return SDLK_F5;
        if (s == "f6") return SDLK_F6;
        if (s == "f7") return SDLK_F7;
        if (s == "f8") return SDLK_F8;
        if (s == "f9") return SDLK_F9;
        if (s == "f10") return SDLK_F10;
        if (s == "f11") return SDLK_F11;
        if (s == "f12") return SDLK_F12;
        if (s.size() == 1 && s[0] >= 'a' && s[0] <= 'z')
            return static_cast<SDL_Keycode>(SDLK_A + (s[0] - 'a'));
        if (s.size() == 1 && s[0] >= '0' && s[0] <= '9')
            return static_cast<SDL_Keycode>(SDLK_0 + (s[0] - '0'));
        return SDL_GetKeyFromName(raw.c_str());
    }

    std::string KeymapManager::formatChord(const KeyChord &c)
    {
        if (!c.valid())
            return "Unbound";
        std::string out;
        if (c.ctrl)
            out += "Ctrl+";
        if (c.alt)
            out += "Alt+";
        if (c.shift)
            out += "Shift+";
        out += keyName(c.key);
        return out;
    }

    bool KeymapManager::parseChord(const std::string &str, KeyChord &out)
    {
        KeyChord c{};
        std::string rem = trimWs(str);
        if (rem.empty())
            return false;

        std::vector<std::string> parts;
        size_t start = 0;
        while (start < rem.size())
        {
            size_t plus = rem.find('+', start);
            if (plus == std::string::npos)
            {
                parts.push_back(rem.substr(start));
                break;
            }
            if (plus == start)
            {
                // literal '+' key at end (e.g., "Ctrl++")
                parts.push_back("+");
                start = plus + 1;
                continue;
            }
            parts.push_back(rem.substr(start, plus - start));
            start = plus + 1;
        }
        if (parts.empty())
            return false;

        for (size_t i = 0; i + 1 < parts.size(); ++i)
        {
            std::string m = toLowerCopy(trimWs(parts[i]));
            if (m == "ctrl" || m == "control")
                c.ctrl = true;
            else if (m == "shift")
                c.shift = true;
            else if (m == "alt")
                c.alt = true;
        }
        c.key = keyFromName(parts.back());
        if (c.key == SDLK_UNKNOWN)
            return false;
        out = c;
        return true;
    }
} // namespace xterm
