#pragma once

#include <SDL3/SDL.h>
#include <functional>
#include <string>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"

namespace xterm
{
    // Decoupled HSV + Alpha + RGB channel-mixer color picker popup.
    class ColorPickerPopup
    {
    public:
        bool isOpen() const { return open_; }
        int fieldIndex() const { return fieldIdx_; }

        void open(int fieldIdx,
                  const std::string &title,
                  Color initialColor,
                  PixelRect anchorLocal,
                  PixelRect containerLocal);
        void close(bool revert = false);

        bool handleEvent(const SDL_Event &event);
        void render(UIRenderer &ui, const PixelRect &ws, const UITheme &theme) const;

        std::function<void(int fieldIdx, Color col, bool commit)> onColorChanged;

    private:
        enum class DragTarget
        {
            None = 0,
            SV,
            Hue,
            Alpha,
            Red,
            Green,
            Blue
        };

        bool open_ = false;
        int fieldIdx_ = -1;
        std::string title_;
        Color initialColor_{0, 0, 0, 255};
        float h_ = 0.0f; // 0..360
        float s_ = 0.0f; // 0..1
        float v_ = 1.0f; // 0..1
        uint8_t r_ = 255;
        uint8_t g_ = 255;
        uint8_t b_ = 255;
        uint8_t a_ = 255;

        DragTarget dragTarget_ = DragTarget::None;
        int hoverX_ = -1;
        int hoverY_ = -1;

        // All rects are relative to container workspace (local coords)
        PixelRect popupRect_{};
        PixelRect closeBtnRect_{};
        PixelRect svRect_{};
        PixelRect hueRect_{};
        PixelRect alphaRect_{};
        PixelRect rSliderRect_{};
        PixelRect gSliderRect_{};
        PixelRect bSliderRect_{};
        PixelRect oldSwatchRect_{};
        PixelRect doneBtnRect_{};

        void computeLayout(PixelRect anchorLocal, PixelRect containerLocal);
        Color currentColor() const { return Color{r_, g_, b_, a_}; }
        void syncRgbFromHsv();
        void syncHsvFromRgb();
        void updateFromDrag(int mx, int my, bool commit);

        static Color hsvToRgb(float h, float s, float v, uint8_t a = 255);
        static void rgbToHsv(uint8_t r, uint8_t g, uint8_t b, float &h, float &s, float &v);
    };
} // namespace xterm
