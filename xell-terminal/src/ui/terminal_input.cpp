// =============================================================================
// ui/terminal_input.cpp
// =============================================================================

#include "terminal_input.hpp"
#include "../settings/keymap_manager.hpp"

namespace xterm
{

    namespace
    {
        // Left Alt acts as Meta. Right Alt is left alone because on many
        // keyboard layouts it is AltGr and types characters like '@' or '€'.
        bool metaHeld(SDL_Keymod m) { return (m & SDL_KMOD_LALT) != 0; }
        bool ctrlHeld(SDL_Keymod m) { return (m & SDL_KMOD_CTRL) != 0 && (m & SDL_KMOD_RALT) == 0; }
    } // namespace

    uint8_t toTermMods(SDL_Keymod mod)
    {
        uint8_t m = 0;
        if (mod & SDL_KMOD_SHIFT)
            m |= term::mods::Shift;
        if (metaHeld(mod))
            m |= term::mods::Alt;
        if (ctrlHeld(mod))
            m |= term::mods::Ctrl;
        if (mod & SDL_KMOD_GUI)
            m |= term::mods::Super;
        return m;
    }

    bool terminalTextSuppressed(SDL_Keymod mod)
    {
        return metaHeld(mod) || ctrlHeld(mod);
    }

    TerminalKeyResult translateTerminalKey(const SDL_KeyboardEvent &key, bool hasSelection)
    {
        const SDL_Keycode sym = key.key;
        const SDL_Keymod mod = key.mod;
        const bool ctrl = ctrlHeld(mod);
        const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
        auto &km = KeymapManager::instance();

        // ---- Terminal-UI shortcuts (never sent to the program) ----
        if ((ctrl && shift && sym == SDLK_C) || (hasSelection && km.matches(KeyAction::Copy, key)))
            return {InputAction::COPY, {}};
        if ((ctrl && shift && sym == SDLK_V) || km.matches(KeyAction::Paste, key) || (shift && sym == SDLK_INSERT))
            return {InputAction::PASTE, {}};
        if (ctrl && shift && sym == SDLK_A)
            return {InputAction::SELECT_ALL, {}};
        if (km.matches(KeyAction::ZoomIn, key))
            return {InputAction::ZOOM_IN, {}};
        if (km.matches(KeyAction::ZoomOut, key))
            return {InputAction::ZOOM_OUT, {}};
        if (km.matches(KeyAction::ZoomReset, key))
            return {InputAction::ZOOM_RESET, {}};
        if (shift && !ctrl)
        {
            if (sym == SDLK_PAGEUP)
                return {InputAction::SCROLL_PAGE_UP, {}};
            if (sym == SDLK_PAGEDOWN)
                return {InputAction::SCROLL_PAGE_DOWN, {}};
        }
        if (ctrl && shift && sym == SDLK_HOME)
            return {InputAction::SCROLL_TOP, {}};
        if (ctrl && shift && sym == SDLK_END)
            return {InputAction::SCROLL_BOTTOM, {}};

        // ---- Program input ----
        term::KeyEvent ev;
        ev.modifiers = toTermMods(mod);
        switch (sym)
        {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: ev.key = term::Key::Enter; break;
        case SDLK_TAB: ev.key = term::Key::Tab; break;
        case SDLK_BACKSPACE: ev.key = term::Key::Backspace; break;
        case SDLK_ESCAPE: ev.key = term::Key::Escape; break;
        case SDLK_UP: ev.key = term::Key::Up; break;
        case SDLK_DOWN: ev.key = term::Key::Down; break;
        case SDLK_LEFT: ev.key = term::Key::Left; break;
        case SDLK_RIGHT: ev.key = term::Key::Right; break;
        case SDLK_HOME: ev.key = term::Key::Home; break;
        case SDLK_END: ev.key = term::Key::End; break;
        case SDLK_PAGEUP: ev.key = term::Key::PageUp; break;
        case SDLK_PAGEDOWN: ev.key = term::Key::PageDown; break;
        case SDLK_INSERT: ev.key = term::Key::Insert; break;
        case SDLK_DELETE: ev.key = term::Key::Delete; break;
        case SDLK_F1: ev.key = term::Key::F1; break;
        case SDLK_F2: ev.key = term::Key::F2; break;
        case SDLK_F3: ev.key = term::Key::F3; break;
        case SDLK_F4: ev.key = term::Key::F4; break;
        case SDLK_F5: ev.key = term::Key::F5; break;
        case SDLK_F6: ev.key = term::Key::F6; break;
        case SDLK_F7: ev.key = term::Key::F7; break;
        case SDLK_F8: ev.key = term::Key::F8; break;
        case SDLK_F9: ev.key = term::Key::F9; break;
        case SDLK_F10: ev.key = term::Key::F10; break;
        case SDLK_F11: ev.key = term::Key::F11; break;
        case SDLK_F12: ev.key = term::Key::F12; break;
        default:
            // Printable keys go through TEXT_INPUT, except Ctrl/Meta combos.
            if (sym >= 0x20 && sym < 0x7F && (ev.modifiers & (term::mods::Ctrl | term::mods::Alt)))
            {
                ev.key = term::Key::Char;
                ev.ch = static_cast<char32_t>(sym);
                break;
            }
            return {};
        }
        return {InputAction::SEND_TO_PTY, ev};
    }

} // namespace xterm
