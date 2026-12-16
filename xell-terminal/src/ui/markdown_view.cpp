#include "markdown_view.hpp"
#include "ui_button.hpp"

#include <cmark-gfm.h>
#include <cmark-gfm-extension_api.h>
#include <cmark-gfm-core-extensions.h>
// table.h / strikethrough.h declare C globals (CMARK_NODE_TABLE, ...)
// without extern "C"; MSVC would look for C++-mangled names.
extern "C"
{
#include <table.h>
#include <strikethrough.h>
}

#include <algorithm>
#include <cstring>
#include <sstream>
#include <vector>

namespace xterm
{
    namespace
    {
        struct InlineRun
        {
            std::string text;
            bool bold = false;
            bool code = false;
            bool strike = false;
            bool link = false;
            std::string url;
        };

        void collectInlineRuns(cmark_node *node,
                               bool bold,
                               bool strike,
                               bool link,
                               const std::string &linkUrl,
                               std::vector<InlineRun> &out)
        {
            for (cmark_node *ch = cmark_node_first_child(node); ch; ch = cmark_node_next(ch))
            {
                cmark_node_type t = cmark_node_get_type(ch);
                if (t == CMARK_NODE_TEXT)
                {
                    const char *lit = cmark_node_get_literal(ch);
                    if (lit && *lit)
                        out.push_back({lit, bold, false, strike, link, linkUrl});
                }
                else if (t == CMARK_NODE_CODE)
                {
                    const char *lit = cmark_node_get_literal(ch);
                    if (lit && *lit)
                        out.push_back({lit, false, true, strike, link, link ? linkUrl : std::string{}});
                }
                else if (t == CMARK_NODE_SOFTBREAK)
                {
                    out.push_back({" ", bold, false, strike, link, linkUrl});
                }
                else if (t == CMARK_NODE_LINEBREAK)
                {
                    out.push_back({"\n", bold, false, strike, link, linkUrl});
                }
                else if (t == CMARK_NODE_STRONG)
                {
                    collectInlineRuns(ch, true, strike, link, linkUrl, out);
                }
                else if (t == CMARK_NODE_EMPH)
                {
                    collectInlineRuns(ch, bold, strike, link, linkUrl, out);
                }
                else if (t == CMARK_NODE_LINK)
                {
                    const char *u = cmark_node_get_url(ch);
                    std::string nextUrl = (u && *u) ? u : linkUrl;
                    collectInlineRuns(ch, bold, strike, true, nextUrl, out);
                }
                else if (t == CMARK_NODE_STRIKETHROUGH)
                {
                    collectInlineRuns(ch, bold, true, link, linkUrl, out);
                }
                else
                {
                    collectInlineRuns(ch, bold, strike, link, linkUrl, out);
                }
            }
        }

        // Split inline runs into wrapped visual lines fitting maxW
        std::vector<std::vector<InlineRun>> wrapInlineRuns(UIRenderer &ui,
                                                           const std::vector<InlineRun> &runs,
                                                           UIFontRole baseRole,
                                                           int maxW)
        {
            std::vector<std::vector<InlineRun>> lines(1);
            int curW = 0;

            auto pushToken = [&](const std::string &tok, const InlineRun &style)
            {
                if (tok == "\n")
                {
                    lines.emplace_back();
                    curW = 0;
                    return;
                }
                UIFontRole role = style.code ? UIFontRole::MonoSmall
                                             : (style.bold ? UIFontRole::UISemiBold : baseRole);
                int w = ui.measureText(tok, role).first + (style.code ? 10 : 0);

                if (!lines.back().empty() && curW + w > maxW && tok != " ")
                {
                    lines.emplace_back();
                    curW = 0;
                    if (tok == " ")
                        return;
                }
                if (lines.back().empty() && tok == " ")
                    return;

                if (!lines.back().empty() &&
                    lines.back().back().bold == style.bold &&
                    lines.back().back().code == style.code &&
                    lines.back().back().strike == style.strike &&
                    lines.back().back().link == style.link &&
                    lines.back().back().url == style.url &&
                    !style.code)
                {
                    lines.back().back().text += tok;
                }
                else
                {
                    InlineRun r = style;
                    r.text = tok;
                    lines.back().push_back(std::move(r));
                }
                curW += w;
            };

            for (const auto &run : runs)
            {
                if (run.code)
                {
                    pushToken(run.text, run);
                    continue;
                }
                size_t i = 0;
                while (i < run.text.size())
                {
                    if (run.text[i] == '\n')
                    {
                        pushToken("\n", run);
                        ++i;
                    }
                    else if (run.text[i] == ' ' || run.text[i] == '\t')
                    {
                        while (i < run.text.size() && (run.text[i] == ' ' || run.text[i] == '\t'))
                            ++i;
                        pushToken(" ", run);
                    }
                    else
                    {
                        size_t start = i;
                        while (i < run.text.size() && run.text[i] != ' ' && run.text[i] != '\t' && run.text[i] != '\n')
                            ++i;
                        pushToken(run.text.substr(start, i - start), run);
                    }
                }
            }
            return lines;
        }

        int drawWrappedRuns(UIRenderer &ui,
                            int x,
                            int startY,
                            int scrollY,
                            const PixelRect &area,
                            bool actuallyDraw,
                            const std::vector<std::vector<InlineRun>> &lines,
                            UIFontRole baseRole,
                            Color baseCol,
                            const UITheme &theme,
                            int lineExtraGap = 4,
                            std::vector<MarkdownLinkHit> *linkHitsOut = nullptr,
                            int hoverX = -1,
                            int hoverY = -1,
                            std::vector<SurfaceRect> *surfacesOut = nullptr,
                            std::uint64_t *surfaceSeq = nullptr)
        {
            const int baseH = ui.lineHeight(baseRole);
            const int codeH = ui.lineHeight(UIFontRole::MonoSmall);
            int y = startY;

            for (const auto &lineRuns : lines)
            {
                int drawY = area.y + y - scrollY;
                if (actuallyDraw && drawY + baseH >= area.y && drawY <= area.y + area.h)
                {
                    int curX = x;
                    for (const auto &sp : lineRuns)
                    {
                        if (sp.code)
                        {
                            int w = ui.measureText(sp.text, UIFontRole::MonoSmall).first;
                            int cy = drawY + std::max(0, (baseH - codeH) / 2);
                            ui.fillRoundedRect({curX, cy - 1, w + 8, codeH + 2}, 4.0f, theme.ai.codeBlockBg);
                            ui.drawText(curX + 4, cy, sp.text, UIFontRole::MonoSmall, theme.text.accent);
                            if (sp.link && !sp.url.empty() && linkHitsOut)
                                linkHitsOut->push_back({{curX, cy - 1, w + 8, codeH + 2}, sp.url});
                            curX += w + 10;
                        }
                        else
                        {
                            UIFontRole role = sp.bold ? UIFontRole::UISemiBold : baseRole;
                            int w = ui.measureText(sp.text, role).first;
                            PixelRect hitR{curX, drawY, w, baseH};
                            bool linkHov = (sp.link && !sp.url.empty() && hoverX >= 0 && hoverY >= 0 && hitR.contains(hoverX, hoverY));
                            Color col = sp.link ? (linkHov ? theme.text.primary : theme.text.accent)
                                                : (sp.bold ? theme.text.primary : baseCol);
                            ui.drawText(curX, drawY, sp.text, role, col);
                            if (sp.strike && w > 0)
                                ui.drawHairlineH(curX, drawY + baseH / 2, w, col);
                            if (sp.link && w > 0)
                                ui.drawHairlineH(curX, drawY + baseH - 1, w, col.withAlpha(linkHov ? 230 : 150));
                            if (sp.link && !sp.url.empty() && linkHitsOut)
                                linkHitsOut->push_back({hitR, sp.url});
                            curX += w;
                        }
                    }
                    if (surfacesOut && surfaceSeq && drawY >= area.y && drawY + baseH <= area.y + area.h)
                    {
                        int lineW = std::min(curX - x, area.x + area.w - x);
                        if (lineW >= 24)
                        {
                            surfacesOut->push_back({(*surfaceSeq)++, static_cast<float>(x), static_cast<float>(drawY),
                                                    static_cast<float>(lineW), static_cast<float>(baseH),
                                                    SurfaceKind::CodeLineWalkable});
                        }
                    }
                }
                else if (surfaceSeq)
                {
                    ++(*surfaceSeq);
                }
                y += baseH + lineExtraGap;
            }
            return y - startY;
        }

        // Wrap text into lines that fit width w: break at spaces, hard-break
        // words longer than w (UTF-8 aware). Honors embedded '\n'.
        std::vector<std::string> wrapPlain(UIRenderer &ui, const std::string &text, UIFontRole role, int w)
        {
            std::vector<std::string> out;
            w = std::max(8, w);
            auto fits = [&](const std::string &s)
            { return ui.measureText(s, role).first <= w; };
            size_t start = 0;
            while (start <= text.size())
            {
                size_t nl = text.find('\n', start);
                std::string para = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
                std::string cur;
                auto flush = [&]()
                { out.push_back(cur); cur.clear(); };
                size_t i = 0;
                while (i < para.size())
                {
                    size_t j = i;
                    bool sp = (para[i] == ' ' || para[i] == '\t');
                    while (j < para.size() && ((para[j] == ' ' || para[j] == '\t') == sp))
                        ++j;
                    std::string tok = para.substr(i, j - i);
                    i = j;
                    if (fits(cur + tok))
                    {
                        cur += tok;
                        continue;
                    }
                    if (sp)
                    {
                        if (!cur.empty())
                            flush();
                        continue;
                    }
                    if (!cur.empty())
                        flush();
                    if (fits(tok))
                    {
                        cur = tok;
                        continue;
                    }
                    // hard-break an over-long word by codepoint
                    size_t k = 0;
                    while (k < tok.size())
                    {
                        size_t n = 1;
                        while (k + n < tok.size() && (static_cast<unsigned char>(tok[k + n]) & 0xC0) == 0x80)
                            ++n;
                        if (!cur.empty() && !fits(cur + tok.substr(k, n)))
                            flush();
                        cur += tok.substr(k, n);
                        k += n;
                    }
                }
                out.push_back(cur);
                if (nl == std::string::npos)
                    break;
                start = nl + 1;
            }
            if (out.empty())
                out.emplace_back();
            return out;
        }

        struct RenderCtx
        {
            UIRenderer &ui;
            const PixelRect &area;
            int scrollY;
            const UITheme &theme;
            std::vector<MarkdownCopyHit> &copyHits;
            int hoverX;
            int hoverY;
            int copiedBlockIdx;
            Color bodyCol;
            bool actuallyDraw;
            int y = 0;
            int codeBlockIndex = 0;
            std::vector<MarkdownLinkHit> *linkHits = nullptr;
            std::vector<SurfaceRect> *surfacesOut = nullptr;
            std::uint64_t surfaceSeq = 0x500000ULL;
        };

        void renderBlockNode(RenderCtx &ctx, cmark_node *node, int xOffset, int maxW, bool insideQuote);

        void renderListNode(RenderCtx &ctx, cmark_node *listNode, int xOffset, int maxW)
        {
            const bool ordered = (cmark_node_get_list_type(listNode) == CMARK_ORDERED_LIST);
            int num = cmark_node_get_list_start(listNode);
            const int regH = ctx.ui.lineHeight(UIFontRole::UIRegular);
            const int indent = 18;

            for (cmark_node *item = cmark_node_first_child(listNode); item; item = cmark_node_next(item))
            {
                if (cmark_node_get_type(item) != CMARK_NODE_ITEM)
                    continue;

                const char *typeStr = cmark_node_get_type_string(item);
                const bool isTask = (typeStr && std::strcmp(typeStr, "tasklist") == 0);
                const bool taskChecked = isTask && cmark_gfm_extensions_get_tasklist_item_checked(item);

                int markerDrawY = ctx.area.y + ctx.y - ctx.scrollY;
                if (ctx.actuallyDraw && markerDrawY + regH >= ctx.area.y && markerDrawY <= ctx.area.y + ctx.area.h)
                {
                    int mx = ctx.area.x + xOffset;
                    if (isTask)
                    {
                        PixelRect box{mx + 1, markerDrawY + (regH - 12) / 2, 12, 12};
                        ctx.ui.strokeRoundedRect(box, 2.5f, taskChecked ? ctx.theme.text.accent : ctx.theme.text.muted, 1.2f);
                        if (taskChecked)
                        {
                            ctx.ui.fillRoundedRect(box, 2.5f, ctx.theme.text.accent.withAlpha(70));
                            ctx.ui.drawLineThick(box.x + 2.5f, box.y + 6.0f, box.x + 5.0f, box.y + 8.5f, 1.3f, ctx.theme.text.accent);
                            ctx.ui.drawLineThick(box.x + 5.0f, box.y + 8.5f, box.x + 9.5f, box.y + 3.5f, 1.3f, ctx.theme.text.accent);
                        }
                        if (ctx.surfacesOut && box.y >= ctx.area.y && box.y + box.h <= ctx.area.y + ctx.area.h)
                        {
                            ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(box.x), static_cast<float>(box.y),
                                                        static_cast<float>(box.w), static_cast<float>(box.h),
                                                        SurfaceKind::Obstacle});
                        }
                    }
                    else if (ordered)
                    {
                        ctx.ui.drawText(mx, markerDrawY, std::to_string(num) + ".", UIFontRole::UISmall, ctx.theme.text.accent);
                    }
                    else
                    {
                        ctx.ui.fillCircle(static_cast<float>(mx + 6), static_cast<float>(markerDrawY + regH / 2),
                                          2.3f, ctx.theme.text.accent);
                    }
                }
                ++num;

                for (cmark_node *ch = cmark_node_first_child(item); ch; ch = cmark_node_next(ch))
                    renderBlockNode(ctx, ch, xOffset + indent, std::max(40, maxW - indent), false);
            }
            ctx.y += 4;
        }

        void renderTableNode(RenderCtx &ctx, cmark_node *tableNode, int xOffset, int maxW)
        {
            const int cols = cmark_gfm_extensions_get_table_columns(tableNode);
            if (cols == 0)
                return;

            const int smallH = ctx.ui.lineHeight(UIFontRole::UISmall);
            const int lineStep = smallH + 2;
            const int cellPadX = 8;
            const int cellPadY = 5;
            const int tableX = ctx.area.x + xOffset;

            // Gather cell text per row.
            struct Row
            {
                bool hdr;
                std::vector<std::string> cells;
            };
            std::vector<Row> rows;
            for (cmark_node *row = cmark_node_first_child(tableNode); row; row = cmark_node_next(row))
            {
                if (cmark_node_get_type(row) != CMARK_NODE_TABLE_ROW)
                    continue;
                Row r;
                r.hdr = (cmark_gfm_extensions_get_table_row_is_header(row) != 0);
                for (cmark_node *cell = cmark_node_first_child(row); cell && static_cast<int>(r.cells.size()) < cols;
                     cell = cmark_node_next(cell))
                {
                    std::vector<InlineRun> runs;
                    collectInlineRuns(cell, r.hdr, false, false, "", runs);
                    std::string flat;
                    for (const auto &rn : runs)
                        flat += rn.text;
                    r.cells.push_back(std::move(flat));
                }
                r.cells.resize(cols);
                rows.push_back(std::move(r));
            }

            // Column widths: content-based, shrunk to fit maxW (cells then wrap).
            std::vector<int> natural(cols, 36);
            for (const auto &r : rows)
                for (int c = 0; c < cols; ++c)
                {
                    int w = 0;
                    size_t st = 0;
                    const std::string &t = r.cells[c];
                    while (st <= t.size())
                    {
                        size_t nl = t.find('\n', st);
                        w = std::max(w, ctx.ui.measureText(t.substr(st, nl == std::string::npos ? std::string::npos : nl - st),
                                                           r.hdr ? UIFontRole::UISemiBold : UIFontRole::UISmall).first);
                        if (nl == std::string::npos)
                            break;
                        st = nl + 1;
                    }
                    natural[c] = std::max(natural[c], w + cellPadX * 2);
                }
            std::vector<int> colW = natural;
            int total = 0;
            for (int w : colW)
                total += w;
            if (total > maxW)
            {
                // Water-fill: columns narrower than the fair share keep their size.
                const int minW = 36;
                std::vector<bool> fixed(cols, false);
                int remaining = std::max(maxW, minW * cols);
                int free = cols;
                bool changed = true;
                while (changed && free > 0)
                {
                    changed = false;
                    int share = remaining / free;
                    for (int c = 0; c < cols; ++c)
                        if (!fixed[c] && natural[c] <= share)
                        {
                            fixed[c] = true;
                            colW[c] = natural[c];
                            remaining -= natural[c];
                            --free;
                            changed = true;
                        }
                }
                if (free > 0)
                {
                    int share = std::max(minW, remaining / free);
                    for (int c = 0; c < cols; ++c)
                        if (!fixed[c])
                            colW[c] = share;
                }
            }
            int tableW = 0;
            for (int w : colW)
                tableW += w;

            // Wrap every cell, derive row heights.
            std::vector<std::vector<std::vector<std::string>>> wrapped(rows.size());
            std::vector<int> rowH(rows.size());
            int tableH = 0;
            for (size_t ri = 0; ri < rows.size(); ++ri)
            {
                int maxLines = 1;
                for (int c = 0; c < cols; ++c)
                {
                    wrapped[ri].push_back(wrapPlain(ctx.ui, rows[ri].cells[c],
                                                    rows[ri].hdr ? UIFontRole::UISemiBold : UIFontRole::UISmall,
                                                    colW[c] - cellPadX * 2));
                    maxLines = std::max(maxLines, static_cast<int>(wrapped[ri][c].size()));
                }
                rowH[ri] = maxLines * lineStep + cellPadY * 2 - 2;
                tableH += rowH[ri];
            }

            const int topDrawY = ctx.area.y + ctx.y - ctx.scrollY;
            if (ctx.actuallyDraw && topDrawY + tableH >= ctx.area.y && topDrawY <= ctx.area.y + ctx.area.h)
            {
                ctx.ui.fillRoundedRect({tableX, topDrawY, tableW, tableH}, 6.0f, ctx.theme.ai.codeBlockBg);
                ctx.ui.strokeRoundedRect({tableX, topDrawY, tableW, tableH}, 6.0f, ctx.theme.surfaces.borderSubtle, 1.0f);
                if (ctx.surfacesOut && tableW >= 24 && topDrawY >= ctx.area.y && topDrawY <= ctx.area.y + ctx.area.h)
                {
                    ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(tableX), static_cast<float>(topDrawY),
                                                static_cast<float>(tableW), 2.0f, SurfaceKind::PanelTop});
                }
            }

            int yOff = 0;
            for (size_t ri = 0; ri < rows.size(); ++ri)
            {
                const bool isHdr = rows[ri].hdr;
                const int rh = rowH[ri];
                int ry = ctx.area.y + ctx.y + yOff - ctx.scrollY;

                if (ctx.actuallyDraw && ry + rh >= ctx.area.y && ry <= ctx.area.y + ctx.area.h)
                {
                    if (isHdr)
                        ctx.ui.fillRect({tableX + 1, ry + 1, tableW - 2, rh - 1}, ctx.theme.controls.itemHover);
                    if (ri > 0)
                        ctx.ui.drawHairlineH(tableX, ry, tableW, ctx.theme.surfaces.borderSubtle);
                    if (ctx.surfacesOut && ri > 0 && tableW >= 24 && ry >= ctx.area.y && ry <= ctx.area.y + ctx.area.h)
                    {
                        ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(tableX), static_cast<float>(ry),
                                                    static_cast<float>(tableW), 2.0f, SurfaceKind::PanelTop});
                    }

                    int cx = tableX;
                    for (int c = 0; c < cols; ++c)
                    {
                        if (c > 0)
                            ctx.ui.drawHairlineV(cx, ry, rh, ctx.theme.surfaces.borderSubtle);
                        int ly = ry + cellPadY - 1;
                        for (const auto &line : wrapped[ri][c])
                        {
                            ctx.ui.drawText(cx + cellPadX, ly, line,
                                            isHdr ? UIFontRole::UISemiBold : UIFontRole::UISmall,
                                            isHdr ? ctx.theme.text.primary : ctx.bodyCol,
                                            colW[c] - cellPadX);
                            ly += lineStep;
                        }
                        cx += colW[c];
                    }
                }
                yOff += rh;
            }
            ctx.y += tableH + 8;
        }

        void renderBlockNode(RenderCtx &ctx, cmark_node *node, int xOffset, int maxW, bool insideQuote)
        {
            cmark_node_type t = cmark_node_get_type(node);

            if (t == CMARK_NODE_THEMATIC_BREAK)
            {
                int drawY = ctx.area.y + ctx.y - ctx.scrollY;
                if (ctx.actuallyDraw && drawY + 6 >= ctx.area.y && drawY <= ctx.area.y + ctx.area.h)
                {
                    ctx.ui.drawHairlineH(ctx.area.x + xOffset, drawY + 5, maxW, ctx.theme.surfaces.borderSubtle);
                    if (ctx.surfacesOut && maxW >= 24 && drawY + 5 >= ctx.area.y && drawY + 5 <= ctx.area.y + ctx.area.h)
                    {
                        ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(ctx.area.x + xOffset),
                                                    static_cast<float>(drawY + 5), static_cast<float>(maxW), 2.0f,
                                                    SurfaceKind::PanelTop});
                    }
                }
                ctx.y += 12;
                return;
            }

            if (t == CMARK_NODE_CODE_BLOCK)
            {
                const char *info = cmark_node_get_fence_info(node);
                const char *lit = cmark_node_get_literal(node);
                std::string lang = info ? info : "";
                std::string code = lit ? lit : "";
                while (!code.empty() && code.back() == '\n')
                    code.pop_back();

                std::vector<std::string> codeLines;
                std::istringstream iss(code);
                std::string ln;
                while (std::getline(iss, ln))
                    codeLines.push_back(ln);
                if (codeLines.empty())
                    codeLines.push_back("");
                {
                    std::vector<std::string> vis;
                    for (const auto &cl : codeLines)
                    {
                        auto parts = wrapPlain(ctx.ui, cl, UIFontRole::MonoSmall, std::max(20, maxW - 20));
                        for (auto &pt : parts)
                            vis.push_back(std::move(pt));
                    }
                    codeLines = std::move(vis);
                }

                const int smallH = ctx.ui.lineHeight(UIFontRole::UISmall);
                const int codeH = ctx.ui.lineHeight(UIFontRole::MonoSmall);
                const int pad = 10;
                const int hdrH = 24;
                const int lineStep = codeH + 3;
                int boxH = hdrH + pad + static_cast<int>(codeLines.size()) * lineStep + pad - 4;
                int drawY = ctx.area.y + ctx.y - ctx.scrollY;

                if (ctx.actuallyDraw && drawY + boxH >= ctx.area.y && drawY <= ctx.area.y + ctx.area.h)
                {
                    PixelRect card{ctx.area.x + xOffset, drawY, maxW, boxH};
                    ctx.ui.fillRoundedRect(card, 7.0f, ctx.theme.ai.codeBlockBg);
                    ctx.ui.strokeRoundedRect(card, 7.0f, ctx.theme.ai.codeBlockBorder, 1.0f);
                    ctx.ui.drawHairlineH(card.x, card.y + hdrH, card.w, ctx.theme.surfaces.borderSubtle);

                    std::string langLbl = lang.empty() ? "code" : lang;
                    ctx.ui.drawText(card.x + 10, card.y + (hdrH - smallH) / 2, langLbl, UIFontRole::UISmall, ctx.theme.text.muted);

                    bool isCopied = (ctx.copiedBlockIdx == ctx.codeBlockIndex);
                    std::string copyLbl = isCopied ? "Copied" : "Copy";
                    int cw = std::max(44, ctx.ui.measureText(copyLbl, UIFontRole::UISmall).first + 14);
                    PixelRect copyBtn{card.x + card.w - cw - 6, card.y + 3, cw, hdrH - 6};
                    ButtonSpec copySpec;
                    copySpec.label = copyLbl;
                    copySpec.variant = isCopied ? ButtonVariant::Success : ButtonVariant::Secondary;
                    copySpec.size = ButtonSize::Compact;
                    copySpec.radius = 4.0f;
                    ButtonState copyState;
                    copyState.hovered = (ctx.hoverX >= 0 && ctx.hoverY >= 0 && copyBtn.contains(ctx.hoverX, ctx.hoverY));
                    UIButton::draw(ctx.ui, copyBtn, copySpec, copyState, ctx.theme);

                    for (size_t li = 0; li < codeLines.size(); ++li)
                    {
                        int ly = card.y + hdrH + pad - 2 + static_cast<int>(li) * lineStep;
                        ctx.ui.drawText(card.x + 10, ly, codeLines[li], UIFontRole::MonoSmall,
                                        ctx.theme.text.primary, card.w);
                        if (ctx.surfacesOut && !codeLines[li].empty() && ly >= ctx.area.y && ly + codeH <= ctx.area.y + ctx.area.h)
                        {
                            int lw = std::min(card.w - 20, ctx.ui.measureText(codeLines[li], UIFontRole::MonoSmall).first);
                            if (lw >= 24)
                            {
                                ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(card.x + 10),
                                                            static_cast<float>(ly), static_cast<float>(lw),
                                                            static_cast<float>(codeH), SurfaceKind::CodeLineWalkable});
                            }
                        }
                    }
                    if (ctx.surfacesOut)
                    {
                        if (card.w >= 24 && card.y >= ctx.area.y && card.y <= ctx.area.y + ctx.area.h)
                        {
                            ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(card.x),
                                                        static_cast<float>(card.y), static_cast<float>(card.w),
                                                        2.0f, SurfaceKind::PanelTop});
                        }
                        if (copyBtn.y >= ctx.area.y && copyBtn.y + copyBtn.h <= ctx.area.y + ctx.area.h)
                        {
                            ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(copyBtn.x),
                                                        static_cast<float>(copyBtn.y), static_cast<float>(copyBtn.w),
                                                        static_cast<float>(copyBtn.h), SurfaceKind::Obstacle});
                        }
                    }
                    ctx.copyHits.push_back({copyBtn, std::move(code), ctx.codeBlockIndex});
                }
                ++ctx.codeBlockIndex;
                ctx.y += boxH + 8;
                return;
            }

            if (t == CMARK_NODE_HEADING)
            {
                int lvl = cmark_node_get_heading_level(node);
                std::vector<InlineRun> runs;
                collectInlineRuns(node, true, false, false, "", runs);
                auto wrapped = wrapInlineRuns(ctx.ui, runs, UIFontRole::UISemiBold, maxW);
                Color hCol = (lvl == 2) ? ctx.theme.text.accent : ctx.theme.text.primary;
                ctx.y += drawWrappedRuns(ctx.ui, ctx.area.x + xOffset, ctx.y, ctx.scrollY, ctx.area,
                                         ctx.actuallyDraw, wrapped, UIFontRole::UISemiBold, hCol, ctx.theme, 4,
                                         ctx.linkHits, ctx.hoverX, ctx.hoverY, ctx.surfacesOut, &ctx.surfaceSeq);
                if (lvl == 1)
                {
                    int hrY = ctx.area.y + ctx.y - ctx.scrollY;
                    if (ctx.actuallyDraw && hrY >= ctx.area.y && hrY <= ctx.area.y + ctx.area.h)
                    {
                        ctx.ui.drawHairlineH(ctx.area.x + xOffset, hrY, maxW, ctx.theme.surfaces.borderSubtle);
                        if (ctx.surfacesOut && maxW >= 24)
                        {
                            ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(ctx.area.x + xOffset),
                                                        static_cast<float>(hrY), static_cast<float>(maxW),
                                                        2.0f, SurfaceKind::PanelTop});
                        }
                    }
                    ctx.y += 6;
                }
                ctx.y += 4;
                return;
            }

            if (t == CMARK_NODE_PARAGRAPH)
            {
                std::vector<InlineRun> runs;
                collectInlineRuns(node, false, false, false, "", runs);
                auto wrapped = wrapInlineRuns(ctx.ui, runs, UIFontRole::UIRegular, maxW);
                Color pCol = insideQuote ? ctx.theme.text.secondary : ctx.bodyCol;
                ctx.y += drawWrappedRuns(ctx.ui, ctx.area.x + xOffset, ctx.y, ctx.scrollY, ctx.area,
                                         ctx.actuallyDraw, wrapped, UIFontRole::UIRegular, pCol, ctx.theme, 4,
                                         ctx.linkHits, ctx.hoverX, ctx.hoverY, ctx.surfacesOut, &ctx.surfaceSeq);
                ctx.y += 5;
                return;
            }

            if (t == CMARK_NODE_BLOCK_QUOTE)
            {
                int startY = ctx.y;
                for (cmark_node *ch = cmark_node_first_child(node); ch; ch = cmark_node_next(ch))
                    renderBlockNode(ctx, ch, xOffset + 12, std::max(40, maxW - 12), true);
                int barDrawY = ctx.area.y + startY - ctx.scrollY;
                int barH = std::max(12, ctx.y - startY - 5);
                if (ctx.actuallyDraw && barDrawY + barH >= ctx.area.y && barDrawY <= ctx.area.y + ctx.area.h)
                {
                    ctx.ui.fillRect({ctx.area.x + xOffset + 2, barDrawY, 3, barH}, ctx.theme.text.accent.withAlpha(180));
                    if (ctx.surfacesOut)
                    {
                        int visTop = std::max(ctx.area.y, barDrawY);
                        int visBot = std::min(ctx.area.y + ctx.area.h, barDrawY + barH);
                        if (visBot > visTop)
                        {
                            ctx.surfacesOut->push_back({ctx.surfaceSeq++, static_cast<float>(ctx.area.x + xOffset + 2),
                                                        static_cast<float>(visTop), 3.0f, static_cast<float>(visBot - visTop),
                                                        SurfaceKind::Obstacle});
                        }
                    }
                }
                return;
            }

            if (t == CMARK_NODE_LIST)
            {
                renderListNode(ctx, node, xOffset, maxW);
                return;
            }

            if (t == CMARK_NODE_TABLE)
            {
                renderTableNode(ctx, node, xOffset, maxW);
                return;
            }

            for (cmark_node *ch = cmark_node_first_child(node); ch; ch = cmark_node_next(ch))
                renderBlockNode(ctx, ch, xOffset, maxW, insideQuote);
        }

        cmark_node *parseGfmDocument(const std::string &md)
        {
            cmark_gfm_core_extensions_ensure_registered();
            cmark_parser *parser = cmark_parser_new(CMARK_OPT_DEFAULT);
            static const char *kExts[] = {"table", "strikethrough", "tasklist", "autolink"};
            for (const char *name : kExts)
            {
                if (cmark_syntax_extension *ext = cmark_find_syntax_extension(name))
                    cmark_parser_attach_syntax_extension(parser, ext);
            }
            cmark_parser_feed(parser, md.c_str(), md.size());
            cmark_node *doc = cmark_parser_finish(parser);
            cmark_parser_free(parser);
            return doc;
        }
    } // namespace

    int MarkdownView::measureHeight(UIRenderer &ui, const std::string &md, int maxWidth)
    {
        std::vector<MarkdownCopyHit> dummy;
        return render(ui, {0, 0, std::max(60, maxWidth), 100000}, 0, md,
                      ThemeRegistry::instance().active(), dummy, -1, -1, -1);
    }

    int MarkdownView::render(UIRenderer &ui,
                             const PixelRect &area,
                             int scrollY,
                             const std::string &md,
                             const UITheme &theme,
                             std::vector<MarkdownCopyHit> &copyHitsOut,
                             int hoverX,
                             int hoverY,
                             int copiedBlockIdx,
                             Color baseTextColor,
                             std::vector<MarkdownLinkHit> *linkHitsOut,
                             std::vector<SurfaceRect> *surfacesOut,
                             std::uint64_t surfaceIdBase)
    {
        if (area.empty())
            return 0;

        const bool actuallyDraw = (area.h < 90000);
        if (actuallyDraw)
            ui.pushClip(area);

        Color bodyCol = (baseTextColor.a > 0) ? baseTextColor : theme.text.primary;
        cmark_node *doc = parseGfmDocument(md);
        RenderCtx ctx{ui, area, scrollY, theme, copyHitsOut, hoverX, hoverY, copiedBlockIdx, bodyCol, actuallyDraw, 0, 0, linkHitsOut, surfacesOut, surfaceIdBase};

        if (doc)
        {
            for (cmark_node *ch = cmark_node_first_child(doc); ch; ch = cmark_node_next(ch))
                renderBlockNode(ctx, ch, 0, area.w, false);
            cmark_node_free(doc);
        }

        if (actuallyDraw)
            ui.popClip();
        return ctx.y;
    }
} // namespace xterm
