#pragma once

// =============================================================================
// ui_renderer.hpp — Hardware-accelerated SDL3 pixel UI & multi-font renderer
// =============================================================================

#include <array>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include "../terminal/types.hpp"

namespace xterm
{

    struct UITheme;
    class BackdropBlur;
    class JellyField;

    struct PixelRect
    {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;

        bool empty() const { return w <= 0 || h <= 0; }

        bool contains(int px, int py) const
        {
            return px >= x && px < x + w && py >= y && py < y + h;
        }

        PixelRect inset(int dx, int dy) const
        {
            return {x + dx, y + dy, w - 2 * dx, h - 2 * dy};
        }
    };

    enum class UIFontRole : size_t
    {
        UIRegular = 0,
        UISemiBold = 1,
        UISmall = 2,
        MonoCode = 3,
        MonoSmall = 4,
        Count = 5
    };

    class UIRenderer
    {
    public:
        UIRenderer() = default;
        ~UIRenderer();

        UIRenderer(const UIRenderer &) = delete;
        UIRenderer &operator=(const UIRenderer &) = delete;

        bool init(SDL_Window *window,
                  SDL_Renderer *renderer,
                  const std::string &monoFontPath,
                  const std::string &uiRegularPath,
                  const std::string &uiSemiBoldPath,
                  float dpiScale = 1.0f);

        void shutdown();

        bool isInitialized() const { return initialized_; }
        SDL_Renderer *sdlRenderer() const { return renderer_; }

        void setDpiScale(float scale);
        float dpiScale() const { return dpiScale_; }
        void setZoomScale(float scale);
        float zoomScale() const { return zoomScale_; }
        void setBackdropBlur(const BackdropBlur *blur) { backdropBlur_ = blur; }
        void setJellyField(const JellyField *jf) { jellyField_ = jf; }
        void setFrameSize(int winW, int winH) { frameWinW_ = winW; frameWinH_ = winH; }

        // ── Primitives ──────────────────────────────────────────────────
        void fillSurface(PixelRect r, Color c);
        void fillRect(PixelRect r, Color c);
        void fillRoundedRect(PixelRect r, float radius, Color c);
        void fillRoundedRectGradient(PixelRect r, float radius, Color topCol, Color botCol);
        void drawScrollbar(PixelRect track, float visibleRatio, float scrollRatio, const UITheme &theme, bool hovered = false);
        void drawScrollbarH(PixelRect track, float visibleRatio, float scrollRatio, const UITheme &theme, bool hovered = false);
        void strokeRoundedRect(PixelRect r, float radius, Color c, float thickness = 1.0f);
        void fillCircle(float cx, float cy, float radius, Color c);
        void fillTriangle(SDL_FPoint a, SDL_FPoint b, SDL_FPoint c, Color col);
        void drawLineThick(float x1, float y1, float x2, float y2, float thickness, Color col);
        void drawHairlineH(int x, int y, int w, Color c);
        void drawHairlineV(int x, int y, int h, Color c);
        void drawShadow(PixelRect r, float radius, int spread, uint8_t maxAlpha);
        void drawPlayIcon(PixelRect r, Color c);
        void drawTexture(SDL_Texture *tex, PixelRect dst, Color tint = Color{255, 255, 255, 255});
        void drawFrostedGlassOverlay(int winW, int winH, const UITheme &theme, int grainPct = 40);

        // ── Clipping stack ──────────────────────────────────────────────
        void pushClip(PixelRect r);
        void popClip();

        // ── Transparent Window Corner Masking ───────────────────────────
        void maskRoundedWindowCorners(int winW, int winH, float radius);

        // ── Typography ──────────────────────────────────────────────────
        void drawText(int x, int y, const std::string &utf8, UIFontRole role, Color c, int maxWidth = -1);
        std::pair<int, int> measureText(const std::string &utf8, UIFontRole role);
        int lineHeight(UIFontRole role) const;

    private:
        struct GlyphInfo
        {
            SDL_FRect src{};
            int texW = 0;
            int texH = 0;
            int minX = 0;
            int maxY = 0;
            int advance = 0;
            bool valid = false;
        };

        struct FontSlot
        {
            TTF_Font *font = nullptr;
            SDL_Texture *atlas = nullptr;
            int atlasX = 0;
            int atlasY = 0;
            int atlasRowH = 0;
            int ascent = 0;
            int lineSkip = 16;
            int basePt = 13;
            std::unordered_map<char32_t, GlyphInfo> glyphs;
        };

        static constexpr int ATLAS_W = 512;
        static constexpr int ATLAS_H = 512;

        bool initialized_ = false;
        SDL_Window *window_ = nullptr;
        SDL_Renderer *renderer_ = nullptr;
        std::string monoPath_;
        std::string uiRegularPath_;
        std::string uiSemiBoldPath_;
        float dpiScale_ = 1.0f;
        float zoomScale_ = 1.0f;
        const BackdropBlur *backdropBlur_ = nullptr;
        const JellyField *jellyField_ = nullptr;
        int frameWinW_ = 0;
        int frameWinH_ = 0;

        std::array<FontSlot, static_cast<size_t>(UIFontRole::Count)> fonts_;
        std::vector<SDL_Rect> clipStack_;
        SDL_Texture *circleTex_ = nullptr;
        SDL_Texture *smallCircleTex_ = nullptr;
        SDL_Texture *ringTex_ = nullptr;
        SDL_Texture *playIconTex_ = nullptr;
        SDL_Texture *frostedNoiseTex_ = nullptr;

        bool initCircleTexture();
        bool initSmallCircleTexture();
        bool initRingTexture();
        bool initPlayIconTexture();
        bool initFrostedNoiseTexture();
        bool loadFonts();
        void renderDeformedRect(PixelRect r, Color c, SDL_Texture *tex = nullptr, SDL_FRect uv = SDL_FRect{0, 0, 1, 1});
        void drawTexturedQuad(SDL_Texture *tex, float x, float y, float w, float h, Color tint);
        void closeFonts();
        void clearSlotAtlas(FontSlot &slot);
        bool initSlotAtlas(FontSlot &slot);
        const GlyphInfo *getGlyph(UIFontRole role, char32_t cp);

        static char32_t decodeUTF8(const std::string &s, size_t &i);
    };

} // namespace xterm
