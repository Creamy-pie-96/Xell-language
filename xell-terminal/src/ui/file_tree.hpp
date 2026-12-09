#pragma once

// =============================================================================
// file_tree.hpp — File explorer panel for the Xell Terminal IDE
// =============================================================================
// Tree view of a project directory with keyboard navigation, expand/collapse,
// and file open callbacks. Renders using theme colors.
// =============================================================================

#include <string>
#include <vector>
#include <unordered_set>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <functional>
#include <fstream>
#include "panel.hpp"
#include "../theme/theme_loader.hpp"
#include "../renderer/ui_renderer.hpp"
#include "file_icons.hpp"

namespace xterm
{
    namespace fs = std::filesystem;

    // ─── File icon helper ────────────────────────────────────────────────
    // Maps file extensions to Nerd Font icons for display in file tree
    // and tab bar. Uses devicons/material design icons from Nerd Fonts.
    //
    // Nerd Font icon codepoints reference:
    //   https://www.nerdfonts.com/cheat-sheet

    // Helper: convert a char32_t Nerd Font codepoint to a UTF-8 string
    inline std::string nfIcon(char32_t cp)
    {
        std::string s;
        if (cp < 0x80)
        {
            s += (char)cp;
        }
        else if (cp < 0x800)
        {
            s += (char)(0xC0 | (cp >> 6));
            s += (char)(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            s += (char)(0xE0 | (cp >> 12));
            s += (char)(0x80 | ((cp >> 6) & 0x3F));
            s += (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            s += (char)(0xF0 | (cp >> 18));
            s += (char)(0x80 | ((cp >> 12) & 0x3F));
            s += (char)(0x80 | ((cp >> 6) & 0x3F));
            s += (char)(0x80 | (cp & 0x3F));
        }
        return s;
    }

    inline std::string fileIconForName(const std::string &name, bool isDir)
    {
        // Nerd Font devicon codepoints
        // Folders
        if (isDir)
        {
            // Special folder names
            if (name == ".git")
                return nfIcon(0xe5fb); //
            if (name == "node_modules")
                return nfIcon(0xe718); //
            if (name == "src")
                return nfIcon(0xf07c); //
            if (name == "test" || name == "tests")
                return nfIcon(0xf07c);
            if (name == "build" || name == "dist")
                return nfIcon(0xf07c);
            return nfIcon(0xf07b); //  (generic folder)
        }

        // Special filenames
        std::string lower = name;
        for (auto &c : lower)
            c = (char)std::tolower((unsigned char)c);

        if (lower == "makefile" || lower == "cmakelists.txt")
            return nfIcon(0xe779); //
        if (lower == "dockerfile")
            return nfIcon(0xf308); //
        if (lower == ".gitignore" || lower == ".gitmodules")
            return nfIcon(0xe5fb);
        if (lower == "license" || lower == "licence")
            return nfIcon(0xf0219);
        if (lower == "readme.md")
            return nfIcon(0xf48a); //

        // Extract extension
        auto dotPos = name.rfind('.');
        if (dotPos == std::string::npos)
            return nfIcon(0xf15b); //  (generic file)

        std::string ext = name.substr(dotPos);
        for (auto &c : ext)
            c = (char)std::tolower((unsigned char)c);

        // Programming languages
        if (ext == ".xel" || ext == ".xell")
            return nfIcon(0xf0b1f); // 󴀍 main Xell source (.xel)
        if (ext == ".nxel")
            return nfIcon(0xf1614); // 󱘔 Xell notebook (.nxel)
        if (ext == ".xell_meta")
            return nfIcon(0xf15c); // stable metadata/document icon (.xell_meta)
        if (ext == ".hash")
            return nfIcon(0xf292); // requested hash file icon (.hash)
        if (ext == ".xelc")
            return nfIcon(0xf00e8); // requested compiled xell icon (.xelc)
        if (ext == ".xesy")
            return nfIcon(0xe615); //  Xell dialect/extension script (.xesy)
        if (ext == ".cpp" || ext == ".cc" || ext == ".cxx")
            return nfIcon(0xe61d); //
        if (ext == ".hpp" || ext == ".h" || ext == ".hxx")
            return nfIcon(0xe61d); //
        if (ext == ".c")
            return nfIcon(0xe61e); //
        if (ext == ".py")
            return nfIcon(0xe73c); //
        if (ext == ".js")
            return nfIcon(0xe74e); //
        if (ext == ".ts")
            return nfIcon(0xe628); //
        if (ext == ".rs")
            return nfIcon(0xe7a8); //
        if (ext == ".go")
            return nfIcon(0xe626); //
        if (ext == ".java")
            return nfIcon(0xe738); //
        if (ext == ".rb")
            return nfIcon(0xe739); //
        if (ext == ".lua")
            return nfIcon(0xe620); //
        if (ext == ".sh" || ext == ".bash" || ext == ".zsh")
            return nfIcon(0xf489); //
        if (ext == ".ps1")
            return nfIcon(0xf489);
        if (ext == ".swift")
            return nfIcon(0xe755); //
        if (ext == ".kt")
            return nfIcon(0xe634); //
        if (ext == ".dart")
            return nfIcon(0xe798); //
        if (ext == ".r")
            return nfIcon(0xf25d);

        // Web
        if (ext == ".html" || ext == ".htm")
            return nfIcon(0xe736); //
        if (ext == ".css")
            return nfIcon(0xe749); //
        if (ext == ".scss" || ext == ".sass")
            return nfIcon(0xe74b); //
        if (ext == ".less")
            return nfIcon(0xe758); //
        if (ext == ".vue")
            return nfIcon(0xe6a0); //
        if (ext == ".svelte")
            return nfIcon(0xe697);
        if (ext == ".jsx")
            return nfIcon(0xe7ba); //
        if (ext == ".tsx")
            return nfIcon(0xe7ba);

        // Data / config
        if (ext == ".json")
            return nfIcon(0xe60b); //
        if (ext == ".yaml" || ext == ".yml")
            return nfIcon(0xf481);
        if (ext == ".toml")
            return nfIcon(0xe60b);
        if (ext == ".xml")
            return nfIcon(0xf481);
        if (ext == ".csv")
            return nfIcon(0xf1c3);
        if (ext == ".sql")
            return nfIcon(0xe706); //
        if (ext == ".env")
            return nfIcon(0xf462);
        if (ext == ".ini" || ext == ".cfg" || ext == ".conf")
            return nfIcon(0xe615);

        // Documents
        if (ext == ".md" || ext == ".markdown")
            return nfIcon(0xe73e); //
        if (ext == ".txt")
            return nfIcon(0xf15c);
        if (ext == ".pdf")
            return nfIcon(0xf1c1);
        if (ext == ".doc" || ext == ".docx")
            return nfIcon(0xf1c2);

        // Images
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" ||
            ext == ".gif" || ext == ".bmp" || ext == ".svg" ||
            ext == ".ico" || ext == ".webp")
            return nfIcon(0xf1c5);

        // Build / project
        if (ext == ".cmake")
            return nfIcon(0xe779);
        if (ext == ".lock")
            return nfIcon(0xf023); //

        // Archives
        if (ext == ".zip" || ext == ".tar" || ext == ".gz" ||
            ext == ".bz2" || ext == ".xz" || ext == ".7z" ||
            ext == ".rar")
            return nfIcon(0xf410); //

        // Executable
        if (ext == ".exe" || ext == ".out" || ext == ".bin")
            return nfIcon(0xf489);

        return nfIcon(0xf15b); //  default file
    }

    // Returns a color tint for file icons based on extension
    inline Color fileIconColor(const std::string &name, bool isDir)
    {
        if (isDir)
            return {86, 156, 214}; // blue for folders

        auto dotPos = name.rfind('.');
        if (dotPos == std::string::npos)
            return {180, 180, 180};

        std::string ext = name.substr(dotPos);
        for (auto &c : ext)
            c = (char)std::tolower((unsigned char)c);

        if (ext == ".xel" || ext == ".xell")
            return {255, 198, 109}; // warm gold
        if (ext == ".cpp" || ext == ".cc" || ext == ".cxx" ||
            ext == ".hpp" || ext == ".h" || ext == ".hxx" ||
            ext == ".c")
            return {0, 136, 204}; // blue
        if (ext == ".py")
            return {55, 170, 220}; // python blue
        if (ext == ".js")
            return {241, 224, 90}; // yellow
        if (ext == ".ts")
            return {49, 120, 198}; // typescript blue
        if (ext == ".rs")
            return {222, 165, 132}; // rust orange
        if (ext == ".go")
            return {0, 173, 216}; // go cyan
        if (ext == ".html" || ext == ".htm")
            return {227, 76, 38}; // orange
        if (ext == ".css")
            return {86, 61, 124}; // purple
        if (ext == ".json")
            return {241, 224, 90}; // yellow
        if (ext == ".md" || ext == ".markdown")
            return {65, 131, 196}; // blue
        if (ext == ".sh" || ext == ".bash" || ext == ".zsh")
            return {78, 201, 176}; // teal
        if (ext == ".java")
            return {176, 114, 25}; // java brown
        if (ext == ".rb")
            return {204, 52, 45}; // ruby red
        if (ext == ".lua")
            return {0, 0, 128}; // lua navy
        if (ext == ".svg" || ext == ".png" || ext == ".jpg")
            return {160, 110, 200}; // purple
        if (ext == ".yaml" || ext == ".yml" || ext == ".toml")
            return {160, 160, 160};
        if (ext == ".vue")
            return {65, 184, 131}; // vue green

        return {180, 180, 180}; // default gray
    }

    // ─── Tree node ───────────────────────────────────────────────────────

    struct FileNode
    {
        std::string name;
        std::string fullPath;
        bool isDir = false;
        bool expanded = false;
        int depth = 0;
        std::vector<FileNode> children;
    };

    // ─── File Tree Panel ─────────────────────────────────────────────────

    class FileTreePanel : public Panel
    {
    public:
        // Callback when user opens a file
        using OpenFileCallback = std::function<void(const std::string &)>;

        FileTreePanel(const ThemeData &theme, OpenFileCallback onOpen = nullptr)
            : theme_(theme), onOpenFile_(onOpen)
        {
        }

        PanelType type() const override { return PanelType::FileExplorer; }
        std::string title() const override { return "Explorer"; }

        // ── Set the root directory to display ────────────────────────

        void setRoot(const std::string &path)
        {
            rootPath_ = path;
            root_ = scanDirectory(path, 0);
            root_.expanded = true;
            flattenTree();
            selectedIdx_ = 0;
            anchorIdx_ = -1;
            selectedPaths_.clear();
            if (!flatList_.empty())
                selectedPaths_.insert(flatList_[0].fullPath);
            scrollTop_ = 0;
            smoothScroll_ = scrollTarget_ = 0.0f;
        }

        void clearRoot()
        {
            rootPath_.clear();
            root_ = FileNode{};
            flatList_.clear();
            selectedIdx_ = 0;
            anchorIdx_ = -1;
            selectedPaths_.clear();
            scrollTop_ = 0;
            smoothScroll_ = scrollTarget_ = 0.0f;
            cancelEdit();
        }

        // ── Refresh the tree ─────────────────────────────────────────

        void refresh()
        {
            if (!rootPath_.empty())
            {
                // Remember expanded state
                auto expanded = getExpandedPaths();
                root_ = scanDirectory(rootPath_, 0);
                root_.expanded = true;
                restoreExpanded(root_, expanded);
                flattenTree();
                if (flatList_.empty())
                {
                    selectedIdx_ = 0;
                    scrollTop_ = 0;
                }
                else
                {
                    selectedIdx_ = std::clamp(selectedIdx_, 0, (int)flatList_.size() - 1);
                    int maxScroll = std::max(0, (int)flatList_.size() - std::max(1, rect_.h - 1));
                    scrollTop_ = std::clamp(scrollTop_, 0, maxScroll);
                }
                pruneSelection();
                smoothScroll_ = scrollTarget_ = (float)scrollTop_;
            }
        }

        // ── Keyboard handling ───────────────────────────────────────

        bool handleKeyDown(const SDL_Event &event) override
        {
            auto key = event.key.key;
            bool ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
            (void)ctrl;

            switch (key)
            {
            case SDLK_UP:
                if (selectedIdx_ > 0)
                    selectedIdx_--;
                ensureVisible();
                return true;

            case SDLK_DOWN:
                if (selectedIdx_ < (int)flatList_.size() - 1)
                    selectedIdx_++;
                ensureVisible();
                return true;

            case SDLK_LEFT:
                collapseOrParent();
                return true;

            case SDLK_RIGHT:
                expandOrChild();
                return true;

            case SDLK_RETURN:
                activateSelected();
                return true;

            default:
                break;
            }
            return false;
        }

        bool supportsPixelRender() const override { return true; }

        void renderPixel(UIRenderer &ui, const PixelRect &r, const UITheme &theme) const override
        {
            if (r.empty())
                return;
            lastPixelHeight_ = r.h;
            ui.pushClip(r);

            ui.fillSurface(r, theme.surfaces.sidebarBg);

            const int hdrH = theme.metrics.panelHeaderHeight; // 32
            lastHdrH_ = hdrH;
            const int rowH = std::max(theme.metrics.treeRowHeight, ui.lineHeight(UIFontRole::UIRegular) + 8);
            lastRowH_ = rowH;
            const int indentPx = theme.metrics.treeIndent;    // 16
            const bool showFooters = (r.h > 180);
            const int footerH = showFooters ? 48 : 0;

            // Header
            int hty = r.y + (hdrH - ui.lineHeight(UIFontRole::UISmall)) / 2;
            ui.drawText(r.x + 12, hty, "EXPLORER", UIFontRole::UISmall, theme.text.secondary, r.w - 20);
            ui.drawHairlineH(r.x, r.y + hdrH - 1, r.w, theme.surfaces.borderSubtle);

            PixelRect fullTreeArea{r.x, r.y + hdrH, r.w, std::max(0, r.h - hdrH - footerH)};
            const bool creatingNew = (editMode_ == EditMode::NEW_FILE || editMode_ == EditMode::NEW_FOLDER) && fullTreeArea.h >= rowH + 6;
            const int createPadH = creatingNew ? (rowH + 8) : 0;
            PixelRect treeArea{fullTreeArea.x, fullTreeArea.y, fullTreeArea.w, std::max(0, fullTreeArea.h - createPadH)};
            ui.pushClip(treeArea);

            int visibleRows = std::max(1, treeArea.h / rowH + 1);
            int visCapForScroll = std::max(1, treeArea.h / rowH);
            int maxScroll = std::max(0, (int)flatList_.size() + kBottomPaddingRows - visCapForScroll);
            int topIdx = std::clamp(scrollTop_, 0, maxScroll);
            lastTopIdx_ = topIdx;
            const int textH = ui.lineHeight(UIFontRole::UIRegular);

            for (int row = 0; row < visibleRows; ++row)
            {
                int idx = topIdx + row;
                if (idx >= (int)flatList_.size())
                    break;

                const auto &node = flatList_[idx];
                int ry = treeArea.y + row * rowH;
                if (ry >= treeArea.y + treeArea.h)
                    break;

                const bool isPrimarySelected = (idx == selectedIdx_);
                const bool isSelected = isPrimarySelected || isPathSelected(node.fullPath);
                const bool isHovered = (idx == hoverIdx_);
                const bool isCut = isPathCut(node.fullPath);

                if (isSelected)
                {
                    Color selTop = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.16f).withAlpha(215);
                    Color selBot = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.06f).withAlpha(190);
                    ui.fillRoundedRectGradient({treeArea.x + 4, ry + 1, treeArea.w - 8, rowH - 2}, 3.0f, selTop, selBot);
                    ui.fillRect({treeArea.x + 4, ry + 4, 2, rowH - 8}, theme.text.accent.withAlpha(220));
                }
                else if (isHovered)
                    ui.fillRoundedRect({treeArea.x + 4, ry + 1, treeArea.w - 8, rowH - 2}, 3.0f, theme.controls.itemHover);

                // Vertical indent guide hairlines
                for (int d = 0; d < node.depth; ++d)
                {
                    int gx = treeArea.x + 14 + d * indentPx;
                    ui.drawHairlineV(gx, ry, rowH, theme.surfaces.borderSubtle);
                }

                int x = treeArea.x + 12 + node.depth * indentPx;
                float cy = static_cast<float>(ry) + static_cast<float>(rowH) * 0.5f;

                if (node.isDir)
                {
                    // Vector chevron (> or v)
                    float cx = static_cast<float>(x + 4);
                    if (node.expanded)
                    {
                        ui.drawLineThick(cx - 3.2f, cy - 1.8f, cx, cy + 2.0f, 1.3f, theme.text.secondary);
                        ui.drawLineThick(cx, cy + 2.0f, cx + 3.2f, cy - 1.8f, 1.3f, theme.text.secondary);
                    }
                    else
                    {
                        ui.drawLineThick(cx - 1.8f, cy - 3.2f, cx + 2.0f, cy, 1.3f, theme.text.muted);
                        ui.drawLineThick(cx + 2.0f, cy, cx - 1.8f, cy + 3.2f, 1.3f, theme.text.muted);
                    }
                    x += 13;

                    // Vector folder icon
                    Color folderCol = theme.text.accent.withAlpha(210);
                    int fy = static_cast<int>(cy) - 5;
                    ui.fillRoundedRect({x, fy, 6, 3}, 1.0f, folderCol);
                    ui.fillRoundedRect({x, fy + 2, 13, 9}, 2.0f, folderCol);
                    x += 18;
                }
                else
                {
                    x += 13;
                    Color fileCol = fileIconColor(node.name, false);
                    std::string glyph = fileIconForName(node.name, false);
                    int fy = static_cast<int>(cy) - 7;
                    FileIconRenderer::instance().drawFileIcon(ui, x, fy, 14, node.name, glyph, fileCol);
                    x += 19;
                }

                if (isPrimarySelected && editMode_ == EditMode::RENAME)
                {
                    PixelRect inp{x - 2, ry + 2, std::max(40, treeArea.x + treeArea.w - x - 10), rowH - 4};
                    ui.fillRoundedRect(inp, 4.0f, theme.controls.inputBg);
                    ui.strokeRoundedRect(inp, 4.0f, theme.controls.inputFocusBorder, 1.0f);
                    ui.drawText(inp.x + 4, ry + (rowH - textH) / 2, editText_, UIFontRole::UIRegular, theme.text.primary, inp.w - 8);
                }
                else
                {
                    Color labelCol = (isSelected || node.isDir) ? theme.text.primary : theme.text.secondary;
                    if (isCut)
                        labelCol = labelCol.withAlpha(115);
                    ui.drawText(x, ry + (rowH - textH) / 2, node.name, UIFontRole::UIRegular,
                                labelCol, std::max(20, treeArea.x + treeArea.w - x - 10));
                }
            }

            int visCap = std::max(1, treeArea.h / rowH);
            lastVisCap_ = visCap;
            if ((int)flatList_.size() + kBottomPaddingRows > visCap)
            {
                PixelRect sb{treeArea.x + treeArea.w - 8, treeArea.y, 8, treeArea.h};
                vScrollRect_ = {sb.x - r.x, sb.y - r.y, sb.w, sb.h};
                float visRatio = static_cast<float>(visCap) / static_cast<float>((int)flatList_.size() + kBottomPaddingRows);
                float scrRatio = (maxScroll > 0) ? static_cast<float>(topIdx) / static_cast<float>(maxScroll) : 0.0f;
                ui.drawScrollbar(sb, visRatio, scrRatio, theme, vScrollHovered_ || draggingScrollbar_);
            }
            else
            {
                vScrollRect_ = {};
            }

            ui.popClip();

            if (creatingNew)
            {
                PixelRect padRect{fullTreeArea.x, treeArea.y + treeArea.h, fullTreeArea.w, createPadH};
                ui.fillSurface(padRect, theme.surfaces.sidebarBg.withAlpha(245));
                ui.drawHairlineH(padRect.x, padRect.y, padRect.w, theme.surfaces.borderSubtle);

                PixelRect inp{padRect.x + 8, padRect.y + 4, std::max(40, padRect.w - 16), rowH - 2};
                ui.fillRoundedRect(inp, 4.0f, theme.controls.inputBg);
                ui.strokeRoundedRect(inp, 4.0f, theme.controls.inputFocusBorder, 1.0f);

                int textY = inp.y + (inp.h - textH) / 2;
                if (editText_.empty())
                {
                    std::string ph = (editMode_ == EditMode::NEW_FOLDER) ? "New folder..." : "New file...";
                    ui.drawText(inp.x + 6, textY, ph, UIFontRole::UIRegular, theme.text.muted, inp.w - 12);
                }
                else
                {
                    ui.drawText(inp.x + 6, textY, editText_, UIFontRole::UIRegular, theme.text.primary, inp.w - 12);
                }

                if (((SDL_GetTicks() / 530) % 2) == 0)
                {
                    int tw = editText_.empty() ? 0 : ui.measureText(editText_, UIFontRole::UIRegular).first;
                    int cx = std::min(inp.x + inp.w - 5, inp.x + 6 + tw);
                    ui.fillRect({cx, inp.y + 3, 2, std::max(4, inp.h - 6)}, theme.text.accent);
                }
            }

            // Collapsible OUTLINE & TIMELINE footer bars
            if (showFooters)
            {
                const int footRowH = 24;
                auto drawFooter = [&](int y, const char *label, bool expanded)
                {
                    PixelRect fr{r.x, y, r.w, footRowH};
                    ui.fillSurface(fr, theme.surfaces.sidebarBg);
                    ui.drawHairlineH(fr.x, fr.y, fr.w, theme.surfaces.borderSubtle);
                    float cy = static_cast<float>(fr.y) + footRowH * 0.5f;
                    float cx = static_cast<float>(fr.x + 12);
                    if (expanded)
                    {
                        ui.drawLineThick(cx - 3.2f, cy - 1.8f, cx, cy + 2.0f, 1.3f, theme.text.secondary);
                        ui.drawLineThick(cx, cy + 2.0f, cx + 3.2f, cy - 1.8f, 1.3f, theme.text.secondary);
                    }
                    else
                    {
                        ui.drawLineThick(cx - 1.8f, cy - 3.2f, cx + 2.0f, cy, 1.3f, theme.text.muted);
                        ui.drawLineThick(cx + 2.0f, cy, cx - 1.8f, cy + 3.2f, 1.3f, theme.text.muted);
                    }
                    int lly = fr.y + (footRowH - ui.lineHeight(UIFontRole::UISmall)) / 2;
                    ui.drawText(fr.x + 24, lly, label, UIFontRole::UISmall, theme.text.secondary, fr.w - 30);
                };
                drawFooter(r.y + r.h - 48, "OUTLINE", outlineExpanded_);
                drawFooter(r.y + r.h - 24, "TIMELINE", timelineExpanded_);
            }

            ui.popClip();
        }

        bool selectPixelAt(int py)
        {
            const int hdrH = lastHdrH_;
            const int rowH = lastRowH_;
            const int footerH = (lastPixelHeight_ > 180) ? 48 : 0;
            if (py < hdrH || py >= lastPixelHeight_ - footerH)
                return false;
            int idx = lastTopIdx_ + (py - hdrH) / rowH;
            if (idx >= 0 && idx < (int)flatList_.size())
            {
                selectedIdx_ = idx;
                anchorIdx_ = idx;
                selectedPaths_.clear();
                selectedPaths_.insert(flatList_[idx].fullPath);
                return true;
            }
            return false;
        }

        bool selectPixelForContextMenu(int py)
        {
            const int hdrH = lastHdrH_;
            const int rowH = lastRowH_;
            const int footerH = (lastPixelHeight_ > 180) ? 48 : 0;
            if (py < hdrH || py >= lastPixelHeight_ - footerH)
                return false;
            int idx = lastTopIdx_ + (py - hdrH) / rowH;
            if (idx >= 0 && idx < (int)flatList_.size())
            {
                const std::string &path = flatList_[idx].fullPath;
                if (!isPathSelected(path))
                {
                    selectedPaths_.clear();
                    selectedPaths_.insert(path);
                }
                selectedIdx_ = idx;
                anchorIdx_ = idx;
                return true;
            }
            return false;
        }

        bool handlePixelClick(int px, int py, bool shift) override
        {
            return handlePixelClick(px, py, shift, false);
        }

        bool handlePixelClick(int /*px*/, int py, bool shift, bool ctrl)
        {
            const int hdrH = lastHdrH_;
            const int rowH = lastRowH_;
            if (lastPixelHeight_ > 180)
            {
                if (py >= lastPixelHeight_ - 48 && py < lastPixelHeight_ - 24)
                {
                    outlineExpanded_ = !outlineExpanded_;
                    return true;
                }
                if (py >= lastPixelHeight_ - 24 && py < lastPixelHeight_)
                {
                    timelineExpanded_ = !timelineExpanded_;
                    return true;
                }
            }
            if (py < hdrH)
                return false;

            if (isEditing())
                cancelEdit();

            int idx = lastTopIdx_ + (py - hdrH) / rowH;
            if (idx < 0 || idx >= (int)flatList_.size())
                return false;

            const std::string &path = flatList_[idx].fullPath;
            if (ctrl)
            {
                if (selectedPaths_.count(path))
                    selectedPaths_.erase(path);
                else
                    selectedPaths_.insert(path);
                selectedIdx_ = idx;
                anchorIdx_ = idx;
                return true;
            }

            if (shift)
            {
                if (anchorIdx_ < 0 || anchorIdx_ >= (int)flatList_.size())
                    anchorIdx_ = selectedIdx_;
                int lo = std::clamp(std::min(anchorIdx_, idx), 0, (int)flatList_.size() - 1);
                int hi = std::clamp(std::max(anchorIdx_, idx), 0, (int)flatList_.size() - 1);
                selectedPaths_.clear();
                for (int i = lo; i <= hi; ++i)
                    selectedPaths_.insert(flatList_[i].fullPath);
                selectedIdx_ = idx;
                return true;
            }

            selectedPaths_.clear();
            selectedPaths_.insert(path);
            selectedIdx_ = idx;
            anchorIdx_ = idx;
            activateSelected();
            return true;
        }

        void handlePixelMotion(int /*px*/, int py)
        {
            const int hdrH = lastHdrH_;
            const int rowH = lastRowH_;
            const int footerH = (lastPixelHeight_ > 180) ? 48 : 0;
            if (py < hdrH || py >= lastPixelHeight_ - footerH)
            {
                hoverIdx_ = -1;
                return;
            }
            hoverIdx_ = lastTopIdx_ + (py - hdrH) / rowH;
        }

        bool handlePixelWheel(int delta, int /*px*/, int /*py*/) override
        {
            const int footerH = (lastPixelHeight_ > 180) ? 48 : 0;
            int visRows = std::max(1, (lastPixelHeight_ - lastHdrH_ - footerH) / lastRowH_);
            int maxScroll = std::max(0, (int)flatList_.size() + kBottomPaddingRows - visRows);
            scrollTarget_ = std::clamp(std::min(scrollTarget_, (float)maxScroll) - delta * 2.0f, 0.0f, (float)maxScroll);
            smoothScroll_ = scrollTarget_;
            scrollTop_ = std::clamp((int)std::round(scrollTarget_), 0, maxScroll);
            lastTopIdx_ = scrollTop_;
            return true;
        }

        bool handlePixelScrollbarClick(int px, int py)
        {
            if (vScrollRect_.empty() || !vScrollRect_.contains(px, py))
                return false;
            draggingScrollbar_ = true;
            return handlePixelScrollbarDrag(px, py);
        }

        bool handlePixelScrollbarDrag(int /*px*/, int py)
        {
            if (!draggingScrollbar_ || vScrollRect_.empty())
                return false;
            int maxScroll = std::max(0, (int)flatList_.size() + kBottomPaddingRows - std::max(1, lastVisCap_));
            float ratio = std::clamp(static_cast<float>(py - vScrollRect_.y) /
                                         static_cast<float>(std::max(1, vScrollRect_.h)),
                                     0.0f, 1.0f);
            scrollTarget_ = ratio * static_cast<float>(maxScroll);
            smoothScroll_ = scrollTarget_;
            scrollTop_ = std::clamp(static_cast<int>(std::lround(scrollTarget_)), 0, maxScroll);
            lastTopIdx_ = scrollTop_;
            return true;
        }

        void clearScrollbarDrag() { draggingScrollbar_ = false; }
        bool isDraggingScrollbar() const { return draggingScrollbar_; }
        bool isHoveringScrollbar(int px, int py) const
        {
            vScrollHovered_ = (px >= 0 && py >= 0 && !vScrollRect_.empty() && vScrollRect_.contains(px, py));
            return vScrollHovered_;
        }

        bool revealPath(const std::string &targetPath)
        {
            if (targetPath.empty())
                return false;
            std::error_code ec;
            fs::path target = fs::weakly_canonical(fs::path(targetPath), ec);
            if (ec)
                target = fs::path(targetPath);

            auto expandAncestors = [&](auto &self, FileNode &node) -> bool
            {
                fs::path np = fs::weakly_canonical(fs::path(node.fullPath), ec);
                if (ec)
                    np = fs::path(node.fullPath);
                if (np == target)
                    return true;
                if (!node.isDir)
                    return false;
                if (node.children.empty())
                    node = scanDirectory(node.fullPath, node.depth);
                for (auto &child : node.children)
                {
                    if (self(self, child))
                    {
                        node.expanded = true;
                        return true;
                    }
                }
                return false;
            };

            if (!expandAncestors(expandAncestors, root_))
                return false;
            flattenTree();
            for (size_t i = 0; i < flatList_.size(); ++i)
            {
                fs::path fp = fs::weakly_canonical(fs::path(flatList_[i].fullPath), ec);
                if (ec)
                    fp = fs::path(flatList_[i].fullPath);
                if (fp == target)
                {
                    selectedIdx_ = static_cast<int>(i);
                    ensureVisible();
                    return true;
                }
            }
            return false;
        }

        bool tickSmoothScroll(float dt)
        {
            float diff = scrollTarget_ - smoothScroll_;
            if (diff == 0.0f)
                return false;
            if (std::abs(diff) < 0.05f)
                smoothScroll_ = scrollTarget_;
            else
                smoothScroll_ += diff * std::min(1.0f, dt * 18.0f);
            int maxScroll = std::max(0, (int)flatList_.size() - std::max(1, rect_.h - 1));
            scrollTop_ = std::clamp((int)std::round(smoothScroll_), 0, maxScroll);
            return true;
        }

        bool hasActiveAnimation() const
        {
            return std::abs(scrollTarget_ - smoothScroll_) >= 0.05f;
        }

        // ── Accessors ──────────────────────────────────────────────

        const std::string &rootPath() const { return rootPath_; }
        void setOnOpenFile(OpenFileCallback cb) { onOpenFile_ = cb; }
        bool showHiddenFiles() const { return showHiddenFiles_; }
        void setShowHiddenFiles(bool show)
        {
            if (showHiddenFiles_ == show)
                return;
            showHiddenFiles_ = show;
            refresh();
        }
        void toggleShowHiddenFiles()
        {
            showHiddenFiles_ = !showHiddenFiles_;
            refresh();
        }

        // Selected file/folder path for context menu actions
        std::string selectedFilePath() const
        {
            if (selectedIdx_ >= 0 && selectedIdx_ < (int)flatList_.size())
                return flatList_[selectedIdx_].fullPath;
            return "";
        }
        bool selectedIsDir() const
        {
            if (selectedIdx_ >= 0 && selectedIdx_ < (int)flatList_.size())
                return flatList_[selectedIdx_].isDir;
            return false;
        }

        const std::unordered_set<std::string> &selectedPaths() const { return selectedPaths_; }

        std::vector<std::string> selectedFilePaths() const
        {
            std::vector<std::string> out;
            for (const auto &node : flatList_)
            {
                if (selectedPaths_.count(node.fullPath))
                    out.push_back(node.fullPath);
            }
            if (out.empty())
            {
                std::string cur = selectedFilePath();
                if (!cur.empty())
                    out.push_back(cur);
            }
            return out;
        }

        // ── Internal File Clipboard (Copy / Cut / Paste) ────────────

        bool hasClipboard() const { return !clipboardPaths_.empty(); }

        bool isPathCut(const std::string &path) const
        {
            if (!clipboardIsCut_)
                return false;
            return std::find(clipboardPaths_.begin(), clipboardPaths_.end(), path) != clipboardPaths_.end();
        }

        void copySelected()
        {
            auto paths = selectedFilePaths();
            if (paths.empty())
                return;
            clipboardPaths_ = std::move(paths);
            clipboardIsCut_ = false;
            std::string joined;
            for (size_t i = 0; i < clipboardPaths_.size(); ++i)
            {
                if (i > 0)
                    joined += "\n";
                joined += clipboardPaths_[i];
            }
            SDL_SetClipboardText(joined.c_str());
        }

        void cutSelected()
        {
            auto paths = selectedFilePaths();
            if (paths.empty())
                return;
            clipboardPaths_ = std::move(paths);
            clipboardIsCut_ = true;
        }

        std::string targetDirectoryForPaste() const
        {
            if (selectedIdx_ >= 0 && selectedIdx_ < (int)flatList_.size())
            {
                const auto &node = flatList_[selectedIdx_];
                if (node.isDir)
                    return node.fullPath;
                return fs::path(node.fullPath).parent_path().string();
            }
            return rootPath_;
        }

        int pasteIntoTarget(std::string &outStatus)
        {
            outStatus.clear();
            if (clipboardPaths_.empty())
                return 0;
            std::string destDirStr = targetDirectoryForPaste();
            if (destDirStr.empty())
                return 0;

            fs::path destDir(destDirStr);
            int count = 0;
            for (const auto &srcStr : clipboardPaths_)
            {
                fs::path src(srcStr);
                if (!fs::exists(src))
                    continue;

                fs::path actualDestDir = destDir;
                std::error_code ec;
                if (fs::is_directory(src, ec))
                {
                    if (clipboardIsCut_ && isSelfOrDescendant(src, actualDestDir))
                        continue;

                    if (!clipboardIsCut_)
                    {
                        fs::path canSrc = fs::weakly_canonical(src, ec);
                        fs::path canDest = fs::weakly_canonical(actualDestDir, ec);
                        fs::path canRoot = rootPath_.empty() ? fs::path{} : fs::weakly_canonical(rootPath_, ec);
                        if (!ec && canSrc == canDest)
                        {
                            if (!canRoot.empty() && canSrc == canRoot)
                                continue;
                            actualDestDir = src.parent_path();
                        }
                        else if (isSelfOrDescendant(src, actualDestDir))
                        {
                            continue;
                        }
                    }
                }

                fs::path dest = uniquePastePath(actualDestDir, src);
                ec.clear();
                if (clipboardIsCut_)
                {
                    if (src == dest || actualDestDir == src.parent_path())
                        continue;
                    fs::rename(src, dest, ec);
                    if (ec)
                    {
                        ec.clear();
                        fs::copy(src, dest, fs::copy_options::recursive, ec);
                        if (!ec)
                            fs::remove_all(src, ec);
                    }
                    if (!ec)
                        count++;
                }
                else
                {
                    fs::copy(src, dest, fs::copy_options::recursive, ec);
                    if (!ec)
                        count++;
                }
            }
            if (clipboardIsCut_ && count > 0)
            {
                clipboardPaths_.clear();
                clipboardIsCut_ = false;
            }
            if (count > 0)
            {
                refresh();
                outStatus = "Pasted " + std::to_string(count) + " item(s)";
            }
            return count;
        }

        // ── Inline rename / new file ────────────────────────────────

        bool isEditing() const { return editMode_ != EditMode::NONE; }

        void startRename()
        {
            if (selectedIdx_ < 0 || selectedIdx_ >= (int)flatList_.size())
                return;
            editMode_ = EditMode::RENAME;
            editText_ = flatList_[selectedIdx_].name;
            editCursor_ = (int)editText_.size();
        }

        void startNewFile()
        {
            editMode_ = EditMode::NEW_FILE;
            editText_ = "";
            editCursor_ = 0;
        }

        void startNewFolder()
        {
            editMode_ = EditMode::NEW_FOLDER;
            editText_ = "";
            editCursor_ = 0;
        }

        void cancelEdit()
        {
            editMode_ = EditMode::NONE;
            editText_.clear();
        }

        // Returns the path of the created/renamed file (empty on cancel)
        std::string commitEdit()
        {
            if (editMode_ == EditMode::NONE || editText_.empty())
            {
                cancelEdit();
                return "";
            }

            std::string result;
            namespace fss = std::filesystem;
            try
            {
                if (editMode_ == EditMode::RENAME)
                {
                    std::string oldPath = selectedFilePath();
                    if (!oldPath.empty())
                    {
                        std::string parent = fss::path(oldPath).parent_path().string();
                        std::string newPath = parent + "/" + editText_;
                        if (!fss::exists(newPath))
                        {
                            fss::rename(oldPath, newPath);
                            result = newPath;
                        }
                    }
                }
                else if (editMode_ == EditMode::NEW_FILE)
                {
                    std::string dir = selectedIsDir() ? selectedFilePath()
                                                      : fss::path(selectedFilePath()).parent_path().string();
                    if (dir.empty())
                        dir = rootPath_;
                    std::string newPath = dir + "/" + editText_;
                    if (!fss::exists(newPath))
                    {
                        std::ofstream(newPath).close();
                        result = newPath;
                    }
                }
                else if (editMode_ == EditMode::NEW_FOLDER)
                {
                    std::string dir = selectedIsDir() ? selectedFilePath()
                                                      : fss::path(selectedFilePath()).parent_path().string();
                    if (dir.empty())
                        dir = rootPath_;
                    std::string newPath = dir + "/" + editText_;
                    if (!fss::exists(newPath))
                    {
                        fss::create_directories(newPath);
                        result = newPath;
                    }
                }
            }
            catch (...)
            {
            }

            editMode_ = EditMode::NONE;
            editText_.clear();
            refresh();
            return result;
        }

        // Handle text input for inline editing
        bool handleEditKey(const SDL_Event &event)
        {
            if (editMode_ == EditMode::NONE)
                return false;

            auto key = event.key.key;

            if (key == SDLK_RETURN)
            {
                // commit is handled externally by LayoutManager
                return true;
            }
            else if (key == SDLK_ESCAPE)
            {
                cancelEdit();
                return true;
            }
            else if (key == SDLK_BACKSPACE)
            {
                if (editCursor_ > 0 && !editText_.empty())
                {
                    editText_.erase(editCursor_ - 1, 1);
                    editCursor_--;
                }
                return true;
            }
            else if (key == SDLK_DELETE)
            {
                if (editCursor_ < (int)editText_.size())
                    editText_.erase(editCursor_, 1);
                return true;
            }
            else if (key == SDLK_LEFT)
            {
                if (editCursor_ > 0)
                    editCursor_--;
                return true;
            }
            else if (key == SDLK_RIGHT)
            {
                if (editCursor_ < (int)editText_.size())
                    editCursor_++;
                return true;
            }
            else if (key == SDLK_HOME)
            {
                editCursor_ = 0;
                return true;
            }
            else if (key == SDLK_END)
            {
                editCursor_ = (int)editText_.size();
                return true;
            }
            return false;
        }

        bool handleEditTextInput(const std::string &text)
        {
            if (editMode_ == EditMode::NONE)
                return false;
            editText_.insert(editCursor_, text);
            editCursor_ += (int)text.size();
            return true;
        }

        enum class EditMode
        {
            NONE,
            RENAME,
            NEW_FILE,
            NEW_FOLDER
        };
        EditMode editMode() const { return editMode_; }
        const std::string &editText() const { return editText_; }
        int editCursor() const { return editCursor_; }

    private:
        const ThemeData &theme_;

        OpenFileCallback onOpenFile_;

        FileNode root_;
        std::string rootPath_;
        std::vector<FileNode> flatList_; // flattened visible entries
        int selectedIdx_ = 0;
        int anchorIdx_ = -1;
        std::unordered_set<std::string> selectedPaths_;
        std::vector<std::string> clipboardPaths_;
        bool clipboardIsCut_ = false;
        int scrollTop_ = 0;
        float smoothScroll_ = 0.0f;
        float scrollTarget_ = 0.0f;
        int hoverIdx_ = -1;
        static constexpr int kBottomPaddingRows = 4;
        mutable int lastPixelHeight_ = 400;
        mutable int lastRowH_ = 24;
        mutable int lastVisCap_ = 1;
        mutable int lastTopIdx_ = 0;
        mutable int lastHdrH_ = 32;
        mutable PixelRect vScrollRect_{};
        mutable bool vScrollHovered_ = false;
        bool draggingScrollbar_ = false;
        bool outlineExpanded_ = false;
        bool timelineExpanded_ = false;
        bool showHiddenFiles_ = false;

        // Inline editing state
        EditMode editMode_ = EditMode::NONE;
        std::string editText_;
        int editCursor_ = 0;

        bool isPathSelected(const std::string &path) const
        {
            return selectedPaths_.find(path) != selectedPaths_.end();
        }

        void pruneSelection()
        {
            if (selectedPaths_.empty())
                return;
            std::unordered_set<std::string> present;
            present.reserve(flatList_.size());
            for (const auto &n : flatList_)
                present.insert(n.fullPath);
            for (auto it = selectedPaths_.begin(); it != selectedPaths_.end();)
            {
                if (present.find(*it) == present.end())
                    it = selectedPaths_.erase(it);
                else
                    ++it;
            }
            if (selectedPaths_.empty() && !flatList_.empty() &&
                selectedIdx_ >= 0 && selectedIdx_ < (int)flatList_.size())
            {
                selectedPaths_.insert(flatList_[selectedIdx_].fullPath);
            }
        }

        fs::path uniquePastePath(const fs::path &destDir, const fs::path &srcPath) const
        {
            fs::path candidate = destDir / srcPath.filename();
            if (!fs::exists(candidate))
                return candidate;

            std::string stem = srcPath.stem().string();
            std::string ext = srcPath.extension().string();
            candidate = destDir / (stem + " (copy)" + ext);
            if (!fs::exists(candidate))
                return candidate;

            for (int n = 2; n < 1000; ++n)
            {
                candidate = destDir / (stem + " (copy " + std::to_string(n) + ")" + ext);
                if (!fs::exists(candidate))
                    return candidate;
            }
            return candidate;
        }

        // ── Directory scanning ──────────────────────────────────────

        FileNode scanDirectory(const std::string &path, int depth)
        {
            FileNode node;
            node.fullPath = path;
            node.name = fs::path(path).filename().string();
            node.isDir = false;
            node.depth = depth;

            try
            {
                node.isDir = fs::is_directory(path);
                if (node.isDir && depth < maxDepth_)
                {
                    std::vector<FileNode> dirs, files;
                    for (auto &entry : fs::directory_iterator(path))
                    {
                        std::string name = entry.path().filename().string();

                        // Skip hidden files (unless toggled on)
                        if (name.empty())
                            continue;
                        if (!showHiddenFiles_ && isHiddenEntryName(name))
                            continue;

                        // Skip heavyweight build/dependency dirs
                        if (name == "build" || name == "build_release" ||
                            name == "__pycache__" || name == "node_modules")
                            continue;

                        auto child = scanDirectory(entry.path().string(), depth + 1);
                        if (child.isDir)
                            dirs.push_back(std::move(child));
                        else
                            files.push_back(std::move(child));
                    }

                    // Sort: directories first (alphabetical), then files (alphabetical)
                    std::sort(dirs.begin(), dirs.end(),
                              [](const FileNode &a, const FileNode &b)
                              { return a.name < b.name; });
                    std::sort(files.begin(), files.end(),
                              [](const FileNode &a, const FileNode &b)
                              { return a.name < b.name; });

                    for (auto &d : dirs)
                        node.children.push_back(std::move(d));
                    for (auto &f : files)
                        node.children.push_back(std::move(f));
                }
            }
            catch (...)
            {
                // Permission denied, etc.
            }
            return node;
        }

        // ── Flatten visible tree into a list ────────────────────────

        static bool isSelfOrDescendant(const fs::path &ancestor, const fs::path &candidate)
        {
            std::error_code ec;
            fs::path a = fs::weakly_canonical(ancestor, ec);
            if (ec)
                a = ancestor.lexically_normal();
            ec.clear();
            fs::path c = fs::weakly_canonical(candidate, ec);
            if (ec)
                c = candidate.lexically_normal();

            auto ait = a.begin();
            auto cit = c.begin();
            for (; ait != a.end(); ++ait, ++cit)
            {
                if (cit == c.end() || *ait != *cit)
                    return false;
            }
            return true;
        }

        void flattenTree()
        {
            flatList_.clear();
            flattenNode(root_);
        }

        void flattenNode(const FileNode &node)
        {
            flatList_.push_back(node);
            if (node.isDir && node.expanded)
            {
                for (auto &child : node.children)
                    flattenNode(child);
            }
        }

        // ── Navigation helpers ──────────────────────────────────────

        void collapseOrParent()
        {
            if (selectedIdx_ < 0 || selectedIdx_ >= (int)flatList_.size())
                return;
            auto &node = flatList_[selectedIdx_];
            if (node.isDir && node.expanded)
            {
                // Find the actual node and collapse it
                setExpanded(node.fullPath, false);
                flattenTree();
            }
            else
            {
                // Go to parent
                int parentDepth = node.depth - 1;
                for (int i = selectedIdx_ - 1; i >= 0; i--)
                {
                    if (flatList_[i].depth == parentDepth && flatList_[i].isDir)
                    {
                        selectedIdx_ = i;
                        break;
                    }
                }
            }
            ensureVisible();
        }

        void expandOrChild()
        {
            if (selectedIdx_ < 0 || selectedIdx_ >= (int)flatList_.size())
                return;
            auto &node = flatList_[selectedIdx_];
            if (node.isDir && !node.expanded)
            {
                setExpanded(node.fullPath, true);
                flattenTree();
            }
            else if (node.isDir && node.expanded && selectedIdx_ + 1 < (int)flatList_.size())
            {
                selectedIdx_++;
            }
            ensureVisible();
        }

        void activateSelected()
        {
            if (selectedIdx_ < 0 || selectedIdx_ >= (int)flatList_.size())
                return;
            auto &node = flatList_[selectedIdx_];
            if (node.isDir)
            {
                // Toggle expand
                setExpanded(node.fullPath, !node.expanded);
                flattenTree();
            }
            else
            {
                // Open file
                if (onOpenFile_)
                    onOpenFile_(node.fullPath);
            }
        }

        void ensureVisible()
        {
            int vis = (lastVisCap_ > 0) ? lastVisCap_ : std::max(1, rect_.h - 1);
            if (selectedIdx_ < scrollTop_)
                scrollTop_ = selectedIdx_;
            if (selectedIdx_ >= scrollTop_ + vis)
                scrollTop_ = selectedIdx_ - vis + 1;
            scrollTop_ = std::max(0, scrollTop_);
            lastTopIdx_ = scrollTop_;
            smoothScroll_ = scrollTarget_ = (float)scrollTop_;
        }

        // ── Expansion state ─────────────────────────────────────────

        void setExpanded(const std::string &path, bool expanded)
        {
            setExpandedHelper(root_, path, expanded);
        }

        void setExpandedHelper(FileNode &node, const std::string &path, bool expanded)
        {
            if (node.fullPath == path)
            {
                node.expanded = expanded;
                return;
            }
            for (auto &child : node.children)
                setExpandedHelper(child, path, expanded);
        }

        std::vector<std::string> getExpandedPaths() const
        {
            std::vector<std::string> result;
            collectExpanded(root_, result);
            return result;
        }

        void collectExpanded(const FileNode &node, std::vector<std::string> &result) const
        {
            if (node.isDir && node.expanded)
            {
                result.push_back(node.fullPath);
                for (auto &child : node.children)
                    collectExpanded(child, result);
            }
        }

        void restoreExpanded(FileNode &node, const std::vector<std::string> &paths)
        {
            for (auto &p : paths)
            {
                if (node.fullPath == p)
                {
                    node.expanded = true;
                    break;
                }
            }
            for (auto &child : node.children)
                restoreExpanded(child, paths);
        }

        static bool isHiddenEntryName(const std::string &name)
        {
            if (name.empty())
                return true;
            if (name[0] == '.')
                return true;
            // Keep xell cache folders hidden by default, exposed via toggle.
            if (name == "__xellcache__" || name == "__xelcache__")
                return true;
            return false;
        }

        static constexpr int maxDepth_ = 8;
    };

} // namespace xterm
