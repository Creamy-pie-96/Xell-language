#pragma once

// =============================================================================
// pixel_popup_menu.hpp — Reusable Glassmorphic Popup Menu & Confirm Modal
// =============================================================================

#include <algorithm>
#include <functional>
#include <string>
#include <vector>
#include <SDL3/SDL.h>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"

namespace xterm
{

    struct PopupMenuItem
    {
        std::string id;
        std::string label;
        std::string shortcut;
        bool enabled = true;
        bool separator = false;
        bool danger = false;
        bool checked = false;
        bool hasSubmenu = false;
        std::vector<PopupMenuItem> submenu;
    };

    class PixelPopupMenu
    {
    public:
        void open(int anchorX, int anchorY, std::vector<PopupMenuItem> items)
        {
            items_ = std::move(items);
            anchorX_ = anchorX;
            anchorY_ = anchorY;
            hoverIdx_ = -1;
            openSubmenuIdx_ = -1;
            subHoverIdx_ = -1;
            lastRect_ = {};
            lastSubRect_ = {};
            open_ = !items_.empty();
        }

        void close()
        {
            open_ = false;
            hoverIdx_ = -1;
            openSubmenuIdx_ = -1;
            subHoverIdx_ = -1;
            lastRect_ = {};
            lastSubRect_ = {};
        }

        bool isOpen() const { return open_; }

        bool handleMotion(int mx, int my)
        {
            if (!open_)
                return false;

            // Check submenu first if open
            if (openSubmenuIdx_ >= 0 && openSubmenuIdx_ < static_cast<int>(items_.size()) &&
                lastSubRect_.contains(mx, my))
            {
                const auto &sub = items_[static_cast<size_t>(openSubmenuIdx_)].submenu;
                int sIdx = indexAt(lastSubRect_, sub, my);
                if (sIdx >= 0 && sIdx < static_cast<int>(sub.size()) &&
                    !sub[static_cast<size_t>(sIdx)].separator &&
                    sub[static_cast<size_t>(sIdx)].enabled)
                {
                    subHoverIdx_ = sIdx;
                    return true;
                }
                subHoverIdx_ = -1;
                return false;
            }

            if (lastRect_.contains(mx, my))
            {
                subHoverIdx_ = -1;
                int idx = indexAt(lastRect_, items_, my);
                if (idx >= 0 && idx < static_cast<int>(items_.size()) &&
                    !items_[static_cast<size_t>(idx)].separator &&
                    items_[static_cast<size_t>(idx)].enabled)
                {
                    hoverIdx_ = idx;
                    if (items_[static_cast<size_t>(idx)].hasSubmenu &&
                        !items_[static_cast<size_t>(idx)].submenu.empty())
                    {
                        openSubmenuIdx_ = idx;
                    }
                    else
                    {
                        openSubmenuIdx_ = -1;
                        lastSubRect_ = {};
                    }
                    return true;
                }
                hoverIdx_ = -1;
                return false;
            }

            hoverIdx_ = -1;
            subHoverIdx_ = -1;
            return false;
        }

        // Returns true if the menu consumed the click. outActionId is non-empty if an item fired.
        bool handleClick(int mx, int my, std::string &outActionId)
        {
            outActionId.clear();
            if (!open_)
                return false;

            if (openSubmenuIdx_ >= 0 && openSubmenuIdx_ < static_cast<int>(items_.size()) &&
                lastSubRect_.contains(mx, my))
            {
                const auto &sub = items_[static_cast<size_t>(openSubmenuIdx_)].submenu;
                int sIdx = indexAt(lastSubRect_, sub, my);
                if (sIdx >= 0 && sIdx < static_cast<int>(sub.size()))
                {
                    const auto &it = sub[static_cast<size_t>(sIdx)];
                    if (!it.separator && it.enabled)
                        outActionId = it.id;
                }
                close();
                return true;
            }

            if (lastRect_.contains(mx, my))
            {
                int idx = indexAt(lastRect_, items_, my);
                if (idx >= 0 && idx < static_cast<int>(items_.size()))
                {
                    const auto &it = items_[static_cast<size_t>(idx)];
                    if (!it.separator && it.enabled)
                    {
                        if (it.hasSubmenu && !it.submenu.empty())
                        {
                            openSubmenuIdx_ = idx;
                            return true;
                        }
                        outActionId = it.id;
                    }
                }
                close();
                return true;
            }

            close();
            return true;
        }

        void render(UIRenderer &ui, const PixelRect &viewport, const UITheme &theme, bool localCoords = false) const
        {
            if (!open_ || items_.empty() || viewport.empty())
                return;

            const int menuW = computeMenuWidth(ui, items_);
            const int menuH = computeMenuHeight(items_);

            const int vpMinX = localCoords ? 0 : viewport.x;
            const int vpMinY = localCoords ? 0 : viewport.y;
            const int ox = localCoords ? viewport.x : 0;
            const int oy = localCoords ? viewport.y : 0;

            int mx = std::clamp(anchorX_, vpMinX + 4, std::max(vpMinX + 4, vpMinX + viewport.w - menuW - 4));
            int my = std::clamp(anchorY_, vpMinY + 4, std::max(vpMinY + 4, vpMinY + viewport.h - menuH - 4));
            lastRect_ = {mx, my, menuW, menuH};

            PixelRect drawRect{mx + ox, my + oy, menuW, menuH};
            renderList(ui, drawRect, items_, hoverIdx_, theme);

            if (openSubmenuIdx_ >= 0 && openSubmenuIdx_ < static_cast<int>(items_.size()))
            {
                const auto &sub = items_[static_cast<size_t>(openSubmenuIdx_)].submenu;
                if (!sub.empty())
                {
                    const int subW = computeMenuWidth(ui, sub);
                    const int subH = computeMenuHeight(sub);
                    int itemY = itemTopY(lastRect_, items_, openSubmenuIdx_);
                    int sx = lastRect_.x + lastRect_.w - 2;
                    if (sx + subW + 4 > vpMinX + viewport.w)
                        sx = std::max(vpMinX + 4, lastRect_.x - subW + 2);
                    int sy = std::clamp(itemY - kPadY, vpMinY + 4,
                                        std::max(vpMinY + 4, vpMinY + viewport.h - subH - 4));
                    lastSubRect_ = {sx, sy, subW, subH};
                    PixelRect drawSubRect{sx + ox, sy + oy, subW, subH};
                    renderList(ui, drawSubRect, sub, subHoverIdx_, theme);
                }
            }
        }

    private:
        static constexpr int kPadY = 6;
        static constexpr int kItemH = 26;
        static constexpr int kSepH = 9;

        bool open_ = false;
        int anchorX_ = 0;
        int anchorY_ = 0;
        int hoverIdx_ = -1;
        int openSubmenuIdx_ = -1;
        int subHoverIdx_ = -1;
        std::vector<PopupMenuItem> items_;
        mutable PixelRect lastRect_{};
        mutable PixelRect lastSubRect_{};

        static int computeMenuHeight(const std::vector<PopupMenuItem> &items)
        {
            int h = kPadY * 2;
            for (const auto &it : items)
                h += it.separator ? kSepH : kItemH;
            return h;
        }

        static int computeMenuWidth(UIRenderer &ui, const std::vector<PopupMenuItem> &items)
        {
            int maxW = 196;
            for (const auto &it : items)
            {
                if (it.separator)
                    continue;
                int lw = ui.measureText(it.label, UIFontRole::UIRegular).first;
                int sw = it.shortcut.empty() ? 0 : (ui.measureText(it.shortcut, UIFontRole::UISmall).first + 18);
                int extra = it.hasSubmenu ? 18 : 0;
                maxW = std::max(maxW, 28 + lw + sw + extra + 14);
            }
            return std::min(360, maxW);
        }

        static int itemTopY(const PixelRect &r, const std::vector<PopupMenuItem> &items, int targetIdx)
        {
            int cy = r.y + kPadY;
            for (int i = 0; i < targetIdx && i < static_cast<int>(items.size()); ++i)
                cy += items[static_cast<size_t>(i)].separator ? kSepH : kItemH;
            return cy;
        }

        static int indexAt(const PixelRect &r, const std::vector<PopupMenuItem> &items, int my)
        {
            if (!r.contains(r.x + 1, my))
                return -1;
            int cy = r.y + kPadY;
            for (size_t i = 0; i < items.size(); ++i)
            {
                int h = items[i].separator ? kSepH : kItemH;
                if (my >= cy && my < cy + h)
                    return static_cast<int>(i);
                cy += h;
            }
            return -1;
        }

        static void renderList(UIRenderer &ui, const PixelRect &sr, const std::vector<PopupMenuItem> &items,
                               int hoverIdx, const UITheme &theme)
        {
            ui.drawShadow(sr, 8.0f, 10, 120);
            ui.fillRoundedRect(sr, 8.0f, theme.surfaces.elevatedBg.withAlpha(250));
            ui.strokeRoundedRect(sr, 8.0f, theme.surfaces.borderStrong, 1.0f);

            int cy = sr.y + kPadY;
            const int smallH = ui.lineHeight(UIFontRole::UISmall);
            const int regH = ui.lineHeight(UIFontRole::UIRegular);

            for (size_t i = 0; i < items.size(); ++i)
            {
                const auto &item = items[i];
                if (item.separator)
                {
                    ui.drawHairlineH(sr.x + 8, cy + kSepH / 2, sr.w - 16, theme.surfaces.borderSubtle);
                    cy += kSepH;
                    continue;
                }

                bool hovered = (static_cast<int>(i) == hoverIdx && item.enabled);
                if (hovered)
                {
                    Color hovCol = item.danger ? theme.status.error.withAlpha(45) : theme.controls.buttonHover;
                    ui.fillRoundedRect({sr.x + 4, cy + 1, sr.w - 8, kItemH - 2}, 5.0f, hovCol);
                }

                Color fg = !item.enabled ? theme.text.disabled
                                         : (item.danger ? theme.status.error : theme.text.primary);

                // Vector checkmark in left gutter
                if (item.checked)
                {
                    float cx = static_cast<float>(sr.x + 12);
                    float ccy = static_cast<float>(cy) + kItemH * 0.5f;
                    ui.drawLineThick(cx - 2.5f, ccy + 0.2f, cx - 0.3f, ccy + 2.8f, 1.5f, theme.text.accent);
                    ui.drawLineThick(cx - 0.3f, ccy + 2.8f, cx + 3.8f, ccy - 2.6f, 1.5f, theme.text.accent);
                }

                int labelX = sr.x + 24;
                int rightReserve = 12;
                if (item.hasSubmenu)
                    rightReserve += 16;
                else if (!item.shortcut.empty())
                    rightReserve += ui.measureText(item.shortcut, UIFontRole::UISmall).first + 12;

                ui.drawText(labelX, cy + (kItemH - regH) / 2, item.label, UIFontRole::UIRegular,
                            fg, std::max(40, sr.w - (labelX - sr.x) - rightReserve));

                if (item.hasSubmenu)
                {
                    float ax = static_cast<float>(sr.x + sr.w - 13);
                    float ay = static_cast<float>(cy) + kItemH * 0.5f;
                    Color chevCol = item.enabled ? theme.text.muted : theme.text.disabled;
                    ui.drawLineThick(ax - 2.0f, ay - 3.5f, ax + 1.8f, ay, 1.4f, chevCol);
                    ui.drawLineThick(ax + 1.8f, ay, ax - 2.0f, ay + 3.5f, 1.4f, chevCol);
                }
                else if (!item.shortcut.empty())
                {
                    int sw = ui.measureText(item.shortcut, UIFontRole::UISmall).first;
                    ui.drawText(sr.x + sr.w - 12 - sw, cy + (kItemH - smallH) / 2,
                                item.shortcut, UIFontRole::UISmall,
                                item.enabled ? theme.text.muted : theme.text.disabled);
                }

                cy += kItemH;
            }
        }
    };

    // ─── Centered Confirmation Modal ────────────────────────────────────────

    class PixelConfirmModal
    {
    public:
        void open(std::string title, std::string message, std::string confirmLabel,
                  bool danger, std::function<void()> onConfirm)
        {
            title_ = std::move(title);
            message_ = std::move(message);
            confirmLabel_ = std::move(confirmLabel);
            danger_ = danger;
            onConfirm_ = std::move(onConfirm);
            hoverConfirm_ = false;
            hoverCancel_ = false;
            open_ = true;
        }

        void close()
        {
            open_ = false;
            onConfirm_ = nullptr;
            hoverConfirm_ = false;
            hoverCancel_ = false;
        }

        bool isOpen() const { return open_; }
        bool isPointInInteractiveButton(int mx, int my) const
        {
            return open_ && (confirmBtnRect_.contains(mx, my) || cancelBtnRect_.contains(mx, my));
        }

        bool handleEvent(const SDL_Event &ev)
        {
            if (!open_)
                return false;

            if (ev.type == SDL_EVENT_KEY_DOWN)
            {
                if (ev.key.key == SDLK_ESCAPE)
                {
                    close();
                    return true;
                }
                if (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER)
                {
                    auto cb = std::move(onConfirm_);
                    close();
                    if (cb)
                        cb();
                    return true;
                }
                return true;
            }

            if (ev.type == SDL_EVENT_MOUSE_MOTION)
            {
                int mx = static_cast<int>(ev.motion.x);
                int my = static_cast<int>(ev.motion.y);
                hoverConfirm_ = confirmBtnRect_.contains(mx, my);
                hoverCancel_ = cancelBtnRect_.contains(mx, my);
                return true;
            }

            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT)
            {
                int mx = static_cast<int>(ev.button.x);
                int my = static_cast<int>(ev.button.y);
                if (confirmBtnRect_.contains(mx, my))
                {
                    auto cb = std::move(onConfirm_);
                    close();
                    if (cb)
                        cb();
                    return true;
                }
                if (cancelBtnRect_.contains(mx, my) || !cardRect_.contains(mx, my))
                {
                    close();
                    return true;
                }
                return true;
            }

            return true;
        }

        void render(UIRenderer &ui, const PixelRect &viewport, const UITheme &theme, bool localCoords = false) const
        {
            if (!open_ || viewport.empty())
                return;

            ui.fillSurface(viewport, Color{0, 0, 0, 115});

            const int vpX = localCoords ? 0 : viewport.x;
            const int vpY = localCoords ? 0 : viewport.y;
            const int ox = localCoords ? viewport.x : 0;
            const int oy = localCoords ? viewport.y : 0;

            const int cardW = std::min(400, std::max(260, viewport.w - 40));
            const int cardH = 148;
            cardRect_ = {
                vpX + (viewport.w - cardW) / 2,
                vpY + (viewport.h - cardH) / 2,
                cardW,
                cardH};

            const int btnH = 30;
            const int btnW = 96;
            const int pad = 18;
            const int by = cardRect_.y + cardRect_.h - btnH - 16;
            confirmBtnRect_ = {cardRect_.x + cardRect_.w - pad - btnW, by, btnW, btnH};
            cancelBtnRect_ = {confirmBtnRect_.x - 10 - btnW, by, btnW, btnH};

            PixelRect drawCard{cardRect_.x + ox, cardRect_.y + oy, cardRect_.w, cardRect_.h};
            PixelRect drawCancel{cancelBtnRect_.x + ox, cancelBtnRect_.y + oy, cancelBtnRect_.w, cancelBtnRect_.h};
            PixelRect drawConfirm{confirmBtnRect_.x + ox, confirmBtnRect_.y + oy, confirmBtnRect_.w, confirmBtnRect_.h};

            ui.drawShadow(drawCard, 10.0f, 14, 150);
            ui.fillRoundedRect(drawCard, 10.0f, theme.surfaces.elevatedBg.withAlpha(252));
            ui.strokeRoundedRect(drawCard, 10.0f, theme.surfaces.borderStrong, 1.0f);

            ui.drawText(drawCard.x + pad, drawCard.y + 16, title_, UIFontRole::UISemiBold,
                        theme.text.primary, drawCard.w - pad * 2);
            ui.drawText(drawCard.x + pad, drawCard.y + 48, message_, UIFontRole::UIRegular,
                        theme.text.secondary, drawCard.w - pad * 2);

            // Cancel button
            ui.fillRoundedRect(drawCancel, 6.0f,
                               hoverCancel_ ? theme.controls.buttonHover : theme.controls.buttonBg);
            ui.strokeRoundedRect(drawCancel, 6.0f, theme.surfaces.borderSubtle, 1.0f);
            int cancelTw = ui.measureText("Cancel", UIFontRole::UISmall).first;
            ui.drawText(drawCancel.x + (drawCancel.w - cancelTw) / 2,
                        drawCancel.y + (drawCancel.h - ui.lineHeight(UIFontRole::UISmall)) / 2,
                        "Cancel", UIFontRole::UISmall, theme.text.primary);

            // Confirm button
            Color confBg = danger_
                               ? (hoverConfirm_ ? theme.status.error : theme.status.error.withAlpha(200))
                               : (hoverConfirm_ ? theme.controls.buttonHover : theme.controls.itemSelected);
            Color confBorder = danger_ ? theme.status.error : theme.text.accent.withAlpha(150);
            ui.fillRoundedRect(drawConfirm, 6.0f, confBg);
            ui.strokeRoundedRect(drawConfirm, 6.0f, confBorder, 1.0f);
            int confTw = ui.measureText(confirmLabel_, UIFontRole::UISmall).first;
            ui.drawText(drawConfirm.x + (drawConfirm.w - confTw) / 2,
                        drawConfirm.y + (drawConfirm.h - ui.lineHeight(UIFontRole::UISmall)) / 2,
                        confirmLabel_, UIFontRole::UISmall, theme.text.primary);
        }

    private:
        bool open_ = false;
        std::string title_;
        std::string message_;
        std::string confirmLabel_ = "Confirm";
        bool danger_ = false;
        std::function<void()> onConfirm_;
        bool hoverConfirm_ = false;
        bool hoverCancel_ = false;
        mutable PixelRect cardRect_{};
        mutable PixelRect confirmBtnRect_{};
        mutable PixelRect cancelBtnRect_{};
    };

} // namespace xterm
