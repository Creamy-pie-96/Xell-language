#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"

namespace xterm
{
    enum class ButtonVariant
    {
        Primary,
        Secondary,
        Ghost,
        Icon,
        Danger,
        Success,
        Toggle
    };

    enum class ButtonSize
    {
        Compact, // 22px
        Default, // 28px
        Large    // 34px
    };

    struct ButtonState
    {
        bool hovered = false;
        bool pressed = false;
        bool active = false;
        bool disabled = false;
        bool loading = false;
    };

    struct ButtonSpec
    {
        int id = 0;
        std::string label;
        std::string icon;
        std::string tooltip;
        ButtonVariant variant = ButtonVariant::Secondary;
        ButtonSize size = ButtonSize::Default;
        float radius = 6.0f;
        int minWidth = 0;
        UIFontRole fontRole = UIFontRole::UISmall;
        bool playIcon = false;
        bool stopIcon = false;
        bool circular = false;
    };

    struct UIButtonHit
    {
        PixelRect rect{};
        int id = 0;
        std::string tooltip;
        bool disabled = false;
    };

    class UIButton
    {
    public:
        static int heightForSize(ButtonSize sz);
        static int measureWidth(UIRenderer &ui, const ButtonSpec &spec);

        static void draw(UIRenderer &ui,
                         const PixelRect &rect,
                         const ButtonSpec &spec,
                         const ButtonState &state,
                         const UITheme &theme,
                         uint64_t nowMs = 0);

        static void drawAndRegister(UIRenderer &ui,
                                    const PixelRect &rect,
                                    const ButtonSpec &spec,
                                    const UITheme &theme,
                                    int hoverX,
                                    int hoverY,
                                    std::vector<UIButtonHit> &hits,
                                    bool active = false,
                                    bool disabled = false,
                                    bool loading = false,
                                    bool pressed = false,
                                    uint64_t nowMs = 0);
    };

    class UIButtonRegistry
    {
    public:
        static int hitTest(const std::vector<UIButtonHit> &hits, int x, int y);
        static bool isHoveringEnabled(const std::vector<UIButtonHit> &hits, int x, int y);
        static std::string tooltipAt(const std::vector<UIButtonHit> &hits, int x, int y);
    };
} // namespace xterm
