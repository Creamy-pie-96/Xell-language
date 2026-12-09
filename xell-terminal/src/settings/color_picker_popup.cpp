#include "color_picker_popup.hpp"
#include "theme_manager.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace xterm
{
    namespace
    {
        SDL_FColor toFCol(Color c)
        {
            return {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
        }

        void drawHGradQuad(SDL_Renderer *r, PixelRect rect, Color leftCol, Color rightCol)
        {
            if (!r || rect.empty())
                return;
            const SDL_FColor lc = toFCol(leftCol);
            const SDL_FColor rc = toFCol(rightCol);
            const float x = static_cast<float>(rect.x);
            const float y = static_cast<float>(rect.y);
            const float w = static_cast<float>(rect.w);
            const float h = static_cast<float>(rect.h);
            std::array<SDL_Vertex, 4> v = {
                SDL_Vertex{{x, y}, lc, {0.0f, 0.0f}},
                SDL_Vertex{{x + w, y}, rc, {0.0f, 0.0f}},
                SDL_Vertex{{x + w, y + h}, rc, {0.0f, 0.0f}},
                SDL_Vertex{{x, y + h}, lc, {0.0f, 0.0f}}};
            static constexpr std::array<int, 6> idx = {0, 1, 2, 0, 2, 3};
            SDL_RenderGeometry(r, nullptr, v.data(), 4, idx.data(), 6);
        }

        void drawVGradQuad(SDL_Renderer *r, PixelRect rect, Color topCol, Color botCol)
        {
            if (!r || rect.empty())
                return;
            const SDL_FColor tc = toFCol(topCol);
            const SDL_FColor bc = toFCol(botCol);
            const float x = static_cast<float>(rect.x);
            const float y = static_cast<float>(rect.y);
            const float w = static_cast<float>(rect.w);
            const float h = static_cast<float>(rect.h);
            std::array<SDL_Vertex, 4> v = {
                SDL_Vertex{{x, y}, tc, {0.0f, 0.0f}},
                SDL_Vertex{{x + w, y}, tc, {0.0f, 0.0f}},
                SDL_Vertex{{x + w, y + h}, bc, {0.0f, 0.0f}},
                SDL_Vertex{{x, y + h}, bc, {0.0f, 0.0f}}};
            static constexpr std::array<int, 6> idx = {0, 1, 2, 0, 2, 3};
            SDL_RenderGeometry(r, nullptr, v.data(), 4, idx.data(), 6);
        }
    } // namespace

    Color ColorPickerPopup::hsvToRgb(float h, float s, float v, uint8_t a)
    {
        h = std::fmod(std::max(0.0f, h), 360.0f);
        s = std::clamp(s, 0.0f, 1.0f);
        v = std::clamp(v, 0.0f, 1.0f);

        float c = v * s;
        float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
        float m = v - c;

        float rf = 0.0f, gf = 0.0f, bf = 0.0f;
        if (h < 60.0f)
        {
            rf = c;
            gf = x;
        }
        else if (h < 120.0f)
        {
            rf = x;
            gf = c;
        }
        else if (h < 180.0f)
        {
            gf = c;
            bf = x;
        }
        else if (h < 240.0f)
        {
            gf = x;
            bf = c;
        }
        else if (h < 300.0f)
        {
            rf = x;
            bf = c;
        }
        else
        {
            rf = c;
            bf = x;
        }

        return Color{
            static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround((rf + m) * 255.0f)), 0, 255)),
            static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround((gf + m) * 255.0f)), 0, 255)),
            static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround((bf + m) * 255.0f)), 0, 255)),
            a};
    }

    void ColorPickerPopup::rgbToHsv(uint8_t r, uint8_t g, uint8_t b, float &h, float &s, float &v)
    {
        float rf = r / 255.0f;
        float gf = g / 255.0f;
        float bf = b / 255.0f;
        float mx = std::max({rf, gf, bf});
        float mn = std::min({rf, gf, bf});
        float d = mx - mn;

        v = mx;
        s = (mx > 1e-5f) ? (d / mx) : 0.0f;
        if (d <= 1e-5f)
            return; // Keep existing hue when achromatic

        if (mx == rf)
            h = 60.0f * std::fmod(((gf - bf) / d), 6.0f);
        else if (mx == gf)
            h = 60.0f * (((bf - rf) / d) + 2.0f);
        else
            h = 60.0f * (((rf - gf) / d) + 4.0f);

        if (h < 0.0f)
            h += 360.0f;
    }

    void ColorPickerPopup::syncRgbFromHsv()
    {
        Color c = hsvToRgb(h_, s_, v_, a_);
        r_ = c.r;
        g_ = c.g;
        b_ = c.b;
    }

    void ColorPickerPopup::syncHsvFromRgb()
    {
        rgbToHsv(r_, g_, b_, h_, s_, v_);
    }

    void ColorPickerPopup::computeLayout(PixelRect anchorLocal, PixelRect containerLocal)
    {
        constexpr int kW = 276;
        constexpr int kH = 336;
        const int pad = 12;

        int px = anchorLocal.x - kW + anchorLocal.w;
        if (px < containerLocal.x + 8)
            px = anchorLocal.x;
        px = std::clamp(px, containerLocal.x + 8,
                        std::max(containerLocal.x + 8, containerLocal.x + containerLocal.w - kW - 8));

        int py = anchorLocal.y + anchorLocal.h + 6;
        if (py + kH > containerLocal.y + containerLocal.h - 8)
            py = anchorLocal.y - kH - 6;
        py = std::clamp(py, containerLocal.y + 8,
                        std::max(containerLocal.y + 8, containerLocal.y + containerLocal.h - kH - 8));

        popupRect_ = {px, py, kW, kH};
        closeBtnRect_ = {px + kW - 30, py + 7, 22, 22};

        int y = py + 38;
        svRect_ = {px + pad, y, 220, 140};
        hueRect_ = {svRect_.x + svRect_.w + 10, y, 22, 140};
        y += 150;

        alphaRect_ = {px + pad, y, kW - 2 * pad, 14};
        y += 24;

        const int sliderX = px + pad + 18;
        const int sliderW = kW - 2 * pad - 54;
        rSliderRect_ = {sliderX, y, sliderW, 14};
        y += 22;
        gSliderRect_ = {sliderX, y, sliderW, 14};
        y += 22;
        bSliderRect_ = {sliderX, y, sliderW, 14};
        y += 26;

        oldSwatchRect_ = {px + pad, y, 48, 24};
        doneBtnRect_ = {px + kW - pad - 60, y, 60, 24};
    }

    void ColorPickerPopup::open(int fieldIdx,
                                const std::string &title,
                                Color initialColor,
                                PixelRect anchorLocal,
                                PixelRect containerLocal)
    {
        open_ = true;
        fieldIdx_ = fieldIdx;
        title_ = title;
        initialColor_ = initialColor;
        r_ = initialColor.r;
        g_ = initialColor.g;
        b_ = initialColor.b;
        a_ = initialColor.a;
        h_ = 0.0f;
        syncHsvFromRgb();
        dragTarget_ = DragTarget::None;
        computeLayout(anchorLocal, containerLocal);
    }

    void ColorPickerPopup::close(bool revert)
    {
        if (!open_)
            return;
        if (revert && onColorChanged)
            onColorChanged(fieldIdx_, initialColor_, true);
        else if (!revert && onColorChanged)
            onColorChanged(fieldIdx_, currentColor(), true);
        open_ = false;
        dragTarget_ = DragTarget::None;
    }

    void ColorPickerPopup::updateFromDrag(int mx, int my, bool commit)
    {
        auto normX = [&](const PixelRect &r) -> float
        {
            return std::clamp(static_cast<float>(mx - r.x) / static_cast<float>(std::max(1, r.w)), 0.0f, 1.0f);
        };
        auto normY = [&](const PixelRect &r) -> float
        {
            return std::clamp(static_cast<float>(my - r.y) / static_cast<float>(std::max(1, r.h)), 0.0f, 1.0f);
        };

        switch (dragTarget_)
        {
        case DragTarget::SV:
            s_ = normX(svRect_);
            v_ = 1.0f - normY(svRect_);
            syncRgbFromHsv();
            break;
        case DragTarget::Hue:
            h_ = normY(hueRect_) * 359.9f;
            syncRgbFromHsv();
            break;
        case DragTarget::Alpha:
            a_ = static_cast<uint8_t>(std::lround(normX(alphaRect_) * 255.0f));
            break;
        case DragTarget::Red:
            r_ = static_cast<uint8_t>(std::lround(normX(rSliderRect_) * 255.0f));
            syncHsvFromRgb();
            break;
        case DragTarget::Green:
            g_ = static_cast<uint8_t>(std::lround(normX(gSliderRect_) * 255.0f));
            syncHsvFromRgb();
            break;
        case DragTarget::Blue:
            b_ = static_cast<uint8_t>(std::lround(normX(bSliderRect_) * 255.0f));
            syncHsvFromRgb();
            break;
        case DragTarget::None:
            return;
        }

        if (onColorChanged)
            onColorChanged(fieldIdx_, currentColor(), commit);
    }

    bool ColorPickerPopup::handleEvent(const SDL_Event &event)
    {
        if (!open_)
            return false;

        if (event.type == SDL_EVENT_KEY_DOWN)
        {
            if (event.key.key == SDLK_ESCAPE)
                close(true);
            else if (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER)
                close(false);
            return true;
        }

        if (event.type == SDL_EVENT_TEXT_INPUT || event.type == SDL_EVENT_MOUSE_WHEEL)
            return true;

        if (event.type == SDL_EVENT_MOUSE_MOTION)
        {
            hoverX_ = static_cast<int>(event.motion.x);
            hoverY_ = static_cast<int>(event.motion.y);
            if (dragTarget_ != DragTarget::None && (event.motion.state & SDL_BUTTON_LMASK))
                updateFromDrag(hoverX_, hoverY_, false);
            return true;
        }

        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT)
        {
            if (dragTarget_ != DragTarget::None)
            {
                updateFromDrag(static_cast<int>(event.button.x), static_cast<int>(event.button.y), true);
                dragTarget_ = DragTarget::None;
            }
            return true;
        }

        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
        {
            int mx = static_cast<int>(event.button.x);
            int my = static_cast<int>(event.button.y);

            if (!popupRect_.contains(mx, my))
            {
                close(false);
                return true;
            }
            if (closeBtnRect_.contains(mx, my) || doneBtnRect_.contains(mx, my))
            {
                close(false);
                return true;
            }
            if (oldSwatchRect_.contains(mx, my))
            {
                r_ = initialColor_.r;
                g_ = initialColor_.g;
                b_ = initialColor_.b;
                a_ = initialColor_.a;
                syncHsvFromRgb();
                if (onColorChanged)
                    onColorChanged(fieldIdx_, currentColor(), true);
                return true;
            }

            if (svRect_.contains(mx, my))
                dragTarget_ = DragTarget::SV;
            else if (hueRect_.contains(mx, my))
                dragTarget_ = DragTarget::Hue;
            else if (alphaRect_.contains(mx, my))
                dragTarget_ = DragTarget::Alpha;
            else if (rSliderRect_.contains(mx, my))
                dragTarget_ = DragTarget::Red;
            else if (gSliderRect_.contains(mx, my))
                dragTarget_ = DragTarget::Green;
            else if (bSliderRect_.contains(mx, my))
                dragTarget_ = DragTarget::Blue;
            else
                dragTarget_ = DragTarget::None;

            if (dragTarget_ != DragTarget::None)
                updateFromDrag(mx, my, false);
            return true;
        }

        return true;
    }

    void ColorPickerPopup::render(UIRenderer &ui, const PixelRect &ws, const UITheme &theme) const
    {
        if (!open_)
            return;

        auto toAbs = [&](PixelRect r) -> PixelRect
        {
            return {ws.x + r.x, ws.y + r.y, r.w, r.h};
        };

        PixelRect pr = toAbs(popupRect_);
        ui.drawShadow(pr, 10.0f, 10, 120);
        ui.fillRoundedRect(pr, 10.0f, theme.surfaces.elevatedBg.withAlpha(248));
        ui.strokeRoundedRect(pr, 10.0f, theme.surfaces.borderStrong, 1.0f);

        int smallH = ui.lineHeight(UIFontRole::UISmall);
        ui.drawText(pr.x + 12, pr.y + (34 - smallH) / 2, title_, UIFontRole::UISmall, theme.text.primary, pr.w - 48);
        ui.drawHairlineH(pr.x, pr.y + 32, pr.w, theme.surfaces.borderSubtle);

        // Close button
        PixelRect cb = toAbs(closeBtnRect_);
        bool closeHov = cb.contains(ws.x + hoverX_, ws.y + hoverY_);
        if (closeHov)
            ui.fillRoundedRect(cb, 5.0f, theme.controls.itemHover);
        {
            float cx = cb.x + cb.w * 0.5f;
            float cy = cb.y + cb.h * 0.5f;
            Color xc = closeHov ? theme.status.error : theme.text.secondary;
            ui.drawLineThick(cx - 3.5f, cy - 3.5f, cx + 3.5f, cy + 3.5f, 1.4f, xc);
            ui.drawLineThick(cx + 3.5f, cy - 3.5f, cx - 3.5f, cy + 3.5f, 1.4f, xc);
        }

        SDL_Renderer *sdlR = ui.sdlRenderer();

        // 1. 2D Saturation x Value square
        PixelRect svr = toAbs(svRect_);
        Color pureHue = hsvToRgb(h_, 1.0f, 1.0f, 255);
        drawHGradQuad(sdlR, svr, Color{255, 255, 255, 255}, pureHue);
        drawVGradQuad(sdlR, svr, Color{0, 0, 0, 0}, Color{0, 0, 0, 255});
        ui.strokeRoundedRect(svr, 3.0f, theme.surfaces.borderStrong, 1.0f);

        float svX = static_cast<float>(svr.x) + s_ * static_cast<float>(svr.w);
        float svY = static_cast<float>(svr.y) + (1.0f - v_) * static_cast<float>(svr.h);
        ui.fillCircle(svX, svY, 5.5f, Color{0, 0, 0, 170});
        ui.fillCircle(svX, svY, 4.0f, Color{255, 255, 255, 240});
        ui.fillCircle(svX, svY, 2.2f, currentColor().withAlpha(255));

        // 2. Vertical Hue spectrum bar
        PixelRect hr = toAbs(hueRect_);
        static constexpr Color kHueStops[7] = {
            {255, 0, 0, 255},
            {255, 255, 0, 255},
            {0, 255, 0, 255},
            {0, 255, 255, 255},
            {0, 0, 255, 255},
            {255, 0, 255, 255},
            {255, 0, 0, 255}};
        for (int i = 0; i < 6; ++i)
        {
            int y0 = hr.y + (hr.h * i) / 6;
            int y1 = hr.y + (hr.h * (i + 1)) / 6;
            drawVGradQuad(sdlR, {hr.x, y0, hr.w, std::max(1, y1 - y0)}, kHueStops[i], kHueStops[i + 1]);
        }
        ui.strokeRoundedRect(hr, 3.0f, theme.surfaces.borderStrong, 1.0f);
        int hueThumbY = hr.y + static_cast<int>(std::lround((h_ / 360.0f) * static_cast<float>(hr.h)));
        hueThumbY = std::clamp(hueThumbY, hr.y + 1, hr.y + hr.h - 2);
        ui.fillRect({hr.x - 2, hueThumbY - 2, hr.w + 4, 4}, Color{255, 255, 255, 240});
        ui.strokeRoundedRect({hr.x - 2, hueThumbY - 2, hr.w + 4, 4}, 1.0f, Color{0, 0, 0, 180}, 1.0f);

        // 3. Alpha bar with checkerboard + horizontal alpha gradient
        PixelRect ar = toAbs(alphaRect_);
        const int chk = 7;
        ui.pushClip(ar);
        for (int cy = 0; cy < ar.h; cy += chk)
        {
            for (int cx = 0; cx < ar.w; cx += chk)
            {
                bool light = (((cx / chk) + (cy / chk)) % 2) == 0;
                ui.fillRect({ar.x + cx, ar.y + cy, chk, chk},
                            light ? Color{150, 158, 172, 255} : Color{84, 92, 106, 255});
            }
        }
        drawHGradQuad(sdlR, ar, Color{r_, g_, b_, 0}, Color{r_, g_, b_, 255});
        ui.popClip();
        ui.strokeRoundedRect(ar, 3.0f, theme.surfaces.borderStrong, 1.0f);
        int aThumbX = ar.x + static_cast<int>(std::lround((a_ / 255.0f) * static_cast<float>(ar.w)));
        aThumbX = std::clamp(aThumbX, ar.x + 1, ar.x + ar.w - 2);
        ui.fillRect({aThumbX - 2, ar.y - 2, 4, ar.h + 4}, Color{255, 255, 255, 240});

        // 4. RGB Channel Mixer Sliders
        auto drawChannel = [&](PixelRect localR, const char *lbl, Color c0, Color c1, uint8_t val, Color lblCol)
        {
            PixelRect sr = toAbs(localR);
            ui.drawText(sr.x - 18, sr.y + (sr.h - smallH) / 2, lbl, UIFontRole::UISmall, lblCol);
            drawHGradQuad(sdlR, sr, c0, c1);
            ui.strokeRoundedRect(sr, 3.0f, theme.surfaces.borderSubtle, 1.0f);
            int tx = sr.x + static_cast<int>(std::lround((val / 255.0f) * static_cast<float>(sr.w)));
            tx = std::clamp(tx, sr.x + 1, sr.x + sr.w - 2);
            ui.fillRect({tx - 2, sr.y - 1, 4, sr.h + 2}, Color{255, 255, 255, 240});
            char numBuf[8];
            std::snprintf(numBuf, sizeof(numBuf), "%d", static_cast<int>(val));
            ui.drawText(sr.x + sr.w + 8, sr.y + (sr.h - smallH) / 2, numBuf, UIFontRole::MonoSmall, theme.text.secondary);
        };
        drawChannel(rSliderRect_, "R", Color{0, g_, b_, 255}, Color{255, g_, b_, 255}, r_, Color{240, 110, 110, 255});
        drawChannel(gSliderRect_, "G", Color{r_, 0, b_, 255}, Color{r_, 255, b_, 255}, g_, Color{110, 220, 140, 255});
        drawChannel(bSliderRect_, "B", Color{r_, g_, 0, 255}, Color{r_, g_, 255, 255}, b_, Color{110, 175, 255, 255});

        // 5. Footer: Old | New swatch + #RRGGBBAA + Done
        PixelRect os = toAbs(oldSwatchRect_);
        PixelRect leftHalf{os.x, os.y, os.w / 2, os.h};
        PixelRect rightHalf{os.x + os.w / 2, os.y, os.w - os.w / 2, os.h};
        ui.fillRect(leftHalf, initialColor_);
        ui.fillRect(rightHalf, currentColor());
        ui.strokeRoundedRect(os, 4.0f, theme.surfaces.borderStrong, 1.0f);

        std::string hexStr = ThemeManager::colorToHexRGBA(currentColor());
        ui.drawText(os.x + os.w + 10, os.y + (os.h - smallH) / 2, hexStr, UIFontRole::MonoSmall, theme.text.primary);

        PixelRect db = toAbs(doneBtnRect_);
        bool doneHov = db.contains(ws.x + hoverX_, ws.y + hoverY_);
        ui.fillRoundedRect(db, 5.0f, doneHov ? theme.controls.buttonHover : theme.controls.itemSelected);
        ui.strokeRoundedRect(db, 5.0f, theme.text.accent.withAlpha(140), 1.0f);
        int dw = ui.measureText("Done", UIFontRole::UISmall).first;
        ui.drawText(db.x + (db.w - dw) / 2, db.y + (db.h - smallH) / 2, "Done", UIFontRole::UISmall, theme.text.primary);
    }
} // namespace xterm
