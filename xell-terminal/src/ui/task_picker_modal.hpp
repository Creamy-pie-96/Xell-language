#pragma once

// =============================================================================
// task_picker_modal.hpp — Floating glassmorphic Run With / Task Picker modal
// =============================================================================

#include <SDL3/SDL.h>
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"

namespace xterm
{
    struct TaskPickerItem
    {
        std::string label;
        std::string detail;
        std::string badge;
        std::function<void()> onSelect;
    };

    class TaskPickerModal
    {
    public:
        void open(const std::string &title, std::vector<TaskPickerItem> items)
        {
            title_ = title;
            items_ = std::move(items);
            selected_ = 0;
            hovered_ = -1;
            open_ = true;
        }

        void close()
        {
            open_ = false;
            items_.clear();
            lastRect_ = {};
        }

        bool isOpen() const { return open_; }

        bool isPointInInteractive(int x, int y) const
        {
            if (!open_ || lastRect_.empty())
                return false;
            for (const auto &r : itemRects_)
            {
                if (r.contains(x, y))
                    return true;
            }
            return false;
        }

        void handleEvent(const SDL_Event &ev)
        {
            if (!open_)
                return;

            if (ev.type == SDL_EVENT_KEY_DOWN)
            {
                SDL_Keycode k = ev.key.key;
                if (k == SDLK_ESCAPE)
                {
                    close();
                }
                else if (k == SDLK_UP && !items_.empty())
                {
                    selected_ = (selected_ - 1 + static_cast<int>(items_.size())) % static_cast<int>(items_.size());
                }
                else if (k == SDLK_DOWN && !items_.empty())
                {
                    selected_ = (selected_ + 1) % static_cast<int>(items_.size());
                }
                else if (k == SDLK_RETURN || k == SDLK_KP_ENTER)
                {
                    triggerSelected();
                }
            }
            else if (ev.type == SDL_EVENT_MOUSE_MOTION)
            {
                int mx = static_cast<int>(ev.motion.x);
                int my = static_cast<int>(ev.motion.y);
                hovered_ = -1;
                for (size_t i = 0; i < itemRects_.size(); ++i)
                {
                    if (itemRects_[i].contains(mx, my))
                    {
                        hovered_ = static_cast<int>(i);
                        selected_ = hovered_;
                        break;
                    }
                }
            }
            else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT)
            {
                int mx = static_cast<int>(ev.button.x);
                int my = static_cast<int>(ev.button.y);
                if (!lastRect_.empty() && !lastRect_.contains(mx, my))
                {
                    close();
                    return;
                }
                for (size_t i = 0; i < itemRects_.size(); ++i)
                {
                    if (itemRects_[i].contains(mx, my))
                    {
                        selected_ = static_cast<int>(i);
                        triggerSelected();
                        return;
                    }
                }
            }
        }

        void render(UIRenderer &ui, const PixelRect &ws, const UITheme &theme) const
        {
            if (!open_ || ws.empty())
                return;

            ui.fillRect(ws, Color{0, 0, 0, 110});

            const int w = std::min(540, std::max(320, ws.w - 40));
            const int hdrH = 38;
            const int rowH = 42;
            const int pad = 10;
            const int maxVis = std::min(static_cast<int>(items_.size()), 8);
            const int h = hdrH + pad + std::max(1, maxVis) * rowH + pad;
            const int x = ws.x + (ws.w - w) / 2;
            const int y = ws.y + std::max(24, (ws.h - h) / 4);

            PixelRect card{x, y, w, h};
            lastRect_ = card;

            ui.fillRoundedRect(card, 10.0f, theme.surfaces.elevatedBg);
            ui.strokeRoundedRect(card, 10.0f, theme.surfaces.borderSubtle, 1.0f);

            const int semiH = ui.lineHeight(UIFontRole::UISemiBold);
            const int smallH = ui.lineHeight(UIFontRole::UISmall);
            ui.drawText(card.x + 14, card.y + (hdrH - semiH) / 2, title_, UIFontRole::UISemiBold, theme.text.primary);
            ui.drawHairlineH(card.x, card.y + hdrH, card.w, theme.surfaces.borderSubtle);

            itemRects_.clear();
            for (int i = 0; i < maxVis; ++i)
            {
                const auto &it = items_[i];
                PixelRect r{card.x + 8, card.y + hdrH + pad + i * rowH, card.w - 16, rowH - 4};
                itemRects_.push_back(r);

                bool active = (i == selected_ || i == hovered_);
                if (active)
                {
                    ui.fillRoundedRect(r, 6.0f, theme.controls.itemHover);
                    ui.strokeRoundedRect(r, 6.0f, theme.text.accent.withAlpha(110), 1.0f);
                }

                int textMaxW = r.w - 20;
                if (!it.badge.empty())
                {
                    int bw = ui.measureText(it.badge, UIFontRole::UISmall).first + 14;
                    PixelRect badgeR{r.x + r.w - bw - 8, r.y + (r.h - smallH - 4) / 2, bw, smallH + 4};
                    ui.fillRoundedRect(badgeR, 4.0f, theme.surfaces.borderSubtle);
                    ui.drawText(badgeR.x + 7, badgeR.y + 2, it.badge, UIFontRole::UISmall, theme.text.accent);
                    textMaxW -= (bw + 14);
                }

                ui.drawText(r.x + 10, r.y + 4, it.label, UIFontRole::UISemiBold,
                            active ? theme.text.primary : theme.text.secondary, textMaxW);
                if (!it.detail.empty())
                {
                    ui.drawText(r.x + 10, r.y + 4 + semiH + 1, it.detail, UIFontRole::MonoSmall,
                                theme.text.muted, textMaxW);
                }
            }
        }

    private:
        bool open_ = false;
        std::string title_ = "Run With...";
        std::vector<TaskPickerItem> items_;
        int selected_ = 0;
        int hovered_ = -1;
        mutable PixelRect lastRect_{};
        mutable std::vector<PixelRect> itemRects_;

        void triggerSelected()
        {
            if (selected_ < 0 || selected_ >= static_cast<int>(items_.size()))
            {
                close();
                return;
            }
            auto fn = items_[selected_].onSelect;
            close();
            if (fn)
                fn();
        }
    };
} // namespace xterm
