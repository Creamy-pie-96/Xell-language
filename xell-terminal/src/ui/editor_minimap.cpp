#include "editor_minimap.hpp"
#include "file_icons.hpp"
#include "file_tree.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace xterm
{
    namespace
    {
        constexpr int kGlyphW = 2;
        constexpr int kGlyphH = 4;
        constexpr int kFirstAscii = 32;
        constexpr int kLastAscii = 126;
        constexpr int kNumGlyphs = kLastAscii - kFirstAscii + 1;
        constexpr int kMaxMinimapCols = 120;

        struct MinimapGpuCache
        {
            SDL_Renderer *renderer = nullptr;
            SDL_Texture *atlasTex = nullptr;
            const TextBuffer *buf = nullptr;
            uint64_t version = 0;
            int startLine = -1;
            int maxDrawLines = 0;
            PixelRect rect{};
            std::string themeId;
            std::vector<SDL_Vertex> verts;
            std::vector<int> indices;

            void release()
            {
                if (atlasTex)
                {
                    SDL_DestroyTexture(atlasTex);
                    atlasTex = nullptr;
                }
                renderer = nullptr;
                buf = nullptr;
                verts.clear();
                indices.clear();
            }

            bool ensureAtlas(SDL_Renderer *r)
            {
                if (!r)
                    return false;
                if (atlasTex && renderer == r)
                    return true;
                release();
                renderer = r;

                const int texW = kNumGlyphs * kGlyphW;
                const int texH = kGlyphH;
                std::vector<uint8_t> pixels(static_cast<size_t>(texW) * texH * 4, 0);

                // Bake a deterministic 2x4 monochrome micro-glyph mask per ASCII char
                for (int gi = 0; gi < kNumGlyphs; ++gi)
                {
                    unsigned char ch = static_cast<unsigned char>(kFirstAscii + gi);
                    uint8_t mask = 0;
                    if (ch == ' ')
                    {
                        mask = 0x00;
                    }
                    else if (ch == '.' || ch == ',' || ch == '_')
                    {
                        mask = 0xC0; // bottom row
                    }
                    else if (ch == '-' || ch == '=' || ch == '+')
                    {
                        mask = 0x3C; // middle rows
                    }
                    else if (ch == '\'' || ch == '"' || ch == '^' || ch == '`')
                    {
                        mask = 0x03; // top row
                    }
                    else if (ch == ':' || ch == ';')
                    {
                        mask = 0x44; // vertical dots
                    }
                    else if (std::isupper(ch) || std::isdigit(ch) || ch == '#' || ch == '{' || ch == '}' || ch == '(' || ch == ')')
                    {
                        // Tall glyph pattern
                        uint32_t h = (static_cast<uint32_t>(ch) * 2654435761u) >> 24;
                        mask = static_cast<uint8_t>(0xFF & (0xDB | (h & 0x24)));
                    }
                    else
                    {
                        // Lowercase / general glyph pattern: mostly rows 1..3
                        uint32_t h = (static_cast<uint32_t>(ch) * 2246822519u) >> 24;
                        mask = static_cast<uint8_t>(0x3C | (h & 0xC2));
                    }

                    for (int py = 0; py < kGlyphH; ++py)
                    {
                        for (int px = 0; px < kGlyphW; ++px)
                        {
                            int bit = py * kGlyphW + px;
                            bool on = ((mask >> bit) & 1) != 0;
                            size_t idx = (static_cast<size_t>(py) * texW + gi * kGlyphW + px) * 4;
                            pixels[idx + 0] = 255;
                            pixels[idx + 1] = 255;
                            pixels[idx + 2] = 255;
                            pixels[idx + 3] = on ? 225 : 0;
                        }
                    }
                }

                atlasTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, texW, texH);
                if (!atlasTex)
                    return false;
                SDL_SetTextureBlendMode(atlasTex, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(atlasTex, SDL_SCALEMODE_NEAREST);
                SDL_UpdateTexture(atlasTex, nullptr, pixels.data(), texW * 4);
                return true;
            }
        };

        MinimapGpuCache &gpuCache()
        {
            static MinimapGpuCache cache;
            return cache;
        }

        struct EnclosingSymbolCache
        {
            const TextBuffer *buf = nullptr;
            uint64_t version = 0;
            int cursorLine = -1;
            int symbolLine = -1;
            std::string symbolName;
        };

        EnclosingSymbolCache &symbolCache()
        {
            static EnclosingSymbolCache cache;
            return cache;
        }

        std::string trimLeftCopy(const std::string &s)
        {
            size_t i = 0;
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
                ++i;
            return s.substr(i);
        }

        std::string extractIdentAfterPrefix(const std::string &line, const char *prefix)
        {
            size_t plen = std::char_traits<char>::length(prefix);
            if (line.rfind(prefix, 0) != 0)
                return "";
            size_t i = plen;
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
                ++i;
            size_t start = i;
            while (i < line.size() && (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '_' || line[i] == ':'))
                ++i;
            return (i > start) ? line.substr(start, i - start) : "";
        }

        Color classifyMinimapLineColor(const std::string &trimmed, const UITheme &theme)
        {
            if (trimmed.empty())
                return theme.text.muted;
            if (trimmed[0] == '#' || trimmed.rfind("//", 0) == 0 || trimmed.rfind("/*", 0) == 0 || trimmed.rfind("--", 0) == 0)
                return theme.syntax.comment;
            if (trimmed.rfind("fn ", 0) == 0 || trimmed.rfind("def ", 0) == 0 || trimmed.rfind("function ", 0) == 0)
                return theme.syntax.function;
            if (trimmed.rfind("class ", 0) == 0 || trimmed.rfind("struct ", 0) == 0 || trimmed.rfind("module ", 0) == 0 ||
                trimmed.rfind("enum ", 0) == 0 || trimmed.rfind("namespace ", 0) == 0)
                return theme.syntax.type;
            if (trimmed.rfind("import ", 0) == 0 || trimmed.rfind("bring ", 0) == 0 || trimmed.rfind("from ", 0) == 0)
                return theme.syntax.preprocessor;
            if (trimmed.find('"') != std::string::npos || trimmed.find('\'') != std::string::npos)
                return theme.syntax.string;
            if (trimmed.rfind("if ", 0) == 0 || trimmed.rfind("for ", 0) == 0 || trimmed.rfind("while ", 0) == 0 ||
                trimmed.rfind("return", 0) == 0 || trimmed.rfind("elif ", 0) == 0 || trimmed.rfind("else", 0) == 0)
                return theme.syntax.keyword;
            return theme.text.secondary;
        }
    } // namespace

    void EditorMinimap::shutdown()
    {
        gpuCache().release();
    }

    int EditorMinimap::findEnclosingSymbolLine(const TextBuffer &buf, int cursorLine, std::string *nameOut)
    {
        if (nameOut)
            nameOut->clear();
        int total = buf.lineCount();
        if (total <= 0)
            return -1;
        int start = std::clamp(cursorLine, 0, total - 1);

        auto &sc = symbolCache();
        if (sc.buf == &buf && sc.version == buf.version() && sc.cursorLine == start)
        {
            if (nameOut)
                *nameOut = sc.symbolName;
            return sc.symbolLine;
        }

        for (int r = start; r >= 0; --r)
        {
            std::string trimmed = trimLeftCopy(buf.getLine(r));
            if (trimmed.empty())
                continue;

            static const char *kPrefixes[] = {"fn ", "def ", "function ", "class ", "struct ", "module ", "enum ", "namespace "};
            for (const char *pfx : kPrefixes)
            {
                std::string name = extractIdentAfterPrefix(trimmed, pfx);
                if (!name.empty())
                {
                    sc.buf = &buf;
                    sc.version = buf.version();
                    sc.cursorLine = start;
                    sc.symbolLine = r;
                    sc.symbolName = name;
                    if (nameOut)
                        *nameOut = std::move(name);
                    return r;
                }
            }
        }

        sc.buf = &buf;
        sc.version = buf.version();
        sc.cursorLine = start;
        sc.symbolLine = -1;
        sc.symbolName.clear();
        return -1;
    }

    std::string EditorMinimap::findEnclosingSymbol(const TextBuffer &buf, int cursorLine)
    {
        std::string name;
        findEnclosingSymbolLine(buf, cursorLine, &name);
        return name;
    }

    void EditorMinimap::renderBreadcrumbBar(UIRenderer &ui,
                                            const PixelRect &barRect,
                                            const std::string &filePath,
                                            const std::string &workspaceRoot,
                                            const std::string &symbolName,
                                            int symbolLine,
                                            const UITheme &theme,
                                            int hoverX,
                                            int hoverY,
                                            std::vector<BreadcrumbHit> &hitsOut)
    {
        hitsOut.clear();
        if (barRect.empty())
            return;

        ui.pushClip(barRect);
        ui.fillSurface(barRect, Color::lerp(theme.surfaces.editorBg, theme.surfaces.titleBarBg, 0.35f));
        ui.drawHairlineH(barRect.x, barRect.y + barRect.h - 1, barRect.w, theme.surfaces.borderSubtle);

        struct CrumbSeg
        {
            std::string label;
            std::string fullPath;
        };
        std::vector<CrumbSeg> parts;
        if (filePath.empty())
        {
            parts.push_back({"Untitled", ""});
        }
        else
        {
            std::error_code ec;
            fs::path fp(filePath);
            fs::path rel = (!workspaceRoot.empty()) ? fs::relative(fp, fs::path(workspaceRoot), ec) : fp;
            fs::path chosen = (!ec && !rel.empty() && rel.string().rfind("..", 0) != 0) ? rel : fp.filename();

            fs::path accum = (!workspaceRoot.empty() && chosen != fp.filename()) ? fs::path(workspaceRoot) : fp.parent_path();
            for (const auto &seg : chosen)
            {
                std::string s = seg.string();
                if (s.empty() || s == "." || s == "/")
                    continue;
                if (chosen != fp.filename())
                    accum /= seg;
                else
                    accum = fp;
                parts.push_back({s, accum.string()});
            }
            if (parts.size() > 3)
            {
                std::vector<CrumbSeg> trimmed;
                trimmed.push_back({"...", parts[parts.size() - 3].fullPath});
                trimmed.push_back(parts[parts.size() - 2]);
                trimmed.push_back(parts.back());
                parts = std::move(trimmed);
            }
        }

        const int smallH = ui.lineHeight(UIFontRole::UISmall);
        const int ty = barRect.y + (barRect.h - smallH) / 2;
        const float cy = static_cast<float>(barRect.y) + static_cast<float>(barRect.h) * 0.5f;
        int x = barRect.x + 10;

        auto drawChevron = [&](int cxPos)
        {
            float cx = static_cast<float>(cxPos);
            ui.drawLineThick(cx - 2.0f, cy - 3.2f, cx + 1.8f, cy, 1.15f, theme.text.muted);
            ui.drawLineThick(cx + 1.8f, cy, cx - 2.0f, cy + 3.2f, 1.15f, theme.text.muted);
        };

        for (size_t i = 0; i < parts.size(); ++i)
        {
            bool isFile = (i + 1 == parts.size());
            int textW = ui.measureText(parts[i].label, UIFontRole::UISmall).first;
            int segW = (isFile ? 16 : 0) + textW + 8;
            if (x + segW >= barRect.x + barRect.w - 8)
                break;

            PixelRect hitR{x, barRect.y + 2, segW, std::max(14, barRect.h - 4)};
            bool hov = (!parts[i].fullPath.empty() && hoverX >= 0 && hoverY >= 0 && hitR.contains(hoverX, hoverY));
            if (hov)
                ui.fillRoundedRect(hitR, 4.0f, theme.controls.itemHover);
            if (!parts[i].fullPath.empty())
                hitsOut.push_back({hitR, parts[i].fullPath, -1, false});

            int drawX = x + 4;
            if (isFile)
            {
                Color icCol = fileIconColor(parts[i].label, false);
                std::string glyph = fileIconForName(parts[i].label, false);
                FileIconRenderer::instance().drawFileIcon(ui, drawX, barRect.y + (barRect.h - 12) / 2,
                                                          12, parts[i].label, glyph, icCol);
                drawX += 16;
            }
            Color col = hov ? theme.text.primary : (isFile ? theme.text.primary : theme.text.secondary);
            ui.drawText(drawX, ty, parts[i].label, UIFontRole::UISmall, col, barRect.x + barRect.w - drawX - 8);
            x += segW;

            if (!isFile || !symbolName.empty())
            {
                if (x + 16 >= barRect.x + barRect.w - 8)
                    break;
                drawChevron(x + 6);
                x += 12;
            }
        }

        if (!symbolName.empty() && x + 28 < barRect.x + barRect.w - 8)
        {
            int symW = std::min(barRect.x + barRect.w - x - 8,
                                18 + ui.measureText(symbolName, UIFontRole::UISmall).first);
            PixelRect symR{x, barRect.y + 2, symW, std::max(14, barRect.h - 4)};
            bool hov = (symbolLine >= 0 && hoverX >= 0 && hoverY >= 0 && symR.contains(hoverX, hoverY));
            if (hov)
                ui.fillRoundedRect(symR, 4.0f, theme.controls.itemHover);
            if (symbolLine >= 0)
                hitsOut.push_back({symR, "", symbolLine, true});

            ui.fillCircle(static_cast<float>(x + 7), cy, 2.5f, theme.text.accent);
            ui.drawText(x + 14, ty, symbolName, UIFontRole::UISmall,
                        hov ? theme.text.primary : theme.text.accent,
                        std::max(16, symR.w - 16));
        }

        ui.popClip();
    }

    void EditorMinimap::renderMinimap(UIRenderer &ui,
                                      const PixelRect &mm,
                                      const TextBuffer &buf,
                                      const EditorView *view,
                                      int scrollRow,
                                      int visibleRows,
                                      int cursorLine,
                                      const UITheme &theme,
                                      bool hovered)
    {
        if (mm.empty())
            return;

        const int totalLines = std::max(1, buf.lineCount());
        ui.pushClip(mm);
        ui.fillSurface(mm, theme.surfaces.editorBg);
        ui.drawHairlineV(mm.x, mm.y, mm.h, theme.surfaces.borderSubtle);

        constexpr int kLinePitch = 5; // 4px glyph + 1px row gap
        const bool useGlyphAtlas = gpuCache().ensureAtlas(ui.sdlRenderer());
        const int pitch = useGlyphAtlas ? kLinePitch : 3;
        const int maxDrawLines = std::max(1, mm.h / pitch);

        int startLine = 0;
        if (totalLines > maxDrawLines)
        {
            int maxScroll = std::max(1, totalLines - visibleRows);
            float frac = std::clamp(static_cast<float>(scrollRow) / static_cast<float>(maxScroll), 0.0f, 1.0f);
            startLine = static_cast<int>(std::lround(frac * static_cast<float>(totalLines - maxDrawLines)));
        }
        const int endLine = std::min(totalLines, startLine + maxDrawLines);

        // Translucent git diff bands behind minimap glyphs
        if (view && !view->diffMarkers().empty())
        {
            const auto &markers = view->diffMarkers();
            for (const auto &[line1, status] : markers)
            {
                int ln = line1 - 1;
                if (ln < startLine || ln >= endLine)
                    continue;
                Color bandCol{0, 0, 0, 0};
                if (status == DiffLineStatus::ADDED)
                    bandCol = Color{63, 185, 80, 60};
                else if (status == DiffLineStatus::DELETED)
                    bandCol = Color{248, 81, 73, 60};
                else if (status == DiffLineStatus::MODIFIED)
                    bandCol = Color{210, 153, 34, 55};
                if (bandCol.a > 0)
                {
                    int by = mm.y + (ln - startLine) * pitch;
                    ui.fillRect({mm.x + 1, by, mm.w - 2, pitch}, bandCol);
                }
            }
        }

        if (useGlyphAtlas)
        {
            auto &cache = gpuCache();
            bool cacheValid = (cache.buf == &buf &&
                               cache.version == buf.version() &&
                               cache.startLine == startLine &&
                               cache.maxDrawLines == maxDrawLines &&
                               cache.rect.x == mm.x && cache.rect.y == mm.y &&
                               cache.rect.w == mm.w && cache.rect.h == mm.h &&
                               cache.themeId == theme.id);

            if (!cacheValid)
            {
                cache.buf = &buf;
                cache.version = buf.version();
                cache.startLine = startLine;
                cache.maxDrawLines = maxDrawLines;
                cache.rect = mm;
                cache.themeId = theme.id;
                cache.verts.clear();
                cache.indices.clear();

                const int padX = 5;
                const int maxCols = std::min(kMaxMinimapCols, std::max(1, (mm.w - padX * 2) / kGlyphW));
                const float invTexW = 1.0f / static_cast<float>(kNumGlyphs * kGlyphW);

                for (int ln = startLine; ln < endLine; ++ln)
                {
                    const std::string &txt = buf.getLine(ln);
                    if (txt.empty())
                        continue;

                    const std::vector<ColoredSpan> *spans = view ? &view->lineSyntaxSpans(ln) : nullptr;
                    size_t spanIdx = 0;

                    const float py = static_cast<float>(mm.y + (ln - startLine) * kLinePitch);
                    int col = 0;
                    for (size_t si = 0; si < txt.size() && col < maxCols; ++si)
                    {
                        unsigned char ch = static_cast<unsigned char>(txt[si]);
                        if (ch == '\t')
                        {
                            col += 4;
                            continue;
                        }
                        if (ch <= ' ' || ch > kLastAscii)
                        {
                            ++col;
                            continue;
                        }

                        Color colTint = theme.text.secondary;
                        if (spans && !spans->empty())
                        {
                            while (spanIdx < spans->size() && (*spans)[spanIdx].endCol <= static_cast<int>(si))
                                ++spanIdx;
                            if (spanIdx < spans->size() &&
                                (*spans)[spanIdx].startCol <= static_cast<int>(si) &&
                                static_cast<int>(si) < (*spans)[spanIdx].endCol)
                            {
                                colTint = (*spans)[spanIdx].fg;
                            }
                        }

                        const int gi = ch - kFirstAscii;
                        const float u0 = static_cast<float>(gi * kGlyphW) * invTexW;
                        const float u1 = static_cast<float>((gi + 1) * kGlyphW) * invTexW;
                        const float px = static_cast<float>(mm.x + padX + col * kGlyphW);

                        SDL_FColor fc{
                            colTint.r / 255.0f,
                            colTint.g / 255.0f,
                            colTint.b / 255.0f,
                            0.72f};

                        int baseV = static_cast<int>(cache.verts.size());
                        cache.verts.push_back({{px, py}, fc, {u0, 0.0f}});
                        cache.verts.push_back({{px + kGlyphW, py}, fc, {u1, 0.0f}});
                        cache.verts.push_back({{px + kGlyphW, py + kGlyphH}, fc, {u1, 1.0f}});
                        cache.verts.push_back({{px, py + kGlyphH}, fc, {u0, 1.0f}});
                        cache.indices.push_back(baseV + 0);
                        cache.indices.push_back(baseV + 1);
                        cache.indices.push_back(baseV + 2);
                        cache.indices.push_back(baseV + 0);
                        cache.indices.push_back(baseV + 2);
                        cache.indices.push_back(baseV + 3);

                        ++col;
                    }
                }
            }

            if (!cache.verts.empty())
            {
                SDL_RenderGeometry(ui.sdlRenderer(), cache.atlasTex,
                                   cache.verts.data(), static_cast<int>(cache.verts.size()),
                                   cache.indices.data(), static_cast<int>(cache.indices.size()));
            }
        }
        else
        {
            // Fast colored-bar fallback for very large files (>10,000 lines)
            const int padX = 5;
            const int maxBarW = std::max(8, mm.w - padX * 2);
            for (int ln = startLine; ln < endLine; ++ln)
            {
                const std::string &txt = buf.getLine(ln);
                if (txt.empty())
                    continue;
                int indent = 0;
                while (indent < static_cast<int>(txt.size()) && (txt[indent] == ' ' || txt[indent] == '\t'))
                    indent += (txt[indent] == '\t') ? 4 : 1;
                if (indent >= static_cast<int>(txt.size()))
                    continue;
                std::string trimmed = txt.substr(indent, std::min<size_t>(txt.size() - indent, 40));
                Color c = classifyMinimapLineColor(trimmed, theme);
                int bx = mm.x + padX + std::min(maxBarW - 4, indent);
                int bw = std::clamp(static_cast<int>(txt.size()) - indent, 2, std::max(2, mm.x + mm.w - padX - bx));
                int by = mm.y + (ln - startLine) * pitch;
                ui.fillRect({bx, by, bw, 2}, c.withAlpha(140));
            }
        }

        // Decoupled cursor marker + translucent viewport slider layer
        if (cursorLine >= startLine && cursorLine < endLine)
        {
            int cy = mm.y + (cursorLine - startLine) * pitch;
            ui.fillRect({mm.x + 1, cy, mm.w - 2, 2}, theme.text.accent.withAlpha(170));
        }

        int denom = std::max(1, (totalLines <= maxDrawLines) ? totalLines : maxDrawLines);
        int sliderTop = mm.y + ((std::clamp(scrollRow, startLine, endLine) - startLine) * mm.h) / denom;
        int sliderH = std::max(18, (std::min(visibleRows, std::max(1, endLine - startLine)) * mm.h) / denom);
        sliderTop = std::clamp(sliderTop, mm.y, std::max(mm.y, mm.y + mm.h - sliderH));

        Color sliderCol = hovered
                              ? theme.editor.minimapSlider.withAlpha(std::min<int>(255, theme.editor.minimapSlider.a + 35))
                              : theme.editor.minimapSlider;
        ui.fillRect({mm.x + 1, sliderTop, mm.w - 2, sliderH}, sliderCol);
        ui.drawHairlineH(mm.x + 1, sliderTop, mm.w - 2, theme.surfaces.borderSubtle);
        ui.drawHairlineH(mm.x + 1, sliderTop + sliderH - 1, mm.w - 2, theme.surfaces.borderSubtle);

        ui.popClip();
    }

    int EditorMinimap::targetScrollRow(const PixelRect &mm, int py, int totalLines, int visibleRows)
    {
        if (mm.empty() || totalLines <= visibleRows)
            return 0;
        float ratio = std::clamp(static_cast<float>(py - mm.y) / static_cast<float>(std::max(1, mm.h)), 0.0f, 1.0f);
        int maxScroll = std::max(0, totalLines - visibleRows);
        return std::clamp(static_cast<int>(std::lround(ratio * static_cast<float>(maxScroll))), 0, maxScroll);
    }
} // namespace xterm
