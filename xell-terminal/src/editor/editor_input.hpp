#pragma once

// =============================================================================
// editor_input.hpp — Keyboard handler for the Xell Editor View
// =============================================================================
// Translates SDL keyboard events into EditorView commands.
// Works alongside the terminal's key translation (ui/terminal_input) — when the editor mode is
// active, key events are routed here instead of to the PTY.
// =============================================================================

#include <SDL3/SDL.h>
#include <string>
#include <functional>
#include "editor_view.hpp"
#include "../settings/keymap_manager.hpp"

namespace xterm
{

    // ─── Command types the editor input handler can produce ──────────────

    enum class EditorAction
    {
        NONE,            // not handled — pass to default handler
        HANDLED,         // handled, no further action
        SAVE,            // Ctrl+S
        SAVE_AS,         // Ctrl+Shift+S
        OPEN_FILE,       // Ctrl+O
        CLOSE_TAB,       // Ctrl+W
        FIND,            // Ctrl+F
        FIND_REPLACE,    // Ctrl+H
        GOTO_LINE,       // Ctrl+G
        COMMAND_PALETTE, // Ctrl+Shift+P
        TOGGLE_TERMINAL, // Ctrl+`
        NEW_FILE,        // Ctrl+N
        QUIT_EDITOR,     // Ctrl+Q — Quit application
        COPY,            // Ctrl+C (no selection → line copy)
        CUT,             // Ctrl+X
        PASTE,           // Ctrl+V
    };

    // ─── Editor Input Handler ────────────────────────────────────────────

    class EditorInput
    {
    public:
        explicit EditorInput(EditorView &view) : view_(view) {}

        // Handle an SDL_EVENT_KEY_DOWN event. Returns the action.
        EditorAction handleKeyDown(const SDL_Event &event)
        {
            const auto &key = event.key;
            bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
            bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;
            bool alt = (key.mod & SDL_KMOD_ALT) != 0;
            (void)alt; // reserved for future

            // ── KeymapManager-driven shortcuts ───────────────────────
            {
                auto &km = KeymapManager::instance();
                if (km.matches(KeyAction::SaveAs, key))
                    return EditorAction::SAVE_AS;
                if (km.matches(KeyAction::Save, key))
                    return EditorAction::SAVE;
                if (km.matches(KeyAction::OpenFile, key))
                    return EditorAction::OPEN_FILE;
                if (km.matches(KeyAction::CloseTab, key))
                    return EditorAction::CLOSE_TAB;
                if (km.matches(KeyAction::NewFile, key))
                    return EditorAction::NEW_FILE;
                if (km.matches(KeyAction::Quit, key))
                    return EditorAction::QUIT_EDITOR;
                if (km.matches(KeyAction::Find, key))
                    return EditorAction::FIND;
                if (km.matches(KeyAction::FindReplace, key))
                    return EditorAction::FIND_REPLACE;
                if (km.matches(KeyAction::GotoLine, key))
                    return EditorAction::GOTO_LINE;
                if (km.matches(KeyAction::CommandPalette, key))
                    return EditorAction::COMMAND_PALETTE;
                if (km.matches(KeyAction::ToggleBottomPanel, key))
                    return EditorAction::TOGGLE_TERMINAL;
                if (km.matches(KeyAction::Copy, key))
                    return EditorAction::COPY;
                if (km.matches(KeyAction::Cut, key))
                    return EditorAction::CUT;
                if (km.matches(KeyAction::Paste, key))
                    return EditorAction::PASTE;
                if (km.matches(KeyAction::Redo, key))
                {
                    view_.redo();
                    return EditorAction::HANDLED;
                }
                if (km.matches(KeyAction::Undo, key))
                {
                    view_.undo();
                    return EditorAction::HANDLED;
                }
                if (km.matches(KeyAction::SelectAll, key))
                {
                    view_.selectAll();
                    return EditorAction::HANDLED;
                }
                if (km.matches(KeyAction::DuplicateLine, key))
                {
                    view_.duplicateLine();
                    return EditorAction::HANDLED;
                }
                if (km.matches(KeyAction::DeleteLine, key))
                {
                    view_.deleteLine();
                    return EditorAction::HANDLED;
                }
                if (km.matches(KeyAction::Indent, key))
                {
                    view_.indent();
                    return EditorAction::HANDLED;
                }
                if (km.matches(KeyAction::Outdent, key))
                {
                    view_.outdent();
                    return EditorAction::HANDLED;
                }
            }

            // ── Ctrl+navigation combos ───────────────────────────────
            if (ctrl)
            {
                switch (key.key)
                {
                case SDLK_LEFT:
                    view_.moveCursorWordLeft(shift);
                    return EditorAction::HANDLED;

                case SDLK_RIGHT:
                    view_.moveCursorWordRight(shift);
                    return EditorAction::HANDLED;

                case SDLK_UP:
                    // Ctrl+Up: scroll up without moving cursor
                    view_.scrollBy(-1);
                    return EditorAction::HANDLED;

                case SDLK_DOWN:
                    // Ctrl+Down: scroll down without moving cursor
                    view_.scrollBy(1);
                    return EditorAction::HANDLED;

                case SDLK_HOME:
                    view_.moveCursorToStart(shift);
                    return EditorAction::HANDLED;

                case SDLK_END:
                    view_.moveCursorToEnd(shift);
                    return EditorAction::HANDLED;

                default:
                    break;
                }
                return EditorAction::NONE; // unhandled ctrl combo
            }

            // ── Plain / Shift+key ────────────────────────────────────
            switch (key.key)
            {
            case SDLK_UP:
                view_.moveCursorUp(shift);
                return EditorAction::HANDLED;

            case SDLK_DOWN:
                view_.moveCursorDown(shift);
                return EditorAction::HANDLED;

            case SDLK_LEFT:
                view_.moveCursorLeft(shift);
                return EditorAction::HANDLED;

            case SDLK_RIGHT:
                view_.moveCursorRight(shift);
                return EditorAction::HANDLED;

            case SDLK_HOME:
                view_.moveCursorHome(shift);
                return EditorAction::HANDLED;

            case SDLK_END:
                view_.moveCursorEnd(shift);
                return EditorAction::HANDLED;

            case SDLK_PAGEUP:
                view_.pageUp(shift);
                return EditorAction::HANDLED;

            case SDLK_PAGEDOWN:
                view_.pageDown(shift);
                return EditorAction::HANDLED;

            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                view_.insertNewline();
                return EditorAction::HANDLED;

            case SDLK_BACKSPACE:
                view_.backspace();
                return EditorAction::HANDLED;

            case SDLK_DELETE:
                view_.deleteForward();
                return EditorAction::HANDLED;

            case SDLK_TAB:
                if (shift)
                    view_.outdent();
                else
                    view_.indent();
                return EditorAction::HANDLED;

            case SDLK_ESCAPE:
                // Clear selection, or if none, could trigger other action
                if (view_.selection().active)
                {
                    view_.clearSelection();
                    return EditorAction::HANDLED;
                }
                return EditorAction::NONE; // let parent decide

            default:
                break;
            }

            return EditorAction::NONE;
        }

        // Handle an SDL_TEXTINPUT event (regular character typing)
        EditorAction handleTextInput(const SDL_Event &event)
        {
            std::string text = event.text.text;
            if (!text.empty())
            {
                // Insert each character (handles multi-byte UTF-8 as text)
                view_.insertText(text);
                return EditorAction::HANDLED;
            }
            return EditorAction::NONE;
        }

        // Handle mouse scroll in editor area
        EditorAction handleMouseWheel(int scrollY)
        {
            view_.scrollBySmooth(-scrollY * 2.0f);
            return EditorAction::HANDLED;
        }

        // Handle mouse click in editor area (screenRow/screenCol relative to editor rect)
        EditorAction handleMouseClick(int screenRow, int screenCol, bool shift)
        {
            auto pos = view_.screenToBuffer(screenRow, screenCol);
            if (shift)
            {
                // Extend selection
                if (!view_.selection().active)
                {
                    view_.selection().active = true;
                    view_.selection().anchor = view_.cursor();
                }
                view_.setCursor(pos);
                view_.selection().cursor = pos;
            }
            else
            {
                view_.clearSelection();
                view_.setCursor(pos);
            }
            return EditorAction::HANDLED;
        }

        // Handle mouse drag (extending selection)
        EditorAction handleMouseDrag(int screenRow, int screenCol)
        {
            int textH = std::max(1, view_.codeTextHeight());
            int gutterW = view_.gutterWidth();
            int codeW = std::max(1, view_.codeAreaWidth());
            int clampedRow = std::clamp(screenRow, -1, textH);
            int clampedCol = std::clamp(screenCol, gutterW - 1, gutterW + codeW);
            auto pos = view_.screenToBuffer(clampedRow, clampedCol);
            if (!view_.selection().active)
            {
                view_.selection().active = true;
                view_.selection().anchor = view_.cursor();
            }
            view_.setCursor(pos);
            view_.selection().cursor = pos;
            return EditorAction::HANDLED;
        }

        // Settings
        void setScrollSpeed(int speed) { scrollSpeed_ = speed; }

    private:
        EditorView &view_;
        int scrollSpeed_ = 3;
    };

} // namespace xterm
