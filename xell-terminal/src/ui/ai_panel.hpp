#pragma once

#include <SDL3/SDL.h>
#include <functional>
#include <string>
#include <vector>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"
#include "markdown_view.hpp"

namespace xterm
{
    struct AIMessage
    {
        bool isUser = false;
        std::string text;
        bool streaming = false;
    };

    // Interactive Phase 5 AI Assistant Panel rendered into IDEShell's aiPanel rect.
    class AIPanel
    {
    public:
        using StreamEmitFn = std::function<void(const std::string &chunk, bool done)>;
        using SendPromptFn = std::function<void(const std::string &prompt, StreamEmitFn emit)>;

        AIPanel();

        void setOnSendPrompt(SendPromptFn cb) { onSendPrompt_ = std::move(cb); }
        void clearChat();
        void addFileContext(const std::string &filePath, const std::string &displayName = "");

        bool isComposerFocused() const { return composerFocused_; }
        const PixelRect &composerRect() const { return composerRect_; }
        void focusComposer() { composerFocused_ = true; caretResetMs_ = SDL_GetTicks(); }
        void unfocus() { composerFocused_ = false; }
        bool isDraggingScrollbar() const { return draggingScrollbar_; }

        bool wantsIBeamCursor(int mx, int my) const;
        bool wantsPointerCursor(int mx, int my) const;
        void clearHover();

        bool handleEvent(const SDL_Event &ev, const PixelRect &bounds);
        void render(UIRenderer &ui, const PixelRect &bounds, const UITheme &theme);

    private:
        std::vector<AIMessage> messages_;
        SendPromptFn onSendPrompt_;

        // Scrollable chat state
        int scrollY_ = 0;
        int maxScrollY_ = 0;
        bool stickToBottom_ = true;
        bool draggingScrollbar_ = false;
        bool scrollbarHovered_ = false;
        PixelRect vScrollRect_{};

        // Multiline composer state
        std::string draft_;
        size_t caretPos_ = 0;
        bool composerFocused_ = false;
        Uint64 caretResetMs_ = 0;

        // Interactive hit rects (window coordinates, updated during render)
        PixelRect bounds_{};
        PixelRect feedRect_{};
        PixelRect composerRect_{};
        PixelRect sendBtnRect_{};
        PixelRect clearBtnRect_{};
        std::vector<MarkdownCopyHit> copyHits_;
        int copiedBlockIdx_ = -1;
        Uint64 copiedUntilMs_ = 0;
        int hoverX_ = -1;
        int hoverY_ = -1;

        void submitPrompt();
        void appendAssistantStub(const std::string &prompt);
        int computeComposerHeight(UIRenderer &ui, int availW) const;
        std::vector<std::string> wrapComposerLines(UIRenderer &ui, int textW,
                                                   std::vector<size_t> *lineStartsOut = nullptr) const;
    };
} // namespace xterm
