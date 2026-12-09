#include "ui_button.hpp"

#include <algorithm>
#include <cmath>

namespace xterm
{
    int UIButton::heightForSize(ButtonSize sz)
    {
        switch (sz)
        {
        case ButtonSize::Compact:
            return 22;
        case ButtonSize::Large:
            return 34;
        case ButtonSize::Default:
        default:
            return 28;
        }
    }

    int UIButton::measureWidth(UIRenderer &ui, const ButtonSpec &spec)
    {
        int padX = (spec.size == ButtonSize::Compact) ? 8 : 12;
        bool hasLeadingIcon = spec.playIcon || spec.stopIcon || !spec.icon.empty();
        if (spec.label.empty())
        {
            int h = heightForSize(spec.size);
            return std::max(spec.minWidth, h);
        }

        int labelW = ui.measureText(spec.label, spec.fontRole).first;
        int iconW = 0;
        if (hasLeadingIcon)
        {
            if (spec.playIcon || spec.stopIcon)
                iconW = 14;
            else
                iconW = ui.measureText(spec.icon, spec.fontRole).first + 5;
        }
        return std::max(spec.minWidth, padX * 2 + iconW + labelW);
    }

    void UIButton::draw(UIRenderer &ui,
                        const PixelRect &rect,
                        const ButtonSpec &spec,
                        const ButtonState &state,
                        const UITheme &theme,
                        uint64_t nowMs)
    {
        if (rect.empty())
            return;

        const bool hov = state.hovered && !state.disabled;
        const bool prs = state.pressed && !state.disabled;

        Color bg = theme.controls.buttonBg;
        Color border = theme.surfaces.borderSubtle;
        Color fg = theme.text.primary;
        bool drawBg = true;
        bool drawBorder = true;

        switch (spec.variant)
        {
        case ButtonVariant::Primary:
            bg = hov ? theme.controls.buttonHover : theme.controls.itemSelected;
            border = theme.text.accent.withAlpha(hov ? 200 : 140);
            fg = theme.text.primary;
            break;

        case ButtonVariant::Secondary:
            bg = hov ? theme.controls.buttonHover : theme.controls.buttonBg;
            border = hov ? theme.text.accent.withAlpha(110) : theme.surfaces.borderSubtle;
            fg = theme.text.primary;
            break;

        case ButtonVariant::Ghost:
            drawBg = hov || prs || state.active;
            drawBorder = hov || state.active;
            bg = state.active ? theme.controls.itemSelected : theme.controls.buttonHover;
            border = state.active ? theme.text.accent.withAlpha(130) : theme.surfaces.borderSubtle;
            fg = (hov || state.active) ? theme.text.primary : theme.text.secondary;
            break;

        case ButtonVariant::Icon:
            drawBg = hov || prs || state.active;
            drawBorder = hov || state.active;
            bg = state.active ? theme.controls.itemSelected : theme.controls.buttonHover;
            border = state.active ? theme.text.accent.withAlpha(130) : theme.surfaces.borderSubtle;
            fg = (hov || state.active) ? theme.text.primary : theme.text.secondary;
            break;

        case ButtonVariant::Danger:
            bg = hov ? theme.status.error.withAlpha(220) : theme.status.error.withAlpha(165);
            border = theme.status.error.withAlpha(hov ? 245 : 190);
            fg = theme.text.primary;
            break;

        case ButtonVariant::Success:
            bg = hov ? theme.status.success.withAlpha(55) : theme.controls.buttonBg;
            border = theme.status.success.withAlpha(hov ? 220 : 170);
            fg = theme.status.success;
            break;

        case ButtonVariant::Toggle:
            bg = state.active ? theme.controls.itemSelected
                              : (hov ? theme.controls.buttonHover : theme.controls.buttonBg);
            border = state.active ? theme.text.accent.withAlpha(160) : theme.surfaces.borderSubtle;
            fg = state.active ? theme.text.primary : theme.text.secondary;
            break;
        }

        if (prs)
            bg = Color::lerp(bg, Color{0, 0, 0, bg.a}, 0.22f);

        if (state.disabled)
        {
            bg = bg.withAlpha(static_cast<uint8_t>(bg.a * 0.45f));
            border = border.withAlpha(static_cast<uint8_t>(border.a * 0.45f));
            fg = theme.text.muted;
        }

        if (spec.circular)
        {
            float cx = rect.x + rect.w * 0.5f;
            float cy = rect.y + rect.h * 0.5f;
            float r = std::min(rect.w, rect.h) * 0.5f;
            if (drawBg)
                ui.fillCircle(cx, cy, r, bg);
            if (drawBorder)
                ui.fillCircle(cx - 0.6f, cy - 0.6f, r * 0.62f, Color::lerp(bg, Color{255, 255, 255, 255}, 0.35f).withAlpha(45));
        }
        else
        {
            if (drawBg)
                ui.fillRoundedRect(rect, spec.radius, bg);
            if (drawBorder)
                ui.strokeRoundedRect(rect, spec.radius, border, 1.0f);
        }

        const int textH = ui.lineHeight(spec.fontRole);
        const bool hasText = !spec.label.empty();
        const int labelW = hasText ? ui.measureText(spec.label, spec.fontRole).first : 0;

        const bool hasSpinner = state.loading;
        const bool hasVectorIcon = !hasSpinner && (spec.playIcon || spec.stopIcon);
        const bool hasGlyphIcon = !hasSpinner && !hasVectorIcon && !spec.icon.empty();
        const int iconBoxW = hasSpinner ? 12 : (hasVectorIcon ? 10 : (hasGlyphIcon ? ui.measureText(spec.icon, spec.fontRole).first : 0));
        const int gap = (hasText && (hasSpinner || hasVectorIcon || hasGlyphIcon)) ? 5 : 0;
        const int contentW = iconBoxW + gap + labelW;

        int curX = rect.x + std::max(4, (rect.w - contentW) / 2);
        const float centerY = rect.y + rect.h * 0.5f;

        if (hasSpinner)
        {
            const float spinCx = static_cast<float>(curX) + 6.0f;
            const float spinR = 4.6f;
            const float baseAngle = static_cast<float>((nowMs % 650) / 650.0) * 6.2831853f;
            constexpr int kSegs = 12;
            for (int s = 0; s < kSegs; ++s)
            {
                float a0 = baseAngle + static_cast<float>(s) * 0.32f;
                float a1 = a0 + 0.30f;
                uint8_t segAlpha = static_cast<uint8_t>(fg.a * (0.15f + 0.85f * static_cast<float>(s) / static_cast<float>(kSegs - 1)));
                ui.drawLineThick(spinCx + std::cos(a0) * spinR, centerY + std::sin(a0) * spinR,
                                 spinCx + std::cos(a1) * spinR, centerY + std::sin(a1) * spinR,
                                 1.6f, fg.withAlpha(segAlpha));
            }
            curX += iconBoxW + gap;
        }
        else if (spec.playIcon)
        {
            PixelRect iconR{curX, static_cast<int>(centerY) - 5, 10, 10};
            ui.drawPlayIcon(iconR, fg);
            curX += iconBoxW + gap;
        }
        else if (spec.stopIcon)
        {
            PixelRect stopR{curX + 1, static_cast<int>(centerY) - 4, 8, 8};
            ui.fillRoundedRect(stopR, 1.5f, fg);
            curX += iconBoxW + gap;
        }
        else if (hasGlyphIcon)
        {
            ui.drawText(curX, rect.y + (rect.h - textH) / 2, spec.icon, spec.fontRole, fg);
            curX += iconBoxW + gap;
        }

        if (hasText)
        {
            ui.drawText(curX, rect.y + (rect.h - textH) / 2, spec.label, spec.fontRole, fg,
                        std::max(10, rect.x + rect.w - curX - 4));
        }
    }

    void UIButton::drawAndRegister(UIRenderer &ui,
                                   const PixelRect &rect,
                                   const ButtonSpec &spec,
                                   const UITheme &theme,
                                   int hoverX,
                                   int hoverY,
                                   std::vector<UIButtonHit> &hits,
                                   bool active,
                                   bool disabled,
                                   bool loading,
                                   bool pressed,
                                   uint64_t nowMs)
    {
        ButtonState st;
        st.hovered = (!disabled && hoverX >= 0 && hoverY >= 0 && rect.contains(hoverX, hoverY));
        st.active = active;
        st.disabled = disabled;
        st.loading = loading;
        st.pressed = pressed;
        draw(ui, rect, spec, st, theme, nowMs);
        hits.push_back({rect, spec.id, spec.tooltip, disabled});
    }

    int UIButtonRegistry::hitTest(const std::vector<UIButtonHit> &hits, int x, int y)
    {
        for (auto it = hits.rbegin(); it != hits.rend(); ++it)
        {
            if (!it->disabled && it->rect.contains(x, y))
                return it->id;
        }
        return -1;
    }

    bool UIButtonRegistry::isHoveringEnabled(const std::vector<UIButtonHit> &hits, int x, int y)
    {
        return hitTest(hits, x, y) >= 0;
    }

    std::string UIButtonRegistry::tooltipAt(const std::vector<UIButtonHit> &hits, int x, int y)
    {
        for (auto it = hits.rbegin(); it != hits.rend(); ++it)
        {
            if (it->rect.contains(x, y))
                return it->tooltip;
        }
        return "";
    }
} // namespace xterm
