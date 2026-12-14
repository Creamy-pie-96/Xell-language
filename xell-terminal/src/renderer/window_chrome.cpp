#include "window_chrome.hpp"

#include <algorithm>

namespace xterm
{

    void WindowChrome::attach(SDL_Window *window)
    {
        window_ = window;
        if (!window_)
            return;

        SDL_SetWindowMinimumSize(window_, 800, 500);
        SDL_SetWindowHitTest(window_, hitTestCallback, this);
        updateButtonRects();
    }

    void WindowChrome::updateButtonRects()
    {
        // Traffic light hitboxes (14x14 centered vertically in 36px bar)
        const int cy = titleBarHeight_ / 2;
        const int r = 9;
        closeRect_ = {20 - r, cy - r, r * 2, r * 2};
        minRect_ = {42 - r, cy - r, r * 2, r * 2};
        maxRect_ = {64 - r, cy - r, r * 2, r * 2};
    }

    void WindowChrome::minimize()
    {
        if (window_)
            SDL_MinimizeWindow(window_);
    }

    void WindowChrome::toggleMaximize()
    {
        if (!window_)
            return;
        SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
        if (flags & SDL_WINDOW_MAXIMIZED)
            SDL_RestoreWindow(window_);
        else
            SDL_MaximizeWindow(window_);
    }

    void WindowChrome::requestClose()
    {
        if (onClose_)
        {
            onClose_();
            return;
        }
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    }

    bool WindowChrome::handleEvent(const SDL_Event &ev)
    {
        if (ev.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
        {
            if (hoverButton_ != 0)
            {
                hoverButton_ = 0;
                return true;
            }
            return false;
        }

        if (ev.type == SDL_EVENT_MOUSE_MOTION)
        {
            int x = static_cast<int>(ev.motion.x);
            int y = static_cast<int>(ev.motion.y);
            int nextHover = 0;
            if (closeRect_.contains(x, y))
                nextHover = 1;
            else if (minRect_.contains(x, y))
                nextHover = 2;
            else if (maxRect_.contains(x, y))
                nextHover = 3;
            bool changed = (nextHover != hoverButton_);
            hoverButton_ = nextHover;
            return changed;
        }

        if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT)
        {
            int x = static_cast<int>(ev.button.x);
            int y = static_cast<int>(ev.button.y);

            if (closeRect_.contains(x, y))
            {
                requestClose();
                return true;
            }
            if (minRect_.contains(x, y))
            {
                minimize();
                return true;
            }
            if (maxRect_.contains(x, y))
            {
                toggleMaximize();
                return true;
            }

            if (y < titleBarHeight_)
            {
                for (const auto &r : interactiveRects_)
                {
                    if (r.contains(x, y))
                        return false;
                }
                if (ev.button.clicks == 2)
                {
                    toggleMaximize();
                    return true;
                }
            }
        }

        return false;
    }

    void WindowChrome::render(UIRenderer &ui, int winW, const std::string &title, const UITheme &theme)
    {
        updateButtonRects();
        const int h = titleBarHeight_;

        ui.fillSurface({0, 0, winW, h}, theme.surfaces.titleBarBg);
        ui.drawHairlineH(0, h - 1, winW, theme.surfaces.borderSubtle);

        // Frosted theme-colored window controls (2x supersampled SDF circles, individual hover, context-aware maximize/restore)
        const float cy = static_cast<float>(h) * 0.5f;
        const bool maximized = window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED);

        auto drawWindowControl = [&](float cx, Color base, int id)
        {
            const bool isHovered = (hoverButton_ == id);
            const float radius = isHovered ? 7.6f : 6.8f;

            // Frosted glass layers using the button's own theme color
            Color haloCol = base.withAlpha(static_cast<uint8_t>(isHovered ? 56 : 34));
            Color bodyCol = isHovered ? Color::lerp(base, Color{255, 255, 255, base.a}, 0.18f).withAlpha(205)
                                      : base.withAlpha(145);
            Color frostRim = Color::lerp(base, Color{255, 255, 255, 255}, 0.48f)
                                 .withAlpha(static_cast<uint8_t>(isHovered ? 95 : 65));

            ui.fillCircle(cx, cy, radius + 1.8f, haloCol);
            ui.fillCircle(cx, cy, radius, bodyCol);
            ui.fillCircle(cx - 0.8f, cy - 0.8f, radius * 0.62f, frostRim);

            if (isHovered)
            {
                const Color symCol{22, 26, 34, 235};
                if (id == 1) // Close: crisp X
                {
                    ui.drawLineThick(cx - 2.8f, cy - 2.8f, cx + 2.8f, cy + 2.8f, 1.5f, symCol);
                    ui.drawLineThick(cx + 2.8f, cy - 2.8f, cx - 2.8f, cy + 2.8f, 1.5f, symCol);
                }
                else if (id == 2) // Minimize: crisp horizontal bar
                {
                    ui.drawLineThick(cx - 3.3f, cy, cx + 3.3f, cy, 1.6f, symCol);
                }
                else if (id == 3) // Maximize / Restore: crisp square / overlapping squares
                {
                    if (!maximized)
                    {
                        // Maximize: crisp hollow square
                        const float r = 3.2f;
                        ui.drawLineThick(cx - r, cy - r, cx + r, cy - r, 1.5f, symCol);
                        ui.drawLineThick(cx + r, cy - r, cx + r, cy + r, 1.5f, symCol);
                        ui.drawLineThick(cx + r, cy + r, cx - r, cy + r, 1.5f, symCol);
                        ui.drawLineThick(cx - r, cy + r, cx - r, cy - r, 1.5f, symCol);
                    }
                    else
                    {
                        // Restore: two overlapping squares
                        // Front square (bottom-left)
                        ui.drawLineThick(cx - 3.4f, cy - 1.4f, cx + 1.4f, cy - 1.4f, 1.6f, symCol);
                        ui.drawLineThick(cx + 1.4f, cy - 1.4f, cx + 1.4f, cy + 3.4f, 1.6f, symCol);
                        ui.drawLineThick(cx + 1.4f, cy + 3.4f, cx - 3.4f, cy + 3.4f, 1.6f, symCol);
                        ui.drawLineThick(cx - 3.4f, cy + 3.4f, cx - 3.4f, cy - 1.4f, 1.6f, symCol);
                        // Back square (top-right, behind front square)
                        ui.drawLineThick(cx - 1.4f, cy - 1.4f, cx - 1.4f, cy - 3.4f, 1.6f, symCol);
                        ui.drawLineThick(cx - 1.4f, cy - 3.4f, cx + 3.4f, cy - 3.4f, 1.6f, symCol);
                        ui.drawLineThick(cx + 3.4f, cy - 3.4f, cx + 3.4f, cy + 1.4f, 1.6f, symCol);
                        ui.drawLineThick(cx + 3.4f, cy + 1.4f, cx + 1.4f, cy + 1.4f, 1.6f, symCol);
                    }
                }
            }
        };

        drawWindowControl(20.0f, theme.controls.windowClose, 1);
        drawWindowControl(42.0f, theme.controls.windowMinimize, 2);
        drawWindowControl(64.0f, theme.controls.windowMaximize, 3);

        // Centered window title
        if (!title.empty())
        {
            int maxTitleW = std::max(80, winW - 220);
            auto [tw, th] = ui.measureText(title, UIFontRole::UISemiBold);
            int drawW = std::min(tw, maxTitleW);
            int tx = (winW - drawW) / 2;
            int ty = (h - th) / 2;
            ui.drawText(tx, ty, title, UIFontRole::UISemiBold, theme.text.secondary, maxTitleW);
        }
    }

    SDL_HitTestResult SDLCALL WindowChrome::hitTestCallback(SDL_Window *win, const SDL_Point *pt, void *data)
    {
        auto *self = static_cast<WindowChrome *>(data);
        if (!self || !win || !pt)
            return SDL_HITTEST_NORMAL;

        int w = 0, h = 0;
        SDL_GetWindowSize(win, &w, &h);
        const bool maximized = (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) != 0;

        if (!maximized)
        {
            constexpr int edge = 6;
            constexpr int corner = 12;

            const bool left = pt->x < edge;
            const bool right = pt->x >= w - edge;
            const bool top = pt->y < edge;
            const bool bottom = pt->y >= h - edge;

            if (pt->y < corner && pt->x < corner)
                return SDL_HITTEST_RESIZE_TOPLEFT;
            if (pt->y < corner && pt->x >= w - corner)
                return SDL_HITTEST_RESIZE_TOPRIGHT;
            if (pt->y >= h - corner && pt->x < corner)
                return SDL_HITTEST_RESIZE_BOTTOMLEFT;
            if (pt->y >= h - corner && pt->x >= w - corner)
                return SDL_HITTEST_RESIZE_BOTTOMRIGHT;

            if (top)
                return SDL_HITTEST_RESIZE_TOP;
            if (bottom)
                return SDL_HITTEST_RESIZE_BOTTOM;
            if (left)
                return SDL_HITTEST_RESIZE_LEFT;
            if (right)
                return SDL_HITTEST_RESIZE_RIGHT;
        }

        if (pt->y < self->titleBarHeight_)
        {
            if (self->closeRect_.contains(pt->x, pt->y) ||
                self->minRect_.contains(pt->x, pt->y) ||
                self->maxRect_.contains(pt->x, pt->y))
            {
                return SDL_HITTEST_NORMAL;
            }
            for (const auto &r : self->interactiveRects_)
            {
                if (r.contains(pt->x, pt->y))
                    return SDL_HITTEST_NORMAL;
            }
            return SDL_HITTEST_DRAGGABLE;
        }

        return SDL_HITTEST_NORMAL;
    }

} // namespace xterm
