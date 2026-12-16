#include "ui_renderer.hpp"
#include "backdrop_blur.hpp"
#include "jelly_field.hpp"
#include "../theme/theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace xterm
{

    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;
        constexpr int kCornerSegs = 10;

        inline SDL_FColor toSDLFColor(Color c)
        {
            return SDL_FColor{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
        }

        std::vector<SDL_FPoint> buildRoundedRectLoop(float x, float y, float w, float h, float r,
                                                   int segsH = 1, int segsV = 1, bool forceCornerArcs = false)
        {
            std::vector<SDL_FPoint> pts;
            float maxR = std::min(w, h) * 0.5f;
            r = std::clamp(r, 0.0f, maxR);
            segsH = std::max(1, segsH);
            segsV = std::max(1, segsV);

            auto addLineInterior = [&](float x0, float y0, float x1, float y1, int segs)
            {
                for (int i = 1; i < segs; ++i)
                {
                    float t = static_cast<float>(i) / static_cast<float>(segs);
                    pts.push_back({x0 + (x1 - x0) * t, y0 + (y1 - y0) * t});
                }
            };

            if (r < 0.5f && !forceCornerArcs)
            {
                pts.reserve(static_cast<size_t>(2 * (segsH + segsV)));
                pts.push_back({x, y});
                addLineInterior(x, y, x + w, y, segsH);
                pts.push_back({x + w, y});
                addLineInterior(x + w, y, x + w, y + h, segsV);
                pts.push_back({x + w, y + h});
                addLineInterior(x + w, y + h, x, y + h, segsH);
                pts.push_back({x, y + h});
                addLineInterior(x, y + h, x, y, segsV);
                return pts;
            }

            pts.reserve(static_cast<size_t>(4 * (kCornerSegs + 1) + 2 * (segsH + segsV - 2)));

            auto addArc = [&](float cx, float cy, float startAngle, float endAngle)
            {
                for (int i = 0; i <= kCornerSegs; ++i)
                {
                    float t = static_cast<float>(i) / static_cast<float>(kCornerSegs);
                    float a = startAngle + (endAngle - startAngle) * t;
                    pts.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r});
                }
            };

            // Top-left -> Top edge -> Top-right -> Right edge -> Bottom-right -> Bottom edge -> Bottom-left -> Left edge
            addArc(x + r, y + r, kPi, kPi * 1.5f);
            addLineInterior(x + r, y, x + w - r, y, segsH);
            addArc(x + w - r, y + r, kPi * 1.5f, kPi * 2.0f);
            addLineInterior(x + w, y + r, x + w, y + h - r, segsV);
            addArc(x + w - r, y + h - r, 0.0f, kPi * 0.5f);
            addLineInterior(x + w - r, y + h, x + r, y + h, segsH);
            addArc(x + r, y + h - r, kPi * 0.5f, kPi);
            addLineInterior(x, y + h - r, x, y + r, segsV);

            return pts;
        }
    } // namespace

    UIRenderer::~UIRenderer()
    {
        shutdown();
    }

    bool UIRenderer::init(SDL_Window *window,
                          SDL_Renderer *renderer,
                          const std::string &monoFontPath,
                          const std::string &uiRegularPath,
                          const std::string &uiSemiBoldPath,
                          float dpiScale)
    {
        shutdown();

        if (!window || !renderer)
            return false;

        window_ = window;
        renderer_ = renderer;
        monoPath_ = monoFontPath;
        uiRegularPath_ = uiRegularPath.empty() ? monoFontPath : uiRegularPath;
        uiSemiBoldPath_ = uiSemiBoldPath.empty() ? uiRegularPath_ : uiSemiBoldPath;
        dpiScale_ = std::max(1.0f, dpiScale);

        fonts_[static_cast<size_t>(UIFontRole::UIRegular)].basePt = 12;
        fonts_[static_cast<size_t>(UIFontRole::UISemiBold)].basePt = 12;
        fonts_[static_cast<size_t>(UIFontRole::UISmall)].basePt = 11;
        fonts_[static_cast<size_t>(UIFontRole::MonoCode)].basePt = 13;
        fonts_[static_cast<size_t>(UIFontRole::MonoSmall)].basePt = 11;

        if (!loadFonts())
            return false;

        initCircleTexture();
        initSmallCircleTexture();
        initRingTexture();
        initPlayIconTexture();
        initFrostedNoiseTexture();
        initialized_ = true;
        return true;
    }

    void UIRenderer::shutdown()
    {
        const bool doJelly = (jellyField_ && jellyField_->hasActiveSprings());
        if (circleTex_ && !doJelly)
        {
            SDL_DestroyTexture(circleTex_);
            circleTex_ = nullptr;
        }
        if (smallCircleTex_)
        {
            SDL_DestroyTexture(smallCircleTex_);
            smallCircleTex_ = nullptr;
        }
        if (ringTex_)
        {
            SDL_DestroyTexture(ringTex_);
            ringTex_ = nullptr;
        }
        if (playIconTex_)
        {
            SDL_DestroyTexture(playIconTex_);
            playIconTex_ = nullptr;
        }
        if (frostedNoiseTex_)
        {
            SDL_DestroyTexture(frostedNoiseTex_);
            frostedNoiseTex_ = nullptr;
        }
        closeFonts();
        clipStack_.clear();
        window_ = nullptr;
        renderer_ = nullptr;
        initialized_ = false;
    }

    void UIRenderer::setDpiScale(float scale)
    {
        float clamped = std::max(1.0f, scale);
        if (std::abs(clamped - dpiScale_) < 0.01f)
            return;
        dpiScale_ = clamped;
        if (initialized_)
        {
            closeFonts();
            loadFonts();
        }
    }

    void UIRenderer::setZoomScale(float scale)
    {
        float clamped = std::clamp(scale, 0.8f, 1.5f);
        if (std::abs(clamped - zoomScale_) < 0.01f)
            return;
        zoomScale_ = clamped;
        if (initialized_)
        {
            closeFonts();
            loadFonts();
        }
    }

    bool UIRenderer::loadFonts()
    {
        auto openWithFallback = [&](const std::string &primary, int pt) -> TTF_Font *
        {
            float scaledPt = static_cast<float>(std::max(8, static_cast<int>(std::lround(pt * zoomScale_ * dpiScale_))));
            TTF_Font *f = nullptr;
            if (!primary.empty())
                f = TTF_OpenFont(primary.c_str(), scaledPt);
            if (!f && !monoPath_.empty())
                f = TTF_OpenFont(monoPath_.c_str(), scaledPt);
            return f;
        };

        const std::array<std::string, static_cast<size_t>(UIFontRole::Count)> paths = {
            uiRegularPath_,
            uiSemiBoldPath_,
            uiRegularPath_,
            monoPath_,
            monoPath_};

        bool anyLoaded = false;
        for (size_t i = 0; i < fonts_.size(); ++i)
        {
            FontSlot &slot = fonts_[i];
            slot.font = openWithFallback(paths[i], slot.basePt);
            if (slot.font)
            {
                anyLoaded = true;
                slot.ascent = TTF_GetFontAscent(slot.font);
                slot.lineSkip = std::max(1, TTF_GetFontLineSkip(slot.font));
            }
        }
        return anyLoaded;
    }

    void UIRenderer::closeFonts()
    {
        for (auto &slot : fonts_)
        {
            clearSlotAtlas(slot);
            if (slot.font)
            {
                TTF_CloseFont(slot.font);
                slot.font = nullptr;
            }
        }
    }

    void UIRenderer::clearSlotAtlas(FontSlot &slot)
    {
        if (slot.atlas)
        {
            SDL_DestroyTexture(slot.atlas);
            slot.atlas = nullptr;
        }
        slot.atlasX = 0;
        slot.atlasY = 0;
        slot.atlasRowH = 0;
        slot.glyphs.clear();
    }

    bool UIRenderer::initSlotAtlas(FontSlot &slot)
    {
        if (slot.atlas)
            return true;
        slot.atlas = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_STATIC, ATLAS_W, ATLAS_H);
        if (!slot.atlas)
            return false;
        SDL_SetTextureBlendMode(slot.atlas, SDL_BLENDMODE_BLEND);
        slot.atlasX = 0;
        slot.atlasY = 0;
        slot.atlasRowH = 0;
        return true;
    }

    const UIRenderer::GlyphInfo *UIRenderer::getGlyph(UIFontRole role, char32_t cp)
    {
        FontSlot &slot = fonts_[static_cast<size_t>(role)];
        if (!slot.font)
            return nullptr;

        auto it = slot.glyphs.find(cp);
        if (it != slot.glyphs.end())
            return it->second.valid ? &it->second : nullptr;

        if (!initSlotAtlas(slot))
            return nullptr;

        GlyphInfo info{};
        int minx = 0, maxx = 0, miny = 0, maxy = 0, adv = 0;
        if (TTF_GetGlyphMetrics(slot.font, static_cast<Uint32>(cp), &minx, &maxx, &miny, &maxy, &adv))
        {
            info.minX = minx;
            info.maxY = maxy;
            info.advance = adv;
        }
        else
        {
            info.advance = static_cast<int>(slot.basePt * 0.55f * dpiScale_);
        }

        if (cp == U' ')
        {
            info.valid = true;
            slot.glyphs[cp] = info;
            return &slot.glyphs[cp];
        }

        SDL_Surface *surf = TTF_RenderGlyph_Blended(slot.font, static_cast<Uint32>(cp), SDL_Color{255, 255, 255, 255});
        if (!surf)
        {
            slot.glyphs[cp] = info;
            return nullptr;
        }

        SDL_Surface *formatted = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_ARGB8888);
        SDL_DestroySurface(surf);
        if (!formatted)
        {
            slot.glyphs[cp] = info;
            return nullptr;
        }

        if (slot.atlasX + formatted->w > ATLAS_W)
        {
            slot.atlasX = 0;
            slot.atlasY += slot.atlasRowH + 1;
            slot.atlasRowH = 0;
        }

        if (slot.atlasY + formatted->h > ATLAS_H)
        {
            clearSlotAtlas(slot);
            if (!initSlotAtlas(slot))
            {
                SDL_DestroySurface(formatted);
                return nullptr;
            }
        }

        SDL_Rect dstSlot = {slot.atlasX, slot.atlasY, formatted->w, formatted->h};
        SDL_UpdateTexture(slot.atlas, &dstSlot, formatted->pixels, formatted->pitch);

        info.src = SDL_FRect{
            static_cast<float>(dstSlot.x),
            static_cast<float>(dstSlot.y),
            static_cast<float>(dstSlot.w),
            static_cast<float>(dstSlot.h)};
        info.texW = formatted->w;
        info.texH = formatted->h;
        info.valid = true;

        slot.atlasX += formatted->w + 1;
        slot.atlasRowH = std::max(slot.atlasRowH, formatted->h);
        SDL_DestroySurface(formatted);

        slot.glyphs[cp] = info;
        return &slot.glyphs[cp];
    }

    // =========================================================================
    // Primitives
    // =========================================================================

    void UIRenderer::renderDeformedRect(PixelRect r, Color c, SDL_Texture *tex, SDL_FRect uv)
    {
        SDL_FColor sc = toSDLFColor(c);
        float x0 = static_cast<float>(r.x);
        float y0 = static_cast<float>(r.y);
        float x1 = x0 + static_cast<float>(r.w);
        float y1 = y0 + static_cast<float>(r.h);
        auto samplePinned = [&](float px, float py) -> SDL_FPoint
        {
            float dx = jellyField_->sampleX(px, py);
            float dy = jellyField_->sampleY(px, py);
            if (frameWinW_ > 0 && (px <= 0.5f || px >= static_cast<float>(frameWinW_) - 0.5f))
                dx = 0.0f;
            if (frameWinH_ > 0 && (py <= 0.5f || py >= static_cast<float>(frameWinH_) - 0.5f))
                dy = 0.0f;
            return SDL_FPoint{px + dx, py + dy};
        };

        // Global 16px-aligned grid so adjacent panels share identical edge vertices (zero seams/leaks)
        static constexpr float kStep = 16.0f;
        auto buildAxis = [](float a, float b, std::vector<float> &out)
        {
            out.clear();
            out.push_back(a);
            float first = std::floor(a / kStep) * kStep + kStep;
            for (float v = first; v < b - 0.5f; v += kStep)
            {
                if (v > a + 0.5f)
                    out.push_back(v);
            }
            out.push_back(b);
        };

        std::vector<float> xs, ys;
        buildAxis(x0, x1, xs);
        buildAxis(y0, y1, ys);

        const int nx = static_cast<int>(xs.size());
        const int ny = static_cast<int>(ys.size());
        std::vector<SDL_Vertex> verts;
        verts.reserve(static_cast<size_t>(nx * ny));
        for (int iy = 0; iy < ny; ++iy)
        {
            for (int ix = 0; ix < nx; ++ix)
            {
                // UV follows the undeformed position, so a textured mesh is warped with the panel.
                const float tu = (r.w > 0) ? (xs[ix] - x0) / static_cast<float>(r.w) : 0.0f;
                const float tv = (r.h > 0) ? (ys[iy] - y0) / static_cast<float>(r.h) : 0.0f;
                verts.push_back(SDL_Vertex{samplePinned(xs[ix], ys[iy]), sc,
                                           {uv.x + tu * uv.w, uv.y + tv * uv.h}});
            }
        }
        std::vector<int> indices;
        indices.reserve(static_cast<size_t>((nx - 1) * (ny - 1) * 6));
        for (int iy = 0; iy < ny - 1; ++iy)
        {
            for (int ix = 0; ix < nx - 1; ++ix)
            {
                int v00 = iy * nx + ix;
                int v10 = v00 + 1;
                int v01 = (iy + 1) * nx + ix;
                int v11 = v01 + 1;
                indices.push_back(v00);
                indices.push_back(v10);
                indices.push_back(v01);
                indices.push_back(v10);
                indices.push_back(v11);
                indices.push_back(v01);
            }
        }
        SDL_RenderGeometry(renderer_, tex, verts.data(), static_cast<int>(verts.size()),
                           indices.data(), static_cast<int>(indices.size()));
    }

    void UIRenderer::fillSurface(PixelRect r, Color c)
    {
        if (!renderer_ || r.empty())
            return;
        const bool doJelly = (jellyField_ && jellyField_->hasActiveSprings());
        if (backdropBlur_ && backdropBlur_->isActive() && window_ && frameWinW_ > 0 && frameWinH_ > 0)
        {
            // While jelly springs move, panels are deformed quads sharing a global vertex grid over the
            // full-window backdrop already drawn by Renderer::render. An undeformed per-panel backdrop
            // rect here would not follow the deformation and would tear/leak at the edges.
            if (!doJelly)
            {
                backdropBlur_->renderBackdropRect(window_, frameWinW_, frameWinH_, r.x, r.y, r.w, r.h);
            }
            else
            {
                // Overlays (Settings) sit on top of already-drawn panels. Lay the opaque frosted base
                // on the same deformed mesh as the tint, so nothing underneath leaks or stacks colour.
                SDL_Texture *bt = nullptr;
                SDL_FRect uv{};
                if (backdropBlur_->backdropSource(window_, frameWinW_, frameWinH_, r.x, r.y, r.w, r.h, bt, uv))
                    renderDeformedRect(r, Color{255, 255, 255, 255}, bt, uv);
            }
            SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        }
        else
        {
            SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
        }
        if (doJelly)
        {
            renderDeformedRect(r, c);
        }
        else
        {
            SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
            SDL_FRect sr{static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h)};
            SDL_RenderFillRect(renderer_, &sr);
        }
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    }

    void UIRenderer::fillRect(PixelRect r, Color c)
    {
        if (!renderer_ || r.empty() || c.a == 0)
            return;
        if (jellyField_ && jellyField_->hasActiveSprings())
        {
            renderDeformedRect(r, c);
            return;
        }
        SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
        SDL_FRect sr{static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h)};
        SDL_RenderFillRect(renderer_, &sr);
    }

    void UIRenderer::fillRoundedRect(PixelRect r, float radius, Color c)
    {
        if (!renderer_ || r.empty() || c.a == 0)
            return;
        float rad = std::clamp(radius, 0.0f, std::min(static_cast<float>(r.w), static_cast<float>(r.h)) * 0.5f);
        if (rad < 0.75f)
        {
            fillRect(r, c);
            return;
        }

        const bool doJelly = (jellyField_ && jellyField_->hasActiveSprings());
        if (circleTex_ && !doJelly)
        {
            const float x = static_cast<float>(r.x);
            const float y = static_cast<float>(r.y);
            const float w = static_cast<float>(r.w);
            const float h = static_cast<float>(r.h);

            SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
            SDL_FRect centerStrip{x + rad, y, std::max(0.0f, w - 2.0f * rad), h};
            SDL_FRect leftStrip{x, y + rad, rad, std::max(0.0f, h - 2.0f * rad)};
            SDL_FRect rightStrip{x + w - rad, y + rad, rad, std::max(0.0f, h - 2.0f * rad)};
            if (centerStrip.w > 0.0f)
                SDL_RenderFillRect(renderer_, &centerStrip);
            if (leftStrip.h > 0.0f)
                SDL_RenderFillRect(renderer_, &leftStrip);
            if (rightStrip.h > 0.0f)
                SDL_RenderFillRect(renderer_, &rightStrip);

            SDL_SetTextureColorMod(circleTex_, c.r, c.g, c.b);
            SDL_SetTextureAlphaMod(circleTex_, c.a);

            static constexpr SDL_FRect srcTL{0.0f, 0.0f, 32.0f, 32.0f};
            static constexpr SDL_FRect srcTR{32.0f, 0.0f, 32.0f, 32.0f};
            static constexpr SDL_FRect srcBL{0.0f, 32.0f, 32.0f, 32.0f};
            static constexpr SDL_FRect srcBR{32.0f, 32.0f, 32.0f, 32.0f};

            SDL_FRect dstTL{x, y, rad, rad};
            SDL_FRect dstTR{x + w - rad, y, rad, rad};
            SDL_FRect dstBL{x, y + h - rad, rad, rad};
            SDL_FRect dstBR{x + w - rad, y + h - rad, rad, rad};

            SDL_RenderTexture(renderer_, circleTex_, &srcTL, &dstTL);
            SDL_RenderTexture(renderer_, circleTex_, &srcTR, &dstTR);
            SDL_RenderTexture(renderer_, circleTex_, &srcBL, &dstBL);
            SDL_RenderTexture(renderer_, circleTex_, &srcBR, &dstBR);
            return;
        }

        const int segsH = doJelly ? std::clamp(r.w / 10, 1, 96) : 1;
        const int segsV = doJelly ? std::clamp(r.h / 10, 1, 96) : 1;
        auto loop = buildRoundedRectLoop(
            static_cast<float>(r.x), static_cast<float>(r.y),
            static_cast<float>(r.w), static_cast<float>(r.h), rad,
            segsH, segsV);

        const SDL_FColor sc = toSDLFColor(c);
        const float cx = r.x + r.w * 0.5f;
        const float cy = r.y + r.h * 0.5f;

        std::vector<SDL_Vertex> verts;
        verts.reserve(loop.size() + 1);
        float cdx = doJelly ? jellyField_->sampleX(cx, cy) : 0.0f;
        float cdy = doJelly ? jellyField_->sampleY(cx, cy) : 0.0f;
        verts.push_back(SDL_Vertex{{cx + cdx, cy + cdy}, sc, {0.0f, 0.0f}});
        for (const auto &p : loop)
        {
            float pdx = doJelly ? jellyField_->sampleX(p.x, p.y) : 0.0f;
            float pdy = doJelly ? jellyField_->sampleY(p.x, p.y) : 0.0f;
            verts.push_back(SDL_Vertex{{p.x + pdx, p.y + pdy}, sc, {0.0f, 0.0f}});
        }

        std::vector<int> indices;
        indices.reserve(loop.size() * 3);
        const int n = static_cast<int>(loop.size());
        for (int i = 0; i < n; ++i)
        {
            indices.push_back(0);
            indices.push_back(1 + i);
            indices.push_back(1 + ((i + 1) % n));
        }

        SDL_RenderGeometry(renderer_, nullptr,
                           verts.data(), static_cast<int>(verts.size()),
                           indices.data(), static_cast<int>(indices.size()));
    }

    void UIRenderer::fillRoundedRectGradient(PixelRect r, float radius, Color topCol, Color botCol)
    {
        if (!renderer_ || r.empty() || (topCol.a == 0 && botCol.a == 0))
            return;

        float rad = std::clamp(radius, 0.0f, std::min(static_cast<float>(r.w), static_cast<float>(r.h)) * 0.5f);
        const float x = static_cast<float>(r.x);
        const float y = static_cast<float>(r.y);
        const float w = static_cast<float>(r.w);
        const float h = static_cast<float>(r.h);

        auto drawVGradQuad = [&](float qx, float qy, float qw, float qh, Color cTop, Color cBot)
        {
            if (qw <= 0.0f || qh <= 0.0f)
                return;
            const SDL_FColor st = toSDLFColor(cTop);
            const SDL_FColor sb = toSDLFColor(cBot);
            std::array<SDL_Vertex, 4> v = {
                SDL_Vertex{{qx, qy}, st, {0.0f, 0.0f}},
                SDL_Vertex{{qx + qw, qy}, st, {0.0f, 0.0f}},
                SDL_Vertex{{qx + qw, qy + qh}, sb, {0.0f, 0.0f}},
                SDL_Vertex{{qx, qy + qh}, sb, {0.0f, 0.0f}}};
            static constexpr std::array<int, 6> idx = {0, 1, 2, 0, 2, 3};
            SDL_RenderGeometry(renderer_, nullptr, v.data(), 4, idx.data(), 6);
        };

        if (jellyField_ && jellyField_->hasActiveSprings())
        {
            const int segsH = std::clamp(r.w / 10, 1, 96);
            const int segsV = std::clamp(r.h / 10, 1, 96);
            auto loop = buildRoundedRectLoop(x, y, w, h, rad, segsH, segsV);
            if (!loop.empty())
            {
                const float cx = x + w * 0.5f;
                const float cy = y + h * 0.5f;
                Color midCol = Color::lerp(topCol, botCol, 0.5f);
                std::vector<SDL_Vertex> verts;
                verts.reserve(loop.size() + 1);
                verts.push_back(SDL_Vertex{{cx + jellyField_->sampleX(cx, cy), cy + jellyField_->sampleY(cx, cy)}, toSDLFColor(midCol), {0.0f, 0.0f}});
                for (const auto &p : loop)
                {
                    float frac = std::clamp((p.y - y) / std::max(1.0f, h), 0.0f, 1.0f);
                    SDL_FColor pc = toSDLFColor(Color::lerp(topCol, botCol, frac));
                    verts.push_back(SDL_Vertex{{p.x + jellyField_->sampleX(p.x, p.y), p.y + jellyField_->sampleY(p.x, p.y)}, pc, {0.0f, 0.0f}});
                }
                std::vector<int> indices;
                indices.reserve(loop.size() * 3);
                const int n = static_cast<int>(loop.size());
                for (int i = 0; i < n; ++i)
                {
                    indices.push_back(0);
                    indices.push_back(1 + i);
                    indices.push_back(1 + ((i + 1) % n));
                }
                SDL_RenderGeometry(renderer_, nullptr, verts.data(), static_cast<int>(verts.size()), indices.data(), static_cast<int>(indices.size()));
                return;
            }
        }

        if (rad < 0.75f || !circleTex_)
        {
            drawVGradQuad(x, y, w, h, topCol, botCol);
            return;
        }

        const float tTop = rad / std::max(1.0f, h);
        const float tBot = 1.0f - tTop;
        Color sideTop = Color::lerp(topCol, botCol, tTop);
        Color sideBot = Color::lerp(topCol, botCol, tBot);

        drawVGradQuad(x + rad, y, std::max(0.0f, w - 2.0f * rad), h, topCol, botCol);
        drawVGradQuad(x, y + rad, rad, std::max(0.0f, h - 2.0f * rad), sideTop, sideBot);
        drawVGradQuad(x + w - rad, y + rad, rad, std::max(0.0f, h - 2.0f * rad), sideTop, sideBot);

        static constexpr SDL_FRect srcTL{0.0f, 0.0f, 32.0f, 32.0f};
        static constexpr SDL_FRect srcTR{32.0f, 0.0f, 32.0f, 32.0f};
        static constexpr SDL_FRect srcBL{0.0f, 32.0f, 32.0f, 32.0f};
        static constexpr SDL_FRect srcBR{32.0f, 32.0f, 32.0f, 32.0f};

        SDL_SetTextureColorMod(circleTex_, topCol.r, topCol.g, topCol.b);
        SDL_SetTextureAlphaMod(circleTex_, topCol.a);
        SDL_FRect dstTL{x, y, rad, rad};
        SDL_FRect dstTR{x + w - rad, y, rad, rad};
        SDL_RenderTexture(renderer_, circleTex_, &srcTL, &dstTL);
        SDL_RenderTexture(renderer_, circleTex_, &srcTR, &dstTR);

        SDL_SetTextureColorMod(circleTex_, botCol.r, botCol.g, botCol.b);
        SDL_SetTextureAlphaMod(circleTex_, botCol.a);
        SDL_FRect dstBL{x, y + h - rad, rad, rad};
        SDL_FRect dstBR{x + w - rad, y + h - rad, rad, rad};
        SDL_RenderTexture(renderer_, circleTex_, &srcBL, &dstBL);
        SDL_RenderTexture(renderer_, circleTex_, &srcBR, &dstBR);
    }

    void UIRenderer::drawScrollbar(PixelRect track, float visibleRatio, float scrollRatio, const UITheme &theme, bool hovered)
    {
        if (!renderer_ || track.empty() || visibleRatio >= 1.0f)
            return;

        if (theme.controls.scrollbarTrack.a > 0)
            fillRect(track, theme.controls.scrollbarTrack);

        const int padX = std::max(1, (track.w - 6) / 2);
        const int thumbW = std::min(6, std::max(3, track.w - 2));
        const int availH = std::max(1, track.h - 8);
        const int thumbH = std::clamp(static_cast<int>(availH * visibleRatio), 24, availH);
        const float clampedScroll = std::clamp(scrollRatio, 0.0f, 1.0f);
        const int thumbY = track.y + 4 + static_cast<int>((availH - thumbH) * clampedScroll);

        Color base = hovered ? theme.controls.scrollbarThumbHover : theme.controls.scrollbarThumb;
        Color topC = Color::lerp(base, theme.text.accent, hovered ? 0.35f : 0.18f);
        Color botC = Color::lerp(base, theme.surfaces.windowBackdrop, 0.25f);
        PixelRect thumb{track.x + padX, thumbY, thumbW, thumbH};
        fillRoundedRectGradient(thumb, static_cast<float>(thumbW) * 0.5f, topC, botC);
    }

    void UIRenderer::drawScrollbarH(PixelRect track, float visibleRatio, float scrollRatio, const UITheme &theme, bool hovered)
    {
        if (!renderer_ || track.empty() || visibleRatio >= 1.0f)
            return;

        if (theme.controls.scrollbarTrack.a > 0)
            fillRect(track, theme.controls.scrollbarTrack);

        const int padY = std::max(1, (track.h - 6) / 2);
        const int thumbH = std::min(6, std::max(3, track.h - 2));
        const int availW = std::max(1, track.w - 8);
        const int thumbW = std::clamp(static_cast<int>(availW * visibleRatio), 24, availW);
        const float clampedScroll = std::clamp(scrollRatio, 0.0f, 1.0f);
        const int thumbX = track.x + 4 + static_cast<int>((availW - thumbW) * clampedScroll);

        Color base = hovered ? theme.controls.scrollbarThumbHover : theme.controls.scrollbarThumb;
        Color topC = Color::lerp(base, theme.text.accent, hovered ? 0.35f : 0.18f);
        Color botC = Color::lerp(base, theme.surfaces.windowBackdrop, 0.25f);
        PixelRect thumb{thumbX, track.y + padY, thumbW, thumbH};
        fillRoundedRectGradient(thumb, static_cast<float>(thumbH) * 0.5f, topC, botC);
    }

    void UIRenderer::strokeRoundedRect(PixelRect r, float radius, Color c, float thickness)
    {
        if (!renderer_ || r.empty() || c.a == 0 || thickness <= 0.0f)
            return;

        const bool doJelly = (jellyField_ && jellyField_->hasActiveSprings());
        float rad = std::clamp(radius, 0.0f, std::min(static_cast<float>(r.w), static_cast<float>(r.h)) * 0.5f);
        if (!doJelly && rad < 0.75f && thickness <= 1.1f)
        {
            SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
            SDL_FRect sr{static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h)};
            SDL_RenderRect(renderer_, &sr);
            return;
        }

        float outerX = static_cast<float>(r.x);
        float outerY = static_cast<float>(r.y);
        float outerW = static_cast<float>(r.w);
        float outerH = static_cast<float>(r.h);

        float innerX = outerX + thickness;
        float innerY = outerY + thickness;
        float innerW = std::max(0.0f, outerW - 2.0f * thickness);
        float innerH = std::max(0.0f, outerH - 2.0f * thickness);

        const int segsH = doJelly ? std::clamp(r.w / 10, 1, 96) : 1;
        const int segsV = doJelly ? std::clamp(r.h / 10, 1, 96) : 1;
        const bool useArcs = (rad >= 0.5f);
        auto outer = buildRoundedRectLoop(outerX, outerY, outerW, outerH, rad, segsH, segsV, useArcs);
        auto inner = buildRoundedRectLoop(innerX, innerY, innerW, innerH, std::max(0.0f, rad - thickness), segsH, segsV, useArcs);
        if (outer.size() != inner.size() || outer.empty())
            return;

        const SDL_FColor sc = toSDLFColor(c);
        const int n = static_cast<int>(outer.size());
        std::vector<SDL_Vertex> verts;
        verts.reserve(n * 2);
        for (int i = 0; i < n; ++i)
        {
            SDL_FPoint po = outer[i];
            SDL_FPoint pi = inner[i];
            if (doJelly)
            {
                float ox = jellyField_->sampleX(po.x, po.y);
                float oy = jellyField_->sampleY(po.x, po.y);
                float ix = jellyField_->sampleX(pi.x, pi.y);
                float iy = jellyField_->sampleY(pi.x, pi.y);
                po.x += ox;
                po.y += oy;
                pi.x += ix;
                pi.y += iy;
            }
            verts.push_back(SDL_Vertex{po, sc, {0.0f, 0.0f}});
            verts.push_back(SDL_Vertex{pi, sc, {0.0f, 0.0f}});
        }

        std::vector<int> indices;
        indices.reserve(n * 6);
        for (int i = 0; i < n; ++i)
        {
            int next = (i + 1) % n;
            int o0 = i * 2;
            int i0 = i * 2 + 1;
            int o1 = next * 2;
            int i1 = next * 2 + 1;

            indices.push_back(o0);
            indices.push_back(o1);
            indices.push_back(i0);

            indices.push_back(i0);
            indices.push_back(o1);
            indices.push_back(i1);
        }

        SDL_RenderGeometry(renderer_, nullptr,
                           verts.data(), static_cast<int>(verts.size()),
                           indices.data(), static_cast<int>(indices.size()));
    }

    bool UIRenderer::initCircleTexture()
    {
        const bool doJelly = (jellyField_ && jellyField_->hasActiveSprings());
        if (circleTex_ && !doJelly)
            return true;
        constexpr int size = 64;
        circleTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_STATIC, size, size);
        if (!circleTex_)
            return false;
        SDL_SetTextureBlendMode(circleTex_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(circleTex_, SDL_SCALEMODE_LINEAR);

        std::vector<Uint32> pixels(size * size, 0);
        const float center = (size - 1) * 0.5f;
        const float radius = 31.0f;
        const float feather = 1.2f;

        for (int py = 0; py < size; ++py)
        {
            for (int px = 0; px < size; ++px)
            {
                float dx = static_cast<float>(px) - center;
                float dy = static_cast<float>(py) - center;
                float dist = std::sqrt(dx * dx + dy * dy);
                float t = std::clamp((radius + feather * 0.5f - dist) / feather, 0.0f, 1.0f);
                float smooth = t * t * (3.0f - 2.0f * t);
                Uint8 a = static_cast<Uint8>(std::lround(smooth * 255.0f));
                pixels[static_cast<size_t>(py) * size + px] =
                    (static_cast<Uint32>(a) << 24) | 0x00FFFFFFu;
            }
        }
        SDL_UpdateTexture(circleTex_, nullptr, pixels.data(), size * static_cast<int>(sizeof(Uint32)));
        return true;
    }

    bool UIRenderer::initSmallCircleTexture()
    {
        if (smallCircleTex_)
            return true;
        constexpr int size = 28;
        smallCircleTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                            SDL_TEXTUREACCESS_STATIC, size, size);
        if (!smallCircleTex_)
            return false;
        SDL_SetTextureBlendMode(smallCircleTex_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(smallCircleTex_, SDL_SCALEMODE_LINEAR);

        std::vector<Uint32> pixels(size * size, 0);
        const float center = (size - 1) * 0.5f;
        const float radius = 12.2f;
        const float feather = 2.0f;

        for (int py = 0; py < size; ++py)
        {
            for (int px = 0; px < size; ++px)
            {
                float dx = static_cast<float>(px) - center;
                float dy = static_cast<float>(py) - center;
                float dist = std::sqrt(dx * dx + dy * dy);
                float t = std::clamp((radius + feather * 0.5f - dist) / feather, 0.0f, 1.0f);
                float smooth = t * t * (3.0f - 2.0f * t);
                Uint8 a = static_cast<Uint8>(std::lround(smooth * 255.0f));
                pixels[static_cast<size_t>(py) * size + px] =
                    (static_cast<Uint32>(a) << 24) | 0x00FFFFFFu;
            }
        }
        SDL_UpdateTexture(smallCircleTex_, nullptr, pixels.data(), size * static_cast<int>(sizeof(Uint32)));
        return true;
    }

    bool UIRenderer::initRingTexture()
    {
        return true;
    }

    bool UIRenderer::initPlayIconTexture()
    {
        if (!renderer_)
            return false;
        constexpr int size = 64;
        playIconTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STATIC, size, size);
        if (!playIconTex_)
            return false;
        SDL_SetTextureBlendMode(playIconTex_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(playIconTex_, SDL_SCALEMODE_LINEAR);

        auto segDist = [](float px, float py, float ax, float ay, float bx, float by) -> float
        {
            float vx = bx - ax, vy = by - ay;
            float wx = px - ax, wy = py - ay;
            float lenSq = vx * vx + vy * vy;
            float t = (lenSq > 0.0f) ? std::clamp((wx * vx + wy * vy) / lenSq, 0.0f, 1.0f) : 0.0f;
            float dx = px - (ax + t * vx);
            float dy = py - (ay + t * vy);
            return std::sqrt(dx * dx + dy * dy);
        };

        std::vector<Uint32> pixels(size * size, 0);
        constexpr float ax = 18.0f, ay = 12.0f;
        constexpr float bx = 50.0f, by = 32.0f;
        constexpr float cx = 18.0f, cy = 52.0f;
        constexpr float halfStroke = 2.4f;
        constexpr float feather = 2.2f;

        for (int py = 0; py < size; ++py)
        {
            for (int px = 0; px < size; ++px)
            {
                float fx = static_cast<float>(px) + 0.5f;
                float fy = static_cast<float>(py) + 0.5f;
                float d1 = segDist(fx, fy, ax, ay, bx, by);
                float d2 = segDist(fx, fy, bx, by, cx, cy);
                float d3 = segDist(fx, fy, cx, cy, ax, ay);
                float d = std::min({d1, d2, d3});
                float t = std::clamp((halfStroke + feather * 0.5f - d) / feather, 0.0f, 1.0f);
                float smooth = t * t * (3.0f - 2.0f * t);
                Uint8 a = static_cast<Uint8>(std::lround(smooth * 255.0f));
                pixels[static_cast<size_t>(py) * size + px] =
                    (static_cast<Uint32>(a) << 24) | 0x00FFFFFFu;
            }
        }
        SDL_UpdateTexture(playIconTex_, nullptr, pixels.data(), size * static_cast<int>(sizeof(Uint32)));
        return true;
    }

    bool UIRenderer::initFrostedNoiseTexture()
    {
        if (!renderer_)
            return false;
        constexpr int size = 128;
        frostedNoiseTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                             SDL_TEXTUREACCESS_STATIC, size, size);
        if (!frostedNoiseTex_)
            return false;
        SDL_SetTextureBlendMode(frostedNoiseTex_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(frostedNoiseTex_, SDL_SCALEMODE_NEAREST);

        std::vector<Uint32> pixels(size * size, 0);
        Uint32 state = 0x9E3779B9u;
        for (int i = 0; i < size * size; ++i)
        {
            state = state * 1664525u + 1013904223u;
            Uint8 lum = static_cast<Uint8>(185 + ((state >> 24) % 70));
            Uint8 a = static_cast<Uint8>(10 + ((state >> 16) % 13));
            pixels[static_cast<size_t>(i)] =
                (static_cast<Uint32>(a) << 24) |
                (static_cast<Uint32>(lum) << 16) |
                (static_cast<Uint32>(lum) << 8) |
                static_cast<Uint32>(lum);
        }
        SDL_UpdateTexture(frostedNoiseTex_, nullptr, pixels.data(), size * static_cast<int>(sizeof(Uint32)));
        return true;
    }

    void UIRenderer::drawTexturedQuad(SDL_Texture *tex, float x, float y, float w, float h, Color tint)
    {
        if (!renderer_ || !tex || w <= 0.0f || h <= 0.0f || tint.a == 0)
            return;
        if (jellyField_ && jellyField_->hasActiveSprings())
        {
            const SDL_FColor sc = toSDLFColor(tint);
            const float x1 = x + w;
            const float y1 = y + h;
            SDL_Vertex verts[4] = {
                SDL_Vertex{{x + jellyField_->sampleX(x, y), y + jellyField_->sampleY(x, y)}, sc, {0.0f, 0.0f}},
                SDL_Vertex{{x1 + jellyField_->sampleX(x1, y), y + jellyField_->sampleY(x1, y)}, sc, {1.0f, 0.0f}},
                SDL_Vertex{{x1 + jellyField_->sampleX(x1, y1), y1 + jellyField_->sampleY(x1, y1)}, sc, {1.0f, 1.0f}},
                SDL_Vertex{{x + jellyField_->sampleX(x, y1), y1 + jellyField_->sampleY(x, y1)}, sc, {0.0f, 1.0f}}};
            static constexpr int idx[6] = {0, 1, 2, 0, 2, 3};
            SDL_RenderGeometry(renderer_, tex, verts, 4, idx, 6);
            return;
        }
        SDL_SetTextureColorMod(tex, tint.r, tint.g, tint.b);
        SDL_SetTextureAlphaMod(tex, tint.a);
        SDL_FRect dst{x, y, w, h};
        SDL_RenderTexture(renderer_, tex, nullptr, &dst);
    }

    void UIRenderer::drawTexture(SDL_Texture *tex, PixelRect dst, Color tint)
    {
        if (dst.empty())
            return;
        drawTexturedQuad(tex, static_cast<float>(dst.x), static_cast<float>(dst.y),
                         static_cast<float>(dst.w), static_cast<float>(dst.h), tint);
    }

    void UIRenderer::drawPlayIcon(PixelRect r, Color c)
    {
        if (!playIconTex_ || r.empty() || c.a == 0)
            return;
        drawTexture(playIconTex_, r, c);
    }

    void UIRenderer::drawFrostedGlassOverlay(int winW, int winH, const UITheme &theme, int grainPct)
    {
        if (!renderer_ || !theme.isDark || winW <= 0 || winH <= 0)
            return;
        if (theme.surfaces.editorBg.a == 0)
            return;

        const float alphaScale = static_cast<float>(theme.surfaces.editorBg.a) / 255.0f;
        const float w = static_cast<float>(winW);
        const float h = static_cast<float>(winH);

        // 1. Soft multi-point ambient slate-blue frosted light sheen
        const SDL_FColor cTopLeft{120.0f / 255.0f, 165.0f / 255.0f, 225.0f / 255.0f, (16.0f / 255.0f) * alphaScale};
        const SDL_FColor cBotMid{145.0f / 255.0f, 185.0f / 255.0f, 235.0f / 255.0f, (22.0f / 255.0f) * alphaScale};
        const SDL_FColor cClear{0.0f, 0.0f, 0.0f, 0.0f};

        SDL_Vertex verts[5] = {
            {{0.0f, 0.0f}, cTopLeft, {0.0f, 0.0f}},
            {{w, 0.0f}, cClear, {0.0f, 0.0f}},
            {{w, h}, cClear, {0.0f, 0.0f}},
            {{0.0f, h}, cTopLeft, {0.0f, 0.0f}},
            {{w * 0.42f, h * 0.68f}, cBotMid, {0.0f, 0.0f}}};
        static constexpr int indices[12] = {0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4};
        SDL_RenderGeometry(renderer_, nullptr, verts, 5, indices, 12);

        // 2. Subtle top specular glass sheen
        const SDL_FColor topSpec{1.0f, 1.0f, 1.0f, (10.0f / 255.0f) * alphaScale};
        SDL_Vertex sheen[4] = {
            {{0.0f, 0.0f}, topSpec, {0.0f, 0.0f}},
            {{w, 0.0f}, topSpec, {0.0f, 0.0f}},
            {{w, std::min(48.0f, h)}, cClear, {0.0f, 0.0f}},
            {{0.0f, std::min(48.0f, h)}, cClear, {0.0f, 0.0f}}};
        static constexpr int sheenIdx[6] = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(renderer_, nullptr, sheen, 4, sheenIdx, 6);
        drawHairlineH(0, 0, winW, Color{255, 255, 255, static_cast<uint8_t>(std::lround(18.0f * alphaScale))});

        // 3. Subtle 128x128 frosted grain (single tiled draw call)
        if (frostedNoiseTex_ && grainPct > 0)
        {
            Uint8 noiseAlpha = static_cast<Uint8>(std::clamp(static_cast<int>(std::lround(((grainPct * 160) / 100) * alphaScale)), 0, 255));
            SDL_SetTextureColorMod(frostedNoiseTex_, 255, 255, 255);
            SDL_SetTextureAlphaMod(frostedNoiseTex_, noiseAlpha);
            SDL_FRect dst{0.0f, 0.0f, w, h};
            SDL_RenderTextureTiled(renderer_, frostedNoiseTex_, nullptr, 1.0f, &dst);
        }
    }

    void UIRenderer::maskRoundedWindowCorners(int winW, int winH, float radius)
    {
        if (!renderer_ || !circleTex_ || radius <= 0.5f || winW <= 0 || winH <= 0)
            return;

        static const SDL_BlendMode maskBlend = SDL_ComposeCustomBlendMode(
            SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
            SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);

        SDL_SetTextureBlendMode(circleTex_, maskBlend);
        SDL_SetTextureColorMod(circleTex_, 255, 255, 255);
        SDL_SetTextureAlphaMod(circleTex_, 255);

        const float w = static_cast<float>(winW);
        const float h = static_cast<float>(winH);
        const float rad = std::clamp(radius, 0.0f, std::min(w, h) * 0.5f);

        static constexpr SDL_FRect srcTL{0.0f, 0.0f, 32.0f, 32.0f};
        static constexpr SDL_FRect srcTR{32.0f, 0.0f, 32.0f, 32.0f};
        static constexpr SDL_FRect srcBL{0.0f, 32.0f, 32.0f, 32.0f};
        static constexpr SDL_FRect srcBR{32.0f, 32.0f, 32.0f, 32.0f};

        SDL_FRect dstTL{0.0f, 0.0f, rad, rad};
        SDL_FRect dstTR{w - rad, 0.0f, rad, rad};
        SDL_FRect dstBL{0.0f, h - rad, rad, rad};
        SDL_FRect dstBR{w - rad, h - rad, rad, rad};

        SDL_RenderTexture(renderer_, circleTex_, &srcTL, &dstTL);
        SDL_RenderTexture(renderer_, circleTex_, &srcTR, &dstTR);
        SDL_RenderTexture(renderer_, circleTex_, &srcBL, &dstBL);
        SDL_RenderTexture(renderer_, circleTex_, &srcBR, &dstBR);

        SDL_SetTextureBlendMode(circleTex_, SDL_BLENDMODE_BLEND);
    }

    void UIRenderer::fillCircle(float cx, float cy, float radius, Color c)
    {
        if (!renderer_ || radius <= 0.0f || c.a == 0)
            return;

        SDL_Texture *tex = (radius <= 10.0f && smallCircleTex_) ? smallCircleTex_ : circleTex_;
        if (tex)
        {
            drawTexturedQuad(tex, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, c);
            return;
        }

        constexpr int segs = 24;
        const SDL_FColor sc = toSDLFColor(c);
        const bool doJelly = (jellyField_ && jellyField_->hasActiveSprings());
        std::vector<SDL_Vertex> verts;
        verts.reserve(segs + 1);
        float cdx = doJelly ? jellyField_->sampleX(cx, cy) : 0.0f;
        float cdy = doJelly ? jellyField_->sampleY(cx, cy) : 0.0f;
        verts.push_back(SDL_Vertex{{cx + cdx, cy + cdy}, sc, {0.0f, 0.0f}});
        for (int i = 0; i < segs; ++i)
        {
            float a = (2.0f * kPi * i) / segs;
            float px = cx + std::cos(a) * radius;
            float py = cy + std::sin(a) * radius;
            float pdx = doJelly ? jellyField_->sampleX(px, py) : 0.0f;
            float pdy = doJelly ? jellyField_->sampleY(px, py) : 0.0f;
            verts.push_back(SDL_Vertex{{px + pdx, py + pdy}, sc, {0.0f, 0.0f}});
        }

        std::vector<int> indices;
        indices.reserve(segs * 3);
        for (int i = 0; i < segs; ++i)
        {
            indices.push_back(0);
            indices.push_back(1 + i);
            indices.push_back(1 + ((i + 1) % segs));
        }

        SDL_RenderGeometry(renderer_, nullptr,
                           verts.data(), static_cast<int>(verts.size()),
                           indices.data(), static_cast<int>(indices.size()));
    }

    void UIRenderer::fillTriangle(SDL_FPoint a, SDL_FPoint b, SDL_FPoint c, Color col)
    {
        if (!renderer_ || col.a == 0)
            return;
        if (jellyField_ && jellyField_->hasActiveSprings())
        {
            auto deformPt = [&](SDL_FPoint &p)
            {
                float dx = jellyField_->sampleX(p.x, p.y);
                float dy = jellyField_->sampleY(p.x, p.y);
                p.x += dx;
                p.y += dy;
            };
            deformPt(a);
            deformPt(b);
            deformPt(c);
        }
        const SDL_FColor sc = toSDLFColor(col);
        std::array<SDL_Vertex, 3> verts = {
            SDL_Vertex{a, sc, {0.0f, 0.0f}},
            SDL_Vertex{b, sc, {0.0f, 0.0f}},
            SDL_Vertex{c, sc, {0.0f, 0.0f}}};
        SDL_RenderGeometry(renderer_, nullptr, verts.data(), 3, nullptr, 0);
    }

    void UIRenderer::drawLineThick(float x1, float y1, float x2, float y2, float thickness, Color col)
    {
        if (!renderer_ || col.a == 0 || thickness <= 0.0f)
            return;
        float dx = x2 - x1;
        float dy = y2 - y1;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.001f)
            return;
        float nx = (-dy / len) * (thickness * 0.5f);
        float ny = (dx / len) * (thickness * 0.5f);

        const SDL_FColor sc = toSDLFColor(col);
        if (jellyField_ && jellyField_->hasActiveSprings())
        {
            const int segs = std::clamp(static_cast<int>(std::ceil(len / 10.0f)), 1, 128);
            std::vector<SDL_Vertex> verts(static_cast<size_t>((segs + 1) * 2));
            std::vector<int> indices(static_cast<size_t>(segs * 6));
            for (int i = 0; i <= segs; ++i)
            {
                float t = static_cast<float>(i) / static_cast<float>(segs);
                float px = x1 + dx * t;
                float py = y1 + dy * t;
                float jx = jellyField_->sampleX(px, py);
                float jy = jellyField_->sampleY(px, py);
                verts[i * 2] = SDL_Vertex{{px + jx + nx, py + jy + ny}, sc, {0.0f, 0.0f}};
                verts[i * 2 + 1] = SDL_Vertex{{px + jx - nx, py + jy - ny}, sc, {0.0f, 0.0f}};
            }
            for (int i = 0; i < segs; ++i)
            {
                int b = i * 2;
                indices[i * 6 + 0] = b;
                indices[i * 6 + 1] = b + 2;
                indices[i * 6 + 2] = b + 1;
                indices[i * 6 + 3] = b + 2;
                indices[i * 6 + 4] = b + 3;
                indices[i * 6 + 5] = b + 1;
            }
            SDL_RenderGeometry(renderer_, nullptr, verts.data(), (segs + 1) * 2, indices.data(), segs * 6);
            return;
        }

        std::array<SDL_Vertex, 4> verts = {
            SDL_Vertex{{x1 + nx, y1 + ny}, sc, {0.0f, 0.0f}},
            SDL_Vertex{{x2 + nx, y2 + ny}, sc, {0.0f, 0.0f}},
            SDL_Vertex{{x2 - nx, y2 - ny}, sc, {0.0f, 0.0f}},
            SDL_Vertex{{x1 - nx, y1 - ny}, sc, {0.0f, 0.0f}}};
        static constexpr std::array<int, 6> idx = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(renderer_, nullptr, verts.data(), 4, idx.data(), 6);
    }

    void UIRenderer::drawHairlineH(int x, int y, int w, Color c)
    {
        if (!renderer_ || w <= 0 || c.a == 0)
            return;
        SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
        if (jellyField_ && jellyField_->hasActiveSprings())
        {
            const int segs = std::clamp(w / 10, 1, 128);
            float fy = static_cast<float>(y);
            float x0 = static_cast<float>(x);
            float span = static_cast<float>(std::max(1, w - 1));
            float prevX = x0 + jellyField_->sampleX(x0, fy);
            float prevY = fy + jellyField_->sampleY(x0, fy);
            for (int i = 1; i <= segs; ++i)
            {
                float t = static_cast<float>(i) / static_cast<float>(segs);
                float bx = x0 + span * t;
                float nx = bx + jellyField_->sampleX(bx, fy);
                float ny = fy + jellyField_->sampleY(bx, fy);
                SDL_RenderLine(renderer_, prevX, prevY, nx, ny);
                prevX = nx;
                prevY = ny;
            }
            return;
        }
        SDL_RenderLine(renderer_, static_cast<float>(x), static_cast<float>(y),
                       static_cast<float>(x + w - 1), static_cast<float>(y));
    }

    void UIRenderer::drawHairlineV(int x, int y, int h, Color c)
    {
        if (!renderer_ || h <= 0 || c.a == 0)
            return;
        SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
        if (jellyField_ && jellyField_->hasActiveSprings())
        {
            const int segs = std::clamp(h / 10, 1, 128);
            float fx = static_cast<float>(x);
            float y0 = static_cast<float>(y);
            float span = static_cast<float>(std::max(1, h - 1));
            float prevX = fx + jellyField_->sampleX(fx, y0);
            float prevY = y0 + jellyField_->sampleY(fx, y0);
            for (int i = 1; i <= segs; ++i)
            {
                float t = static_cast<float>(i) / static_cast<float>(segs);
                float by = y0 + span * t;
                float nx = fx + jellyField_->sampleX(fx, by);
                float ny = by + jellyField_->sampleY(fx, by);
                SDL_RenderLine(renderer_, prevX, prevY, nx, ny);
                prevX = nx;
                prevY = ny;
            }
            return;
        }
        SDL_RenderLine(renderer_, static_cast<float>(x), static_cast<float>(y),
                       static_cast<float>(x), static_cast<float>(y + h - 1));
    }

    void UIRenderer::drawShadow(PixelRect r, float radius, int spread, uint8_t maxAlpha)
    {
        if (!renderer_ || r.empty() || spread <= 0 || maxAlpha == 0)
            return;
        const int layers = std::min(spread, 6);
        for (int i = layers; i >= 1; --i)
        {
            float t = static_cast<float>(i) / static_cast<float>(layers);
            uint8_t a = static_cast<uint8_t>(maxAlpha * (1.0f - t) * 0.45f);
            int pad = (spread * i) / layers;
            PixelRect sr{r.x - pad, r.y - pad + 2, r.w + pad * 2, r.h + pad * 2};
            fillRoundedRect(sr, radius + pad * 0.5f, Color{0, 0, 0, a});
        }
    }

    // =========================================================================
    // Clipping
    // =========================================================================

    void UIRenderer::pushClip(PixelRect r)
    {
        if (!renderer_)
            return;
        SDL_Rect next{r.x, r.y, std::max(0, r.w), std::max(0, r.h)};
        if (jellyField_ && jellyField_->hasActiveSprings() && !r.empty())
        {
            float minDx = 0.0f, maxDx = 0.0f, minDy = 0.0f, maxDy = 0.0f;
            auto samplePt = [&](float px, float py)
            {
                float dx = jellyField_->sampleX(px, py);
                float dy = jellyField_->sampleY(px, py);
                minDx = std::min(minDx, dx);
                maxDx = std::max(maxDx, dx);
                minDy = std::min(minDy, dy);
                maxDy = std::max(maxDy, dy);
            };
            const float x0 = static_cast<float>(r.x);
            const float y0 = static_cast<float>(r.y);
            const float x1 = x0 + static_cast<float>(r.w);
            const float y1 = y0 + static_cast<float>(r.h);
            const int stepsX = std::clamp(r.w / 16, 4, 96);
            const int stepsY = std::clamp(r.h / 16, 4, 96);
            for (int i = 0; i <= stepsX; ++i)
            {
                float px = x0 + (x1 - x0) * (static_cast<float>(i) / static_cast<float>(stepsX));
                samplePt(px, y0);
                samplePt(px, y1);
            }
            for (int i = 0; i <= stepsY; ++i)
            {
                float py = y0 + (y1 - y0) * (static_cast<float>(i) / static_cast<float>(stepsY));
                samplePt(x0, py);
                samplePt(x1, py);
            }
            int left = r.x + static_cast<int>(std::floor(minDx));
            int top = r.y + static_cast<int>(std::floor(minDy));
            int right = r.x + r.w + static_cast<int>(std::ceil(maxDx));
            int bottom = r.y + r.h + static_cast<int>(std::ceil(maxDy));
            next = SDL_Rect{left, top, std::max(0, right - left), std::max(0, bottom - top)};
        }
        if (!clipStack_.empty())
        {
            SDL_Rect intersected{};
            SDL_GetRectIntersection(&clipStack_.back(), &next, &intersected);
            next = intersected;
        }
        clipStack_.push_back(next);
        SDL_SetRenderClipRect(renderer_, &clipStack_.back());
    }

    void UIRenderer::popClip()
    {
        if (!renderer_ || clipStack_.empty())
            return;
        clipStack_.pop_back();
        if (clipStack_.empty())
            SDL_SetRenderClipRect(renderer_, nullptr);
        else
            SDL_SetRenderClipRect(renderer_, &clipStack_.back());
    }

    // =========================================================================
    // Typography
    // =========================================================================

    char32_t UIRenderer::decodeUTF8(const std::string &s, size_t &i)
    {
        unsigned char c = static_cast<unsigned char>(s[i]);
        char32_t cp = 0;
        int extra = 0;
        if (c < 0x80)
        {
            cp = c;
            extra = 0;
        }
        else if (c < 0xC0)
        {
            i++;
            return 0xFFFD;
        }
        else if (c < 0xE0)
        {
            cp = c & 0x1F;
            extra = 1;
        }
        else if (c < 0xF0)
        {
            cp = c & 0x0F;
            extra = 2;
        }
        else
        {
            cp = c & 0x07;
            extra = 3;
        }
        for (int j = 0; j < extra && i + 1 < s.size(); ++j)
        {
            ++i;
            cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
        }
        ++i;
        return cp;
    }

    int UIRenderer::lineHeight(UIFontRole role) const
    {
        const FontSlot &slot = fonts_[static_cast<size_t>(role)];
        return std::max(1, static_cast<int>(std::lround(slot.lineSkip / dpiScale_)));
    }

    std::pair<int, int> UIRenderer::measureText(const std::string &utf8, UIFontRole role)
    {
        const FontSlot &slot = fonts_[static_cast<size_t>(role)];
        if (!slot.font || utf8.empty())
            return {0, lineHeight(role)};

        float widthPx = 0.0f;
        size_t i = 0;
        while (i < utf8.size())
        {
            char32_t cp = decodeUTF8(utf8, i);
            const GlyphInfo *g = getGlyph(role, cp);
            if (g)
                widthPx += static_cast<float>(g->advance) / dpiScale_;
        }
        return {static_cast<int>(std::ceil(widthPx)), lineHeight(role)};
    }

    void UIRenderer::drawText(int x, int y, const std::string &utf8, UIFontRole role, Color c, int maxWidth)
    {
        if (!renderer_ || utf8.empty() || c.a == 0)
            return;

        FontSlot &slot = fonts_[static_cast<size_t>(role)];
        if (!slot.font)
            return;

        std::string toDraw = utf8;
        if (maxWidth > 0)
        {
            auto [fullW, _] = measureText(toDraw, role);
            if (fullW > maxWidth)
            {
                const GlyphInfo *ell = getGlyph(role, 0x2026);
                float ellW = ell ? (ell->advance / dpiScale_) : 8.0f;
                float budget = std::max(0.0f, static_cast<float>(maxWidth) - ellW);
                float acc = 0.0f;
                size_t i = 0;
                size_t cut = 0;
                while (i < toDraw.size())
                {
                    size_t prev = i;
                    char32_t cp = decodeUTF8(toDraw, i);
                    const GlyphInfo *g = getGlyph(role, cp);
                    float adv = g ? (g->advance / dpiScale_) : 0.0f;
                    if (acc + adv > budget)
                        break;
                    acc += adv;
                    cut = prev + (i - prev);
                }
                toDraw = toDraw.substr(0, cut) + "\xE2\x80\xA6";
            }
        }

        float penX = static_cast<float>(x);
        const float topY = static_cast<float>(y);

        bool colorApplied = false;
        size_t i = 0;
        while (i < toDraw.size())
        {
            char32_t cp = decodeUTF8(toDraw, i);
            const GlyphInfo *g = getGlyph(role, cp);
            if (!g)
                continue;

            if (g->texW > 0 && g->texH > 0 && slot.atlas)
            {
                if (!colorApplied)
                {
                    SDL_SetTextureColorMod(slot.atlas, c.r, c.g, c.b);
                    SDL_SetTextureAlphaMod(slot.atlas, c.a);
                    colorApplied = true;
                }

                float gx = penX + (g->minX < 0 ? static_cast<float>(g->minX) / dpiScale_ : 0.0f);
                const bool doTextJelly = (jellyField_ && jellyField_->hasActiveSprings());
                float jx = doTextJelly ? jellyField_->sampleX(gx, topY) : 0.0f;
                float jy = doTextJelly ? jellyField_->sampleY(gx, topY) : 0.0f;
                SDL_FRect dst{
                    gx + jx,
                    topY + jy,
                    static_cast<float>(g->texW) / dpiScale_,
                    static_cast<float>(g->texH) / dpiScale_};
                SDL_RenderTexture(renderer_, slot.atlas, &g->src, &dst);
            }

            penX += static_cast<float>(g->advance) / dpiScale_;
        }
    }

} // namespace xterm
