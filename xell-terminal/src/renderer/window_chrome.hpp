#pragma once

// =============================================================================
// window_chrome.hpp — Borderless window hit-testing, controls & top title bar
// =============================================================================

#include <functional>
#include <string>
#include <vector>
#include <SDL2/SDL.h>
#include "ui_renderer.hpp"
#include "../theme/theme.hpp"

namespace xterm
{

    class WindowChrome
    {
    public:
        void attach(SDL_Window *window);
        void setTitleBarHeight(int h) { titleBarHeight_ = h; }
        int titleBarHeight() const { return titleBarHeight_; }

        void setCloseCallback(std::function<void()> cb) { onClose_ = std::move(cb); }
        void setInteractiveRects(std::vector<PixelRect> rects) { interactiveRects_ = std::move(rects); }

        void minimize();
        void toggleMaximize();
        void requestClose();

        /// Handle SDL events; returns true if consumed by window chrome.
        bool handleEvent(const SDL_Event &ev);

        void render(UIRenderer &ui, int winW, const std::string &title, const UITheme &theme);

    private:
        SDL_Window *window_ = nullptr;
        int titleBarHeight_ = 36;
        int hoverButton_ = 0; // 0=none, 1=close, 2=min, 3=max

        PixelRect closeRect_{};
        PixelRect minRect_{};
        PixelRect maxRect_{};
        std::vector<PixelRect> interactiveRects_;
        std::function<void()> onClose_;

        void updateButtonRects();
        static SDL_HitTestResult SDLCALL hitTestCallback(SDL_Window *win, const SDL_Point *pt, void *data);
    };

} // namespace xterm
