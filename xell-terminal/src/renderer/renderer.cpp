// =============================================================================
// renderer.cpp — SDL3 + SDL3_ttf terminal renderer
// =============================================================================
// Draws the cell grid onto an SDL3 window. Uses a glyph texture cache so
// repeated characters (e.g., spaces, common letters) aren't re-rendered from
// the font every frame.
// =============================================================================

#include <string_view>
#include "renderer.hpp"
#include "../ui/file_icons.hpp"
#include "backdrop_blur.hpp"
#include "jelly_field.hpp"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace xterm
{

    // =============================================================================
    // Lifecycle
    // =============================================================================

    Renderer::~Renderer()
    {
        shutdown();
    }

    bool Renderer::init(int window_width, int window_height,
                        const std::string &font_path, int font_size)
    {
        font_path_ = font_path;
        font_size_ = font_size;

        // Init SDL3
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            std::fprintf(stderr, "SDL_Init error: %s\n", SDL_GetError());
            return false;
        }

        // Init SDL3_ttf
        if (!TTF_Init())
        {
            std::fprintf(stderr, "TTF_Init error: %s\n", SDL_GetError());
            SDL_Quit();
            return false;
        }

        // Create window (borderless + transparent with custom chrome + native hit-test)
        SDL_WindowFlags winFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                   SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT;
        window_ = SDL_CreateWindow("Xell Terminal", window_width, window_height, winFlags);
        if (!window_)
        {
            std::fprintf(stderr, "SDL_CreateWindow error: %s\n", SDL_GetError());
            TTF_Quit();
            SDL_Quit();
            return false;
        }
        const char *appId = SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_IDENTIFIER_STRING);
        FileIconRenderer::setWindowIcon(window_, appId && std::string_view(appId) == "xell-ide");

        // Create renderer (hardware-accelerated with vsync)
        renderer_ = SDL_CreateRenderer(window_, nullptr);
        if (!renderer_)
        {
            std::fprintf(stderr, "SDL_CreateRenderer error: %s\n", SDL_GetError());
            SDL_DestroyWindow(window_);
            TTF_Quit();
            SDL_Quit();
            return false;
        }
        SDL_SetRenderVSync(renderer_, 1);

        // Enable blending for text rendering
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

        // Load font
        font_ = TTF_OpenFont(font_path.c_str(), static_cast<float>(font_size));
        if (!font_)
        {
            std::fprintf(stderr, "TTF_OpenFont error: %s\n", SDL_GetError());
            SDL_DestroyRenderer(renderer_);
            SDL_DestroyWindow(window_);
            TTF_Quit();
            SDL_Quit();
            return false;
        }

        // We use the same font for bold too (just render with TTF_STYLE_BOLD).
        // If you have a separate bold font, load it here.
        font_bold_ = font_;
        load_fallback_fonts(font_size);

        // Determine cell size from font metrics.
        // We render a reference character 'M' to get the advance width.
        int advance = 0;
        if (TTF_GetGlyphMetrics(font_, 'M', nullptr, nullptr, nullptr, nullptr, &advance))
        {
            cell_w_ = advance;
        }
        else
        {
            cell_w_ = font_size * 6 / 10; // rough fallback
        }
        cell_h_ = std::max(TTF_GetFontLineSkip(font_), static_cast<int>(std::lround(font_size_ * 1.45f)));

        // Ensure minimum cell dimensions
        if (cell_w_ < 1)
            cell_w_ = 8;
        if (cell_h_ < 1)
            cell_h_ = 16;

        update_dpi_scale();
        initialized_ = true;
        return true;
    }

    void Renderer::update_dpi_scale()
    {
        if (!window_ || !renderer_)
            return;
        int win_w = 0, win_h = 0;
        int out_w = 0, out_h = 0;
        SDL_GetWindowSize(window_, &win_w, &win_h);
        SDL_GetCurrentRenderOutputSize(renderer_, &out_w, &out_h);
        if (win_w > 0 && out_w > 0)
            dpi_scale_ = std::max(1.0f, static_cast<float>(out_w) / static_cast<float>(win_w));
        else
            dpi_scale_ = 1.0f;
    }

    bool Renderer::set_font_size(int new_size)
    {
        if (!initialized_ || font_path_.empty() || new_size < 1)
            return false;

        TTF_Font *new_font = TTF_OpenFont(font_path_.c_str(), static_cast<float>(new_size));
        if (!new_font)
        {
            std::fprintf(stderr, "TTF_OpenFont error (size %d): %s\n", new_size, SDL_GetError());
            return false;
        }

        if (font_)
            TTF_CloseFont(font_);
        font_ = new_font;
        font_bold_ = font_;
        font_size_ = new_size;
        load_fallback_fonts(new_size);

        int advance = 0;
        if (TTF_GetGlyphMetrics(font_, 'M', nullptr, nullptr, nullptr, nullptr, &advance))
            cell_w_ = advance;
        else
            cell_w_ = font_size_ * 6 / 10;
        cell_h_ = std::max(TTF_GetFontLineSkip(font_), static_cast<int>(std::lround(font_size_ * 1.45f)));

        if (cell_w_ < 1)
            cell_w_ = 8;
        if (cell_h_ < 1)
            cell_h_ = 16;

        clear_glyph_atlas();

        if (canvas_texture_)
        {
            SDL_DestroyTexture(canvas_texture_);
            canvas_texture_ = nullptr;
            canvas_w_ = 0;
            canvas_h_ = 0;
        }

        return true;
    }

    void Renderer::shutdown()
    {
        if (!initialized_)
            return;
        initialized_ = false;

        clear_glyph_atlas();

        if (canvas_texture_)
        {
            SDL_DestroyTexture(canvas_texture_);
            canvas_texture_ = nullptr;
        }

        if (font_)
        {
            TTF_CloseFont(font_);
            font_ = nullptr;
            font_bold_ = nullptr;
        }
        close_fallback_fonts();

        if (renderer_)
        {
            SDL_DestroyRenderer(renderer_);
            renderer_ = nullptr;
        }

        if (window_)
        {
            SDL_DestroyWindow(window_);
            window_ = nullptr;
        }

        TTF_Quit();
        SDL_Quit();
    }

    void Renderer::load_fallback_fonts(int font_size)
    {
        close_fallback_fonts();

        static const char *emoji_candidates[] = {
            "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf",
            "/usr/share/fonts/noto/NotoColorEmoji.ttf",
            "/System/Library/Fonts/Apple Color Emoji.ttc",
            "C:/Windows/Fonts/seguiemj.ttf",
        };
        for (const char *path : emoji_candidates)
        {
            font_emoji_ = TTF_OpenFont(path, static_cast<float>(font_size));
            if (!font_emoji_)
                font_emoji_ = TTF_OpenFont(path, 109.0f);
            if (font_emoji_)
                break;
        }

        static const char *symbol_candidates[] = {
            "/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSansSymbols-Regular.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        };
        for (const char *path : symbol_candidates)
        {
            font_symbols_ = TTF_OpenFont(path, static_cast<float>(font_size));
            if (font_symbols_)
                break;
        }
    }

    void Renderer::close_fallback_fonts()
    {
        if (font_emoji_)
        {
            TTF_CloseFont(font_emoji_);
            font_emoji_ = nullptr;
        }
        if (font_symbols_)
        {
            TTF_CloseFont(font_symbols_);
            font_symbols_ = nullptr;
        }
    }

    // =============================================================================
    // Render the screen buffer
    // =============================================================================

    void Renderer::render(ScreenBuffer &buffer, bool cursor_visible, int scroll_offset,
                          const TextSelection *selection)
    {
        int win_w = 0, win_h = 0;
        SDL_GetWindowSize(window_, &win_w, &win_h);
        const int origin_x = has_viewport_ ? viewport_rect_.x : 0;
        const int origin_y = has_viewport_ ? viewport_rect_.y : top_inset_px_;
        const int target_w = std::max(1, has_viewport_ ? viewport_rect_.w : win_w);
        const int target_h = std::max(1, has_viewport_ ? viewport_rect_.h : (win_h - top_inset_px_));

        const bool jellyTextNow = (jelly_field_ && jelly_field_->isTextEnabled() && jelly_field_->hasActiveSprings());
        if (jellyTextNow || was_jelly_text_active_)
        {
            buffer.mark_all_dirty();
            was_jelly_text_active_ = jellyTextNow;
        }

        bool canvas_recreated = false;
        if (!canvas_texture_ || canvas_w_ != target_w || canvas_h_ != target_h)
        {
            if (canvas_texture_)
                SDL_DestroyTexture(canvas_texture_);
            canvas_texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                                SDL_TEXTUREACCESS_TARGET, target_w, target_h);
            canvas_w_ = target_w;
            canvas_h_ = target_h;
            canvas_recreated = true;
            buffer.mark_all_dirty();
        }

        int rows = buffer.get_rows();
        int cols = buffer.get_cols();

        if (last_scroll_offset_ > 0 && scroll_offset == 0)
        {
            buffer.mark_all_dirty();
        }
        last_scroll_offset_ = scroll_offset;

        if (scroll_offset > 0)
        {
            // Scrolling in history: draw directly into canvas_texture_
            SDL_SetRenderTarget(renderer_, canvas_texture_);
            SDL_SetRenderDrawColor(renderer_,
                                   Color::default_bg().r, Color::default_bg().g,
                                   Color::default_bg().b, 255);
            SDL_RenderClear(renderer_);

            int sb_size = buffer.scrollback_size();
            int sb_start = sb_size - scroll_offset;
            if (sb_start < 0)
                sb_start = 0;

            int screen_row = 0;
            for (int sb_idx = sb_start; sb_idx < sb_size && screen_row < rows; ++sb_idx, ++screen_row)
            {
                draw_scrollback_line(screen_row, buffer.scrollback_line(sb_idx));
            }

            int live_row = 0;
            for (; screen_row < rows && live_row < rows; ++screen_row, ++live_row)
            {
                for (int c = 0; c < cols; ++c)
                {
                    draw_cell(screen_row, c, buffer.cell_at(live_row, c));
                }
            }
            SDL_SetRenderTarget(renderer_, nullptr);
        }
        else
        {
            // Live view: damage-region and dirty-cell tracking
            const size_t total_cells = static_cast<size_t>(rows) * static_cast<size_t>(cols);
            dirty_mask_.assign(total_cells, 0);

            bool has_dirty = canvas_recreated;
            if (canvas_recreated)
            {
                std::fill(dirty_mask_.begin(), dirty_mask_.end(), 1);
            }
            else
            {
                for (int r = 0; r < rows; ++r)
                {
                    for (int c = 0; c < cols; ++c)
                    {
                        if (buffer.cell_at(r, c).dirty)
                        {
                            has_dirty = true;
                            dirty_mask_[static_cast<size_t>(r) * cols + c] = 1;
                            if (c > 0)
                                dirty_mask_[static_cast<size_t>(r) * cols + (c - 1)] = 1;
                            if (c + 1 < cols)
                                dirty_mask_[static_cast<size_t>(r) * cols + (c + 1)] = 1;
                        }
                    }
                }
            }

            if (has_dirty)
            {
                SDL_SetRenderTarget(renderer_, canvas_texture_);

                if (canvas_recreated)
                {
                    SDL_SetRenderDrawColor(renderer_,
                                           Color::default_bg().r, Color::default_bg().g,
                                           Color::default_bg().b, 255);
                    SDL_RenderClear(renderer_);
                }

                // 1. Draw backgrounds as merged runs for dirty cells
                for (int r = 0; r < rows; ++r)
                {
                    int c = 0;
                    while (c < cols)
                    {
                        if (!dirty_mask_[static_cast<size_t>(r) * cols + c])
                        {
                            c++;
                            continue;
                        }

                        Color bg = buffer.cell_at(r, c).bg;
                        int start_c = c;
                        while (c < cols && dirty_mask_[static_cast<size_t>(r) * cols + c])
                        {
                            const auto &next = buffer.cell_at(r, c);
                            if (next.bg.r != bg.r || next.bg.g != bg.g ||
                                next.bg.b != bg.b || next.bg.a != bg.a)
                                break;
                            c++;
                        }

                        SDL_FRect run_rect = {
                            static_cast<float>(start_c * cell_w_),
                            static_cast<float>(r * cell_h_),
                            static_cast<float>((c - start_c) * cell_w_),
                            static_cast<float>(cell_h_)};
                        SDL_SetRenderDrawColor(renderer_, bg.r, bg.g, bg.b, bg.a);
                        SDL_RenderFillRect(renderer_, &run_rect);
                    }
                }

                // 2. Draw glyphs and underlines for dirty cells
                for (int r = 0; r < rows; ++r)
                {
                    for (int c = 0; c < cols; ++c)
                    {
                        if (!dirty_mask_[static_cast<size_t>(r) * cols + c])
                            continue;

                        const auto &cell = buffer.cell_at(r, c);

                        if (cell.ch != U' ' && cell.ch != 0)
                        {
                            draw_glyph(r, c, cell.ch, cell.fg, cell.bold);
                        }

                        if (cell.underline)
                        {
                            float x = static_cast<float>(c * cell_w_);
                            float uy = static_cast<float>(r * cell_h_ + cell_h_ - 2);
                            SDL_SetRenderDrawColor(renderer_, cell.fg.r, cell.fg.g, cell.fg.b, cell.fg.a);
                            SDL_RenderLine(renderer_, x, uy, x + static_cast<float>(cell_w_ - 1), uy);
                        }
                    }
                }

                SDL_SetRenderTarget(renderer_, nullptr);
                buffer.clear_dirty_flags();
            }
        }

        // Clear window backbuffer with transparent black, then paint blurred backdrop + translucent glass tint
        SDL_SetRenderTarget(renderer_, nullptr);
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
        SDL_RenderClear(renderer_);

        const bool hasBlurBackdrop = (backdrop_blur_ && backdrop_blur_->isActive());
        if (hasBlurBackdrop)
        {
            backdrop_blur_->renderBackdrop(window_, win_w, win_h);
            SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        }
        else
        {
            SDL_FRect full_win = {0.0f, 0.0f, static_cast<float>(win_w), static_cast<float>(win_h)};
            SDL_SetRenderDrawColor(renderer_, backdrop_color_.r, backdrop_color_.g, backdrop_color_.b, backdrop_color_.a);
            SDL_RenderFillRect(renderer_, &full_win);
            SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        }

        // Copy up-to-date canvas texture to active viewport
        SDL_SetTextureBlendMode(canvas_texture_, hasBlurBackdrop ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
        SDL_SetTextureAlphaMod(canvas_texture_, backdrop_color_.a);
        if (canvas_hidden_)
        {
            // A full-workspace overlay (Settings) owns this area: don't let the editor grid show through it.
        }
        else if (jelly_field_ && jelly_field_->hasActiveSprings() && canvas_w_ > 0 && canvas_h_ > 0)
        {
            const float x0 = static_cast<float>(origin_x);
            const float y0 = static_cast<float>(origin_y);
            const float fw = static_cast<float>(canvas_w_);
            const float fh = static_cast<float>(canvas_h_);
            const float x1 = x0 + fw;
            const float y1 = y0 + fh;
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
            const SDL_FColor col{1.0f, 1.0f, 1.0f, static_cast<float>(backdrop_color_.a) / 255.0f};
            std::vector<SDL_Vertex> verts;
            verts.reserve(static_cast<size_t>(nx * ny));
            for (int iy = 0; iy < ny; ++iy)
            {
                float py = ys[iy];
                float v = (py - y0) / fh;
                for (int ix = 0; ix < nx; ++ix)
                {
                    float px = xs[ix];
                    float u = (px - x0) / fw;
                    float dx = jelly_field_->sampleX(px, py);
                    float dy = jelly_field_->sampleY(px, py);
                    if (px <= 0.5f || px >= static_cast<float>(win_w) - 0.5f)
                        dx = 0.0f;
                    if (py <= 0.5f || py >= static_cast<float>(win_h) - 0.5f)
                        dy = 0.0f;
                    verts.push_back(SDL_Vertex{{px + dx, py + dy}, col, {u, v}});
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
            SDL_RenderGeometry(renderer_, canvas_texture_,
                               verts.data(), static_cast<int>(verts.size()),
                               indices.data(), static_cast<int>(indices.size()));
        }
        else
        {
            SDL_FRect canvas_dst = {
                static_cast<float>(origin_x),
                static_cast<float>(origin_y),
                static_cast<float>(canvas_w_),
                static_cast<float>(canvas_h_)};
            SDL_RenderTexture(renderer_, canvas_texture_, nullptr, &canvas_dst);
        }
        SDL_SetTextureBlendMode(canvas_texture_, SDL_BLENDMODE_BLEND);

        // Draw cursor overlay on window backbuffer
        if (!canvas_hidden_ && cursor_visible && buffer.cursor_visible && scroll_offset == 0)
        {
            draw_cursor(buffer.cursor_row, buffer.cursor_col,
                        buffer.cell_at(buffer.cursor_row, buffer.cursor_col), origin_x, origin_y);
        }

        // Draw selection overlay on window backbuffer
        if (!canvas_hidden_ && selection && selection->has_selection)
        {
            SelectionPoint lo, hi;
            selection->get_ordered(lo, hi);

            for (int vrow = lo.row; vrow <= hi.row && vrow < rows; ++vrow)
            {
                if (vrow < 0)
                    continue;
                int c_start = (vrow == lo.row) ? lo.col : 0;
                int c_end = (vrow == hi.row) ? hi.col : (cols - 1);
                if (c_start < 0)
                    c_start = 0;
                if (c_end >= cols)
                    c_end = cols - 1;

                SDL_FRect sel_rect = {
                    static_cast<float>(origin_x + c_start * cell_w_),
                    static_cast<float>(origin_y + vrow * cell_h_),
                    static_cast<float>((c_end - c_start + 1) * cell_w_),
                    static_cast<float>(cell_h_)};
                if (jelly_field_ && jelly_field_->hasActiveSprings())
                {
                    const SDL_FColor sc{80.0f / 255.0f, 130.0f / 255.0f, 200.0f / 255.0f, 100.0f / 255.0f};
                    const int segs = std::clamp(static_cast<int>(sel_rect.w) / 16, 1, 32);
                    const float y0 = sel_rect.y;
                    const float y1 = sel_rect.y + sel_rect.h;
                    std::vector<SDL_Vertex> verts(static_cast<size_t>((segs + 1) * 2));
                    std::vector<int> indices(static_cast<size_t>(segs * 6));
                    for (int i = 0; i <= segs; ++i)
                    {
                        float t = static_cast<float>(i) / static_cast<float>(segs);
                        float px = sel_rect.x + sel_rect.w * t;
                        verts[i * 2] = SDL_Vertex{{px + jelly_field_->sampleX(px, y0), y0 + jelly_field_->sampleY(px, y0)}, sc, {0.0f, 0.0f}};
                        verts[i * 2 + 1] = SDL_Vertex{{px + jelly_field_->sampleX(px, y1), y1 + jelly_field_->sampleY(px, y1)}, sc, {0.0f, 0.0f}};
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
                }
                else
                {
                    SDL_SetRenderDrawColor(renderer_, 80, 130, 200, 100); // blue tint
                    SDL_RenderFillRect(renderer_, &sel_rect);
                }
            }
        }
    }

    void Renderer::render_region(ScreenBuffer &buffer, const PixelRect &dest, bool cursor_visible,
                                 int scroll_offset, const TextSelection *selection)
    {
        if (!renderer_ || dest.empty())
            return;

        SDL_Rect clip{dest.x, dest.y, dest.w, dest.h};
        SDL_SetRenderClipRect(renderer_, &clip);

        const int rows = buffer.get_rows();
        const int cols = buffer.get_cols();

        for (int r = 0; r < rows; ++r)
        {
            int y = dest.y + r * cell_h_;
            if (y >= dest.y + dest.h)
                break;

            for (int c = 0; c < cols; ++c)
            {
                int x = dest.x + c * cell_w_;
                if (x >= dest.x + dest.w)
                    break;
                const Cell &cell = buffer.cell_at(r, c);
                SDL_FRect bg_rect = {static_cast<float>(x), static_cast<float>(y),
                                     static_cast<float>(cell_w_), static_cast<float>(cell_h_)};
                SDL_SetRenderDrawColor(renderer_, cell.bg.r, cell.bg.g, cell.bg.b, cell.bg.a);
                SDL_RenderFillRect(renderer_, &bg_rect);
                if (cell.ch != U' ' && cell.ch != 0)
                    draw_glyph(r, c, cell.ch, cell.fg, cell.bold, dest.x, dest.y);
                if (cell.underline)
                {
                    float uy = static_cast<float>(y + cell_h_ - 2);
                    SDL_SetRenderDrawColor(renderer_, cell.fg.r, cell.fg.g, cell.fg.b, cell.fg.a);
                    SDL_RenderLine(renderer_, static_cast<float>(x), uy,
                                   static_cast<float>(x + cell_w_ - 1), uy);
                }
            }
        }

        if (cursor_visible && buffer.cursor_visible && scroll_offset == 0)
        {
            draw_cursor(buffer.cursor_row, buffer.cursor_col,
                        buffer.cell_at(buffer.cursor_row, buffer.cursor_col), dest.x, dest.y);
        }

        if (selection && selection->has_selection)
        {
            SelectionPoint lo, hi;
            selection->get_ordered(lo, hi);
            for (int vrow = lo.row; vrow <= hi.row && vrow < rows; ++vrow)
            {
                if (vrow < 0)
                    continue;
                int c_start = std::max(0, (vrow == lo.row) ? lo.col : 0);
                int c_end = std::min(cols - 1, (vrow == hi.row) ? hi.col : (cols - 1));
                SDL_FRect sel_rect = {
                    static_cast<float>(dest.x + c_start * cell_w_),
                    static_cast<float>(dest.y + vrow * cell_h_),
                    static_cast<float>((c_end - c_start + 1) * cell_w_),
                    static_cast<float>(cell_h_)};
                SDL_SetRenderDrawColor(renderer_, 80, 130, 200, 100);
                SDL_RenderFillRect(renderer_, &sel_rect);
            }
        }

        SDL_SetRenderClipRect(renderer_, nullptr);
    }

    void Renderer::present()
    {
        SDL_RenderPresent(renderer_);
    }

    // =============================================================================
    // Cell size queries
    // =============================================================================

    void Renderer::get_cell_size(int &width, int &height) const
    {
        width = cell_w_;
        height = cell_h_;
    }

    void Renderer::get_terminal_size(int window_w, int window_h, int &rows, int &cols) const
    {
        int avail_w = has_viewport_ ? std::max(0, viewport_rect_.w) : window_w;
        int avail_h = has_viewport_ ? std::max(0, viewport_rect_.h) : std::max(0, window_h - top_inset_px_);
        cols = (cell_w_ > 0) ? (avail_w / cell_w_) : 80;
        rows = (cell_h_ > 0) ? (avail_h / cell_h_) : 24;
        if (cols < 1)
            cols = 1;
        if (rows < 1)
            rows = 1;
    }

    // =============================================================================
    // Draw a single cell
    // =============================================================================

    void Renderer::draw_cell(int row, int col, const Cell &cell)
    {
        int x = col * cell_w_;
        int y = row * cell_h_;

        // Draw background rectangle
        SDL_FRect bg_rect = {static_cast<float>(x), static_cast<float>(y),
                             static_cast<float>(cell_w_), static_cast<float>(cell_h_)};
        SDL_SetRenderDrawColor(renderer_, cell.bg.r, cell.bg.g, cell.bg.b, cell.bg.a);
        SDL_RenderFillRect(renderer_, &bg_rect);

        // Draw character (skip spaces for performance)
        if (cell.ch != U' ' && cell.ch != 0)
        {
            draw_glyph(row, col, cell.ch, cell.fg, cell.bold);
        }

        // Draw underline if set
        if (cell.underline)
        {
            float uy = static_cast<float>(y + cell_h_ - 2);
            SDL_SetRenderDrawColor(renderer_, cell.fg.r, cell.fg.g, cell.fg.b, cell.fg.a);
            SDL_RenderLine(renderer_, static_cast<float>(x), uy,
                           static_cast<float>(x + cell_w_ - 1), uy);
        }
    }

    // =============================================================================
    // Draw cursor (block cursor)
    // =============================================================================

    void Renderer::draw_cursor(int row, int col, const Cell &cell, int origin_x, int origin_y)
    {
        int x = origin_x + col * cell_w_;
        int y = origin_y + row * cell_h_;
        const bool doJelly = (jelly_field_ && jelly_field_->hasActiveSprings());
        const float jx = doJelly ? jelly_field_->sampleX(static_cast<float>(x), static_cast<float>(y)) : 0.0f;
        const float jy = doJelly ? jelly_field_->sampleY(static_cast<float>(x), static_cast<float>(y)) : 0.0f;

        if (bar_cursor_mode_)
        {
            SDL_FRect bar_rect = {static_cast<float>(x) + jx, static_cast<float>(y + 1) + jy,
                                  2.0f, static_cast<float>(std::max(2, cell_h_ - 2))};
            SDL_SetRenderDrawColor(renderer_, cursor_accent_.r, cursor_accent_.g, cursor_accent_.b, 245);
            SDL_RenderFillRect(renderer_, &bar_rect);
            return;
        }

        // Draw filled white block
        SDL_FRect cursor_rect = {static_cast<float>(x) + jx, static_cast<float>(y) + jy,
                                 static_cast<float>(cell_w_), static_cast<float>(cell_h_)};
        SDL_SetRenderDrawColor(renderer_,
                               Color::cursor_color().r, Color::cursor_color().g,
                               Color::cursor_color().b, 200); // slightly transparent
        SDL_RenderFillRect(renderer_, &cursor_rect);

        // Draw the character under the cursor in inverse color (dark on light)
        if (cell.ch != U' ' && cell.ch != 0)
        {
            Color inverse_fg = Color::default_bg(); // dark color on white cursor
            draw_glyph(row, col, cell.ch, inverse_fg, cell.bold, origin_x, origin_y);
        }
    }

    // =============================================================================
    // Draw a scrollback line
    // =============================================================================

    void Renderer::draw_scrollback_line(int screen_row, const std::vector<Cell> &line)
    {
        for (int c = 0; c < (int)line.size(); ++c)
        {
            draw_cell(screen_row, c, line[c]);
        }
    }

    // =============================================================================
    // Glyph atlas management & rendering
    // =============================================================================

    void Renderer::init_glyph_atlas()
    {
        if (glyph_atlas_)
            return;

        glyph_atlas_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STATIC, ATLAS_WIDTH, ATLAS_HEIGHT);
        if (glyph_atlas_)
        {
            SDL_SetTextureBlendMode(glyph_atlas_, SDL_BLENDMODE_BLEND);
            std::vector<uint32_t> blank(ATLAS_WIDTH * ATLAS_HEIGHT, 0);
            SDL_UpdateTexture(glyph_atlas_, nullptr, blank.data(), ATLAS_WIDTH * sizeof(uint32_t));
        }

        atlas_x_ = 0;
        atlas_y_ = 0;
        atlas_row_h_ = 0;
        atlas_map_.clear();
        current_atlas_fg_ = {255, 255, 255, 255};
    }

    void Renderer::clear_glyph_atlas()
    {
        if (glyph_atlas_)
        {
            SDL_DestroyTexture(glyph_atlas_);
            glyph_atlas_ = nullptr;
        }
        atlas_map_.clear();
        atlas_x_ = 0;
        atlas_y_ = 0;
        atlas_row_h_ = 0;
    }

    const Renderer::AtlasGlyph *Renderer::get_atlas_glyph(char32_t ch, bool bold)
    {
        if (!glyph_atlas_)
            init_glyph_atlas();
        if (!glyph_atlas_)
            return nullptr;

        AtlasKey key = {ch, bold};
        auto it = atlas_map_.find(key);
        if (it != atlas_map_.end())
            return &it->second;

        TTF_Font *f = bold ? font_bold_ : font_;
        bool is_color = false;

        if (!TTF_FontHasGlyph(f, static_cast<Uint32>(ch)))
        {
            if (font_emoji_ && TTF_FontHasGlyph(font_emoji_, static_cast<Uint32>(ch)))
            {
                f = font_emoji_;
                is_color = true;
            }
            else if (font_symbols_ && TTF_FontHasGlyph(font_symbols_, static_cast<Uint32>(ch)))
            {
                f = font_symbols_;
                is_color = false;
            }
        }

        bool apply_bold = (bold && f == font_);
        if (apply_bold)
            TTF_SetFontStyle(f, TTF_STYLE_BOLD);

        SDL_Color white = {255, 255, 255, 255};
        SDL_Surface *surface = TTF_RenderGlyph_Blended(f, static_cast<Uint32>(ch), white);

        if (apply_bold)
            TTF_SetFontStyle(f, TTF_STYLE_NORMAL);

        if (!surface)
            return nullptr;

        SDL_Surface *formatted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_ARGB8888);
        SDL_DestroySurface(surface);
        if (!formatted)
            return nullptr;

        if (atlas_x_ + formatted->w > ATLAS_WIDTH)
        {
            atlas_x_ = 0;
            atlas_y_ += atlas_row_h_ + 1;
            atlas_row_h_ = 0;
        }

        if (atlas_y_ + formatted->h > ATLAS_HEIGHT)
        {
            clear_glyph_atlas();
            init_glyph_atlas();
            if (!glyph_atlas_)
            {
                SDL_DestroySurface(formatted);
                return nullptr;
            }
        }

        SDL_Rect slot = {atlas_x_, atlas_y_, formatted->w, formatted->h};
        SDL_UpdateTexture(glyph_atlas_, &slot, formatted->pixels, formatted->pitch);

        SDL_FRect fslot = {
            static_cast<float>(slot.x),
            static_cast<float>(slot.y),
            static_cast<float>(slot.w),
            static_cast<float>(slot.h)};
        AtlasGlyph glyph = {fslot, formatted->w, formatted->h, is_color};
        atlas_map_[key] = glyph;

        atlas_x_ += formatted->w + 1;
        atlas_row_h_ = std::max(atlas_row_h_, formatted->h);

        SDL_DestroySurface(formatted);
        return &atlas_map_[key];
    }

    void Renderer::draw_glyph(int row, int col, char32_t ch, Color fg, bool bold, int origin_x, int origin_y)
    {
        const AtlasGlyph *glyph = get_atlas_glyph(ch, bold);
        if (!glyph)
            return;

        Color mod = glyph->is_color ? Color{255, 255, 255, fg.a} : fg;
        if (current_atlas_fg_.r != mod.r || current_atlas_fg_.g != mod.g ||
            current_atlas_fg_.b != mod.b || current_atlas_fg_.a != mod.a)
        {
            SDL_SetTextureColorMod(glyph_atlas_, mod.r, mod.g, mod.b);
            SDL_SetTextureAlphaMod(glyph_atlas_, mod.a);
            current_atlas_fg_ = mod;
        }

        int draw_w = glyph->tex_w;
        int draw_h = glyph->tex_h;
        if (draw_h > cell_h_ && draw_h > 0)
        {
            draw_w = std::max(1, draw_w * cell_h_ / draw_h);
            draw_h = cell_h_;
        }
        if (draw_w > cell_w_ * 2 && draw_w > 0)
        {
            draw_h = std::max(1, draw_h * (cell_w_ * 2) / draw_w);
            draw_w = cell_w_ * 2;
        }

        int x = origin_x + col * cell_w_;
        int y = origin_y + row * cell_h_;
        const float sx = static_cast<float>(x + ((origin_x == 0 && has_viewport_) ? viewport_rect_.x : 0));
        const float sy = static_cast<float>(y + ((origin_y == 0 && has_viewport_) ? viewport_rect_.y : 0));
        float jx = (jelly_field_ && jelly_field_->isTextEnabled() && jelly_field_->hasActiveSprings())
                       ? jelly_field_->sampleX(sx, sy)
                       : 0.0f;
        float jy = (jelly_field_ && jelly_field_->isTextEnabled() && jelly_field_->hasActiveSprings())
                       ? jelly_field_->sampleY(sx, sy)
                       : 0.0f;
        SDL_FRect dst = {
            static_cast<float>(x + (cell_w_ - draw_w) / 2) + jx,
            static_cast<float>(y + (cell_h_ - draw_h) / 2) + jy,
            static_cast<float>(draw_w),
            static_cast<float>(draw_h)};
        SDL_RenderTexture(renderer_, glyph_atlas_, &glyph->src_rect, &dst);
    }

    // =============================================================================
    // Draw a right-click context menu
    // =============================================================================

    void Renderer::draw_context_menu(int x, int y, int w, int h,
                                     int item_count,
                                     std::function<const char *(int)> get_label,
                                     int hover_index)
    {
        if (!renderer_ || !font_ || item_count <= 0)
            return;

        // Clamp to window bounds
        int win_w = 0, win_h = 0;
        SDL_GetWindowSize(window_, &win_w, &win_h);
        if (x + w > win_w)
            x = win_w - w;
        if (y + h > win_h)
            y = win_h - h;
        if (x < 0)
            x = 0;
        if (y < 0)
            y = 0;

        // Draw shadow
        SDL_FRect shadow = {static_cast<float>(x + 3), static_cast<float>(y + 3),
                            static_cast<float>(w), static_cast<float>(h)};
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 80);
        SDL_RenderFillRect(renderer_, &shadow);

        // Draw background
        SDL_FRect bg = {static_cast<float>(x), static_cast<float>(y),
                        static_cast<float>(w), static_cast<float>(h)};
        SDL_SetRenderDrawColor(renderer_, 45, 45, 48, 245);
        SDL_RenderFillRect(renderer_, &bg);

        // Draw border
        SDL_SetRenderDrawColor(renderer_, 80, 80, 85, 255);
        SDL_RenderRect(renderer_, &bg);

        // Draw items
        int item_h = 28;
        int text_y = y + 4;

        for (int i = 0; i < item_count; ++i)
        {
            SDL_FRect item_rect = {static_cast<float>(x + 1), static_cast<float>(text_y),
                                   static_cast<float>(w - 2), static_cast<float>(item_h)};

            // Highlight hovered item
            if (i == hover_index)
            {
                SDL_SetRenderDrawColor(renderer_, 62, 62, 66, 255);
                SDL_RenderFillRect(renderer_, &item_rect);
            }

            // Render text
            const char *label = get_label(i);
            if (label && label[0])
            {
                SDL_Color text_color = {210, 210, 210, 255};
                SDL_Surface *surf = TTF_RenderText_Blended(font_, label, 0, text_color);
                if (surf)
                {
                    SDL_Texture *tex = SDL_CreateTextureFromSurface(renderer_, surf);
                    if (tex)
                    {
                        SDL_FRect dst = {static_cast<float>(x + 4),
                                         static_cast<float>(text_y + (item_h - surf->h) / 2),
                                         static_cast<float>(surf->w),
                                         static_cast<float>(surf->h)};
                        SDL_RenderTexture(renderer_, tex, nullptr, &dst);
                        SDL_DestroyTexture(tex);
                    }
                    SDL_DestroySurface(surf);
                }
            }

            text_y += item_h;
        }
    }

    // =============================================================================
    // Draw a scrollbar on the right edge
    // =============================================================================

    void Renderer::draw_scrollbar(int visible_rows, int scrollback, int scroll_offset)
    {
        if (!renderer_ || scrollback <= 0)
            return;

        int win_w = 0, win_h = 0;
        SDL_GetWindowSize(window_, &win_w, &win_h);

        const int origin_x = has_viewport_ ? viewport_rect_.x : 0;
        const int origin_y = has_viewport_ ? viewport_rect_.y : top_inset_px_;
        const int view_w = has_viewport_ ? std::max(1, viewport_rect_.w) : win_w;
        const int view_h = has_viewport_ ? std::max(1, viewport_rect_.h) : std::max(1, win_h - top_inset_px_);

        const int bar_width = 8;
        const int bar_x = origin_x + view_w - bar_width;
        const int bar_y = origin_y;
        const int bar_height = view_h;

        // Draw scrollbar track (subtle background)
        SDL_FRect track = {static_cast<float>(bar_x), static_cast<float>(bar_y),
                           static_cast<float>(bar_width), static_cast<float>(bar_height)};
        SDL_SetRenderDrawColor(renderer_, 40, 40, 42, 120);
        SDL_RenderFillRect(renderer_, &track);

        // Calculate thumb size and position
        int total_lines = visible_rows + scrollback;
        float visible_ratio = static_cast<float>(visible_rows) / total_lines;
        int thumb_height = std::max(20, static_cast<int>(bar_height * visible_ratio));

        // Thumb position: scroll_offset 0 = bottom, scrollback = top
        float scroll_ratio = (scrollback > 0)
                                 ? static_cast<float>(scroll_offset) / scrollback
                                 : 0.0f;
        int thumb_y = bar_y + static_cast<int>((bar_height - thumb_height) * (1.0f - scroll_ratio));

        // Draw thumb
        SDL_FRect thumb = {static_cast<float>(bar_x + 1), static_cast<float>(thumb_y),
                           static_cast<float>(bar_width - 2), static_cast<float>(thumb_height)};
        if (scroll_offset > 0)
            SDL_SetRenderDrawColor(renderer_, 140, 140, 145, 200); // brighter when scrolled
        else
            SDL_SetRenderDrawColor(renderer_, 90, 90, 95, 160); // subtle when at bottom
        SDL_RenderFillRect(renderer_, &thumb);
    }

} // namespace xterm
