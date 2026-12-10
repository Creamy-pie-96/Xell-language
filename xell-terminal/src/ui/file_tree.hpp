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
#include <cctype>
#include <regex>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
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
        using OpenFileAtLineCallback = std::function<void(const std::string &, int)>;

        FileTreePanel(const ThemeData &theme, OpenFileCallback onOpen = nullptr)
            : theme_(theme), onOpenFile_(onOpen)
        {
            searchWorker_ = std::thread([this]()
                                        { searchWorkerLoop(); });
        }

        ~FileTreePanel() override
        {
            {
                std::lock_guard<std::mutex> lk(searchMutex_);
                searchStop_ = true;
            }
            searchCv_.notify_all();
            if (searchWorker_.joinable())
                searchWorker_.join();
        }

        void setOnOpenFileAtLine(OpenFileAtLineCallback cb) { onOpenFileAtLine_ = std::move(cb); }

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
            bool shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
            bool alt = (event.key.mod & SDL_KMOD_ALT) != 0;

            if (ctrl && !shift && !alt && key == SDLK_A)
            {
                selectedPaths_.clear();
                for (const auto &n : flatList_)
                    selectedPaths_.insert(n.fullPath);
                return !flatList_.empty();
            }

            switch (key)
            {
            case SDLK_UP:
                if (selectedIdx_ > 0)
                {
                    selectedIdx_--;
                    if (!shift)
                    {
                        anchorIdx_ = selectedIdx_;
                        selectedPaths_.clear();
                        selectedPaths_.insert(flatList_[selectedIdx_].fullPath);
                    }
                    else
                    {
                        if (anchorIdx_ < 0 || anchorIdx_ >= (int)flatList_.size())
                            anchorIdx_ = selectedIdx_ + 1;
                        int lo = std::min(anchorIdx_, selectedIdx_);
                        int hi = std::max(anchorIdx_, selectedIdx_);
                        selectedPaths_.clear();
                        for (int i = lo; i <= hi; ++i)
                            selectedPaths_.insert(flatList_[i].fullPath);
                    }
                }
                ensureVisible();
                return true;

            case SDLK_DOWN:
                if (selectedIdx_ < (int)flatList_.size() - 1)
                {
                    selectedIdx_++;
                    if (!shift)
                    {
                        anchorIdx_ = selectedIdx_;
                        selectedPaths_.clear();
                        selectedPaths_.insert(flatList_[selectedIdx_].fullPath);
                    }
                    else
                    {
                        if (anchorIdx_ < 0 || anchorIdx_ >= (int)flatList_.size())
                            anchorIdx_ = selectedIdx_ - 1;
                        int lo = std::min(anchorIdx_, selectedIdx_);
                        int hi = std::max(anchorIdx_, selectedIdx_);
                        selectedPaths_.clear();
                        for (int i = lo; i <= hi; ++i)
                            selectedPaths_.insert(flatList_[i].fullPath);
                    }
                }
                ensureVisible();
                return true;

            case SDLK_HOME:
                if (!flatList_.empty())
                {
                    selectedIdx_ = 0;
                    anchorIdx_ = 0;
                    selectedPaths_.clear();
                    selectedPaths_.insert(flatList_[0].fullPath);
                    ensureVisible();
                }
                return true;

            case SDLK_END:
                if (!flatList_.empty())
                {
                    selectedIdx_ = (int)flatList_.size() - 1;
                    anchorIdx_ = selectedIdx_;
                    selectedPaths_.clear();
                    selectedPaths_.insert(flatList_[selectedIdx_].fullPath);
                    ensureVisible();
                }
                return true;

            case SDLK_PAGEUP:
                if (!flatList_.empty())
                {
                    selectedIdx_ = std::max(0, selectedIdx_ - std::max(1, lastVisCap_ - 1));
                    anchorIdx_ = selectedIdx_;
                    selectedPaths_.clear();
                    selectedPaths_.insert(flatList_[selectedIdx_].fullPath);
                    ensureVisible();
                }
                return true;

            case SDLK_PAGEDOWN:
                if (!flatList_.empty())
                {
                    selectedIdx_ = std::min((int)flatList_.size() - 1, selectedIdx_ + std::max(1, lastVisCap_ - 1));
                    anchorIdx_ = selectedIdx_;
                    selectedPaths_.clear();
                    selectedPaths_.insert(flatList_[selectedIdx_].fullPath);
                    ensureVisible();
                }
                return true;

            case SDLK_LEFT:
                collapseOrParent();
                return true;

            case SDLK_RIGHT:
                expandOrChild();
                return true;

            case SDLK_SPACE:
                if (selectedIdx_ >= 0 && selectedIdx_ < (int)flatList_.size() && flatList_[selectedIdx_].isDir)
                {
                    activateSelected();
                    return true;
                }
                break;

            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                activateSelected();
                return true;

            case SDLK_ESCAPE:
                if (selectedPaths_.size() > 1 && selectedIdx_ >= 0 && selectedIdx_ < (int)flatList_.size())
                {
                    selectedPaths_.clear();
                    selectedPaths_.insert(flatList_[selectedIdx_].fullPath);
                    anchorIdx_ = selectedIdx_;
                    return true;
                }
                break;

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
            lastOriginX_ = r.x;
            lastOriginY_ = r.y;
            lastPixelHeight_ = r.h;
            selectedBarRect_ = {};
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
            ui.drawText(r.x + 12, hty, "EXPLORER", UIFontRole::UISmall, theme.text.secondary, r.w - 48);

            // Search icon button right beside/in EXPLORER header
            {
                PixelRect sbBtn{r.x + r.w - 30, r.y + (hdrH - 22) / 2, 22, 22};
                searchIconRect_ = sbBtn;
                if (searchOpen_ || searchIconHovered_)
                {
                    Color bg = searchOpen_ ? theme.text.accent.withAlpha(55) : theme.controls.itemHover;
                    ui.fillRoundedRect(sbBtn, 4.0f, bg);
                    ui.strokeRoundedRect(sbBtn, 4.0f, searchOpen_ ? theme.text.accent.withAlpha(140) : theme.surfaces.borderSubtle, 1.0f);
                }
                Color iconCol = searchOpen_ ? theme.text.accent : (searchIconHovered_ ? theme.text.primary : theme.text.secondary);
                float gx = static_cast<float>(sbBtn.x) + 9.5f;
                float gy = static_cast<float>(sbBtn.y) + 9.5f;
                // Vector magnifying glass (jelly-aware circle + handle)
                ui.fillCircle(gx, gy, 4.6f, iconCol);
                ui.fillCircle(gx, gy, 3.0f, searchOpen_ ? Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.22f) : (searchIconHovered_ ? Color::lerp(theme.surfaces.sidebarBg, theme.controls.itemHover, 0.6f) : theme.surfaces.sidebarBg));
                ui.drawLineThick(gx + 3.0f, gy + 3.0f, gx + 6.8f, gy + 6.8f, 1.6f, iconCol);
            }

            ui.drawHairlineH(r.x, r.y + hdrH - 1, r.w, theme.surfaces.borderSubtle);

            if (searchOpen_)
            {
                const int searchBarH = 34;
                PixelRect barArea{r.x, r.y + hdrH, r.w, searchBarH};
                ui.fillSurface(barArea, theme.surfaces.sidebarBg);
                ui.drawHairlineH(barArea.x, barArea.y + barArea.h - 1, barArea.w, theme.surfaces.borderSubtle);

                PixelRect inp{barArea.x + 8, barArea.y + 4, std::max(40, barArea.w - 16), searchBarH - 8};
                searchInputRect_ = inp;
                ui.fillRoundedRect(inp, 4.0f, theme.controls.inputBg);
                ui.strokeRoundedRect(inp, 4.0f, searchInputFocused_ ? theme.controls.inputFocusBorder : theme.surfaces.borderSubtle, 1.0f);

                PixelRect clrBtn{inp.x + inp.w - 20, inp.y + (inp.h - 16) / 2, 16, 16};
                searchClearRect_ = clrBtn;
                int textX = inp.x + 6;
                int textH = ui.lineHeight(UIFontRole::UIRegular);
                int textY = inp.y + (inp.h - textH) / 2;

                PixelRect textClip{inp.x + 3, inp.y + 1, std::max(10, inp.w - 24), inp.h - 2};
                ui.pushClip(textClip);
                searchCharXs_.clear();
                searchCharXs_.reserve(searchQuery_.size() + 1);
                for (size_t ci = 0; ci <= searchQuery_.size(); ++ci)
                {
                    int tw = (ci == 0) ? 0 : ui.measureText(searchQuery_.substr(0, ci), UIFontRole::UIRegular).first;
                    searchCharXs_.push_back(textX + tw);
                }
                int curIdx = std::clamp(searchCursor_, 0, (int)searchQuery_.size());
                if (searchSelAnchor_ >= 0 && searchSelAnchor_ != curIdx)
                {
                    int a = std::clamp(searchSelAnchor_, 0, (int)searchQuery_.size());
                    int lo = std::min(a, curIdx);
                    int hi = std::max(a, curIdx);
                    int sx0 = searchCharXs_[lo];
                    int sx1 = searchCharXs_[hi];
                    if (sx1 > sx0)
                        ui.fillRect({sx0, inp.y + 2, sx1 - sx0, std::max(4, inp.h - 4)}, theme.text.accent.withAlpha(85));
                }
                if (searchQuery_.empty())
                {
                    ui.drawText(textX, textY, "Search files or text...", UIFontRole::UIRegular, theme.text.muted, textClip.w - 4);
                }
                else
                {
                    ui.drawText(textX, textY, searchQuery_, UIFontRole::UIRegular, theme.text.primary, -1);
                }
                if (searchInputFocused_ && ((SDL_GetTicks() / 530) % 2) == 0)
                {
                    int cxPx = std::clamp(searchCharXs_[curIdx], textClip.x, textClip.x + textClip.w - 2);
                    ui.fillRect({cxPx, inp.y + 3, 2, std::max(4, inp.h - 6)}, theme.text.accent);
                }
                ui.popClip();

                // Close/clear 'x' icon in search box
                Color clrCol = searchClearHovered_ ? theme.text.primary : theme.text.muted;
                float ccx = clrBtn.x + clrBtn.w * 0.5f;
                float ccy = clrBtn.y + clrBtn.h * 0.5f;
                ui.drawLineThick(ccx - 3.2f, ccy - 3.2f, ccx + 3.2f, ccy + 3.2f, 1.3f, clrCol);
                ui.drawLineThick(ccx + 3.2f, ccy - 3.2f, ccx - 3.2f, ccy + 3.2f, 1.3f, clrCol);

                // Search results area (opaque surface so no background leaks)
                PixelRect resArea{r.x, r.y + hdrH + searchBarH, r.w, std::max(0, r.h - hdrH - searchBarH)};
                searchResultsArea_ = resArea;
                ui.fillSurface(resArea, theme.surfaces.sidebarBg);
                ui.pushClip(resArea);

                const int resRowH = std::max(rowH, ui.lineHeight(UIFontRole::UISmall) * 2 + 8);
                lastSearchRowH_ = resRowH;
                int visRes = std::max(1, resArea.h / resRowH);
                lastSearchVisCap_ = visRes;
                int maxResScroll = std::max(0, (int)searchResults_.size() - visRes);
                int topRes = std::clamp(searchScrollTop_, 0, maxResScroll);

                if (searchQuery_.empty())
                {
                    ui.drawText(resArea.x + 12, resArea.y + 12, "Type to search in root...", UIFontRole::UISmall, theme.text.muted, resArea.w - 24);
                }
                else if (searchRunning_.load() && searchResults_.empty())
                {
                    ui.drawText(resArea.x + 12, resArea.y + 12, "Searching...", UIFontRole::UISmall, theme.text.muted, resArea.w - 24);
                }
                else if (searchResults_.empty())
                {
                    ui.drawText(resArea.x + 12, resArea.y + 12, "No results found", UIFontRole::UISmall, theme.text.muted, resArea.w - 24);
                }
                else
                {
                    int smallH = ui.lineHeight(UIFontRole::UISmall);
                    for (int row = 0; row <= visRes; ++row)
                    {
                        int idx = topRes + row;
                        if (idx >= (int)searchResults_.size())
                            break;
                        const auto &res = searchResults_[idx];
                        int ry = resArea.y + row * resRowH;
                        if (ry >= resArea.y + resArea.h)
                            break;

                        bool isSel = (idx == searchSelectedIdx_);
                        bool isHov = (idx == searchHoverIdx_);
                        if (isSel)
                            ui.fillRoundedRect({resArea.x + 4, ry + 1, resArea.w - 14, resRowH - 2}, 3.0f,
                                               Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.16f).withAlpha(215));
                        else if (isHov)
                            ui.fillRoundedRect({resArea.x + 4, ry + 1, resArea.w - 14, resRowH - 2}, 3.0f, theme.controls.itemHover);

                        std::string titleStr = res.relPath;
                        if (!res.isFileMatch && res.line > 0)
                            titleStr += ":" + std::to_string(res.line);
                        ui.drawText(resArea.x + 10, ry + 3, titleStr, UIFontRole::UISmall,
                                    res.isFileMatch ? theme.text.accent : theme.text.primary, resArea.w - 26);

                        std::string subStr = res.isFileMatch ? "File match" : res.preview;
                        ui.drawText(resArea.x + 10, ry + 4 + smallH, subStr, UIFontRole::UISmall,
                                    theme.text.secondary, resArea.w - 26);
                    }

                    if ((int)searchResults_.size() > visRes)
                    {
                        PixelRect sb{resArea.x + resArea.w - 8, resArea.y, 8, resArea.h};
                        float visRatio = static_cast<float>(visRes) / static_cast<float>(searchResults_.size());
                        float scrRatio = (maxResScroll > 0) ? static_cast<float>(topRes) / static_cast<float>(maxResScroll) : 0.0f;
                        ui.drawScrollbar(sb, visRatio, scrRatio, theme, false);
                    }
                }

                ui.popClip();
                ui.popClip();
                return;
            }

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
                    PixelRect selRect{treeArea.x + 4, ry + 1, treeArea.w - 8, rowH - 2};
                    if (isPrimarySelected)
                        selectedBarRect_ = selRect;
                    Color selTop = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.16f).withAlpha(215);
                    Color selBot = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.06f).withAlpha(190);
                    ui.fillRoundedRectGradient(selRect, 3.0f, selTop, selBot);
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
                    editInputRect_ = inp;
                    ui.fillRoundedRect(inp, 4.0f, theme.controls.inputBg);
                    ui.strokeRoundedRect(inp, 4.0f, theme.controls.inputFocusBorder, 1.0f);

                    int textX = inp.x + 4;
                    int textY = ry + (rowH - textH) / 2;
                    ui.pushClip(inp.inset(2, 1));
                    editCharXs_.clear();
                    editCharXs_.reserve(editText_.size() + 1);
                    for (size_t ci = 0; ci <= editText_.size(); ++ci)
                    {
                        int tw = (ci == 0) ? 0 : ui.measureText(editText_.substr(0, ci), UIFontRole::UIRegular).first;
                        editCharXs_.push_back(textX + tw);
                    }
                    int curIdx = std::clamp(editCursor_, 0, (int)editText_.size());
                    if (editSelAnchor_ >= 0 && editSelAnchor_ != curIdx)
                    {
                        int a = std::clamp(editSelAnchor_, 0, (int)editText_.size());
                        int lo = std::min(a, curIdx);
                        int hi = std::max(a, curIdx);
                        int sx0 = editCharXs_[lo];
                        int sx1 = editCharXs_[hi];
                        if (sx1 > sx0)
                            ui.fillRect({sx0, inp.y + 2, sx1 - sx0, std::max(4, inp.h - 4)}, theme.text.accent.withAlpha(85));
                    }
                    ui.drawText(textX, textY, editText_, UIFontRole::UIRegular, theme.text.primary, -1);
                    if (((SDL_GetTicks() / 530) % 2) == 0)
                    {
                        int cxPx = std::clamp(editCharXs_[curIdx], inp.x + 2, inp.x + inp.w - 4);
                        ui.fillRect({cxPx, inp.y + 3, 2, std::max(4, inp.h - 6)}, theme.text.accent);
                    }
                    ui.popClip();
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
                editInputRect_ = inp;
                ui.fillRoundedRect(inp, 4.0f, theme.controls.inputBg);
                ui.strokeRoundedRect(inp, 4.0f, theme.controls.inputFocusBorder, 1.0f);

                int textX = inp.x + 6;
                int textY = inp.y + (inp.h - textH) / 2;
                ui.pushClip(inp.inset(2, 1));
                editCharXs_.clear();
                editCharXs_.reserve(editText_.size() + 1);
                for (size_t ci = 0; ci <= editText_.size(); ++ci)
                {
                    int tw = (ci == 0) ? 0 : ui.measureText(editText_.substr(0, ci), UIFontRole::UIRegular).first;
                    editCharXs_.push_back(textX + tw);
                }
                int curIdx = std::clamp(editCursor_, 0, (int)editText_.size());
                if (editSelAnchor_ >= 0 && editSelAnchor_ != curIdx)
                {
                    int a = std::clamp(editSelAnchor_, 0, (int)editText_.size());
                    int lo = std::min(a, curIdx);
                    int hi = std::max(a, curIdx);
                    int sx0 = editCharXs_[lo];
                    int sx1 = editCharXs_[hi];
                    if (sx1 > sx0)
                        ui.fillRect({sx0, inp.y + 2, sx1 - sx0, std::max(4, inp.h - 4)}, theme.text.accent.withAlpha(85));
                }
                if (editText_.empty())
                {
                    std::string ph = (editMode_ == EditMode::NEW_FOLDER) ? "New folder..." : "New file...";
                    ui.drawText(textX, textY, ph, UIFontRole::UIRegular, theme.text.muted, inp.w - 12);
                }
                else
                {
                    ui.drawText(textX, textY, editText_, UIFontRole::UIRegular, theme.text.primary, -1);
                }

                if (((SDL_GetTicks() / 530) % 2) == 0)
                {
                    int cxPx = std::clamp(editCharXs_[curIdx], inp.x + 2, inp.x + inp.w - 4);
                    ui.fillRect({cxPx, inp.y + 3, 2, std::max(4, inp.h - 6)}, theme.text.accent);
                }
                ui.popClip();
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

        void handlePixelMotion(int px, int py)
        {
            searchIconHovered_ = (px >= 0 && !searchIconRect_.empty() && searchIconRect_.contains(px, py));
            searchClearHovered_ = (searchOpen_ && px >= 0 && !searchClearRect_.empty() && searchClearRect_.contains(px, py));
            if (searchOpen_)
            {
                if (px >= 0 && !searchResultsArea_.empty() && searchResultsArea_.contains(px, py) && lastSearchRowH_ > 0)
                    searchHoverIdx_ = searchScrollTop_ + (py - searchResultsArea_.y) / lastSearchRowH_;
                else
                    searchHoverIdx_ = -1;
                hoverIdx_ = -1;
                return;
            }
            if (py < 0)
            {
                hoverIdx_ = -1;
                return;
            }
            const int localY = py - lastOriginY_;
            const int hdrH = lastHdrH_;
            const int rowH = lastRowH_;
            const int footerH = (lastPixelHeight_ > 180) ? 48 : 0;
            if (localY < hdrH || localY >= lastPixelHeight_ - footerH)
            {
                hoverIdx_ = -1;
                return;
            }
            hoverIdx_ = lastTopIdx_ + (localY - hdrH) / rowH;
        }

        bool handlePixelWheel(int delta, int /*px*/, int /*py*/) override
        {
            if (searchOpen_)
            {
                int maxResScroll = std::max(0, (int)searchResults_.size() - lastSearchVisCap_);
                searchScrollTop_ = std::clamp(searchScrollTop_ - delta * 2, 0, maxResScroll);
                return true;
            }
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
            if (hasPendingSearchResults_.load())
            {
                std::lock_guard<std::mutex> lk(searchMutex_);
                if (hasPendingSearchResults_.load())
                {
                    searchResults_ = std::move(pendingResults_);
                    hasPendingSearchResults_.store(false);
                    searchSelectedIdx_ = 0;
                    searchScrollTop_ = 0;
                    return true;
                }
            }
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
            return std::abs(scrollTarget_ - smoothScroll_) >= 0.05f ||
                   searchRunning_.load() || hasPendingSearchResults_.load();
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
            editSelAnchor_ = -1;
            editDragging_ = false;
        }

        void startNewFile()
        {
            editMode_ = EditMode::NEW_FILE;
            editText_ = "";
            editCursor_ = 0;
            editSelAnchor_ = -1;
            editDragging_ = false;
        }

        void startNewFolder()
        {
            editMode_ = EditMode::NEW_FOLDER;
            editText_ = "";
            editCursor_ = 0;
            editSelAnchor_ = -1;
            editDragging_ = false;
        }

        void cancelEdit()
        {
            editMode_ = EditMode::NONE;
            editText_.clear();
            editCursor_ = 0;
            editSelAnchor_ = -1;
            editDragging_ = false;
            editInputRect_ = {};
            editCharXs_.clear();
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
            editCursor_ = 0;
            editSelAnchor_ = -1;
            editDragging_ = false;
            editInputRect_ = {};
            editCharXs_.clear();
            refresh();
            return result;
        }

        bool isPointInEditInput(int px, int py) const
        {
            return editMode_ != EditMode::NONE && !editInputRect_.empty() && editInputRect_.contains(px, py);
        }

        bool isEditDragging() const { return editDragging_; }
        void clearEditDrag() { editDragging_ = false; }

        int editIndexAtPixelX(int px) const
        {
            if (editCharXs_.empty())
                return std::clamp(editCursor_, 0, (int)editText_.size());
            int bestIdx = 0;
            int bestDist = std::abs(px - editCharXs_[0]);
            for (int i = 1; i < (int)editCharXs_.size(); ++i)
            {
                int d = std::abs(px - editCharXs_[i]);
                if (d < bestDist)
                {
                    bestDist = d;
                    bestIdx = i;
                }
            }
            return std::clamp(bestIdx, 0, (int)editText_.size());
        }

        bool handleEditMouseDown(int px, int py, bool shift)
        {
            if (!isPointInEditInput(px, py))
                return false;
            int idx = editIndexAtPixelX(px);
            if (shift)
            {
                if (editSelAnchor_ < 0)
                    editSelAnchor_ = editCursor_;
            }
            else
            {
                editSelAnchor_ = idx;
            }
            editCursor_ = idx;
            editDragging_ = true;
            return true;
        }

        bool handleEditMouseDrag(int px)
        {
            if (editMode_ == EditMode::NONE || !editDragging_)
                return false;
            if (editSelAnchor_ < 0)
                editSelAnchor_ = editCursor_;
            editCursor_ = editIndexAtPixelX(px);
            return true;
        }

        bool hasEditSelection() const
        {
            return editSelAnchor_ >= 0 && editSelAnchor_ != editCursor_;
        }

        void deleteEditSelection()
        {
            if (!hasEditSelection())
                return;
            int a = std::clamp(editSelAnchor_, 0, (int)editText_.size());
            int b = std::clamp(editCursor_, 0, (int)editText_.size());
            int lo = std::min(a, b);
            int hi = std::max(a, b);
            editText_.erase(lo, hi - lo);
            editCursor_ = lo;
            editSelAnchor_ = -1;
        }

        // Handle text input for inline editing
        bool handleEditKey(const SDL_Event &event)
        {
            if (editMode_ == EditMode::NONE)
                return false;

            auto key = event.key.key;
            bool ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
            bool shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;

            if (key == SDLK_RETURN || key == SDLK_KP_ENTER)
            {
                // commit is handled externally by LayoutManager
                return true;
            }
            else if (key == SDLK_ESCAPE)
            {
                cancelEdit();
                return true;
            }
            else if (ctrl && key == SDLK_A)
            {
                editSelAnchor_ = 0;
                editCursor_ = (int)editText_.size();
                return true;
            }
            else if (ctrl && (key == SDLK_C || key == SDLK_X))
            {
                if (hasEditSelection())
                {
                    int lo = std::min(editSelAnchor_, editCursor_);
                    int hi = std::max(editSelAnchor_, editCursor_);
                    SDL_SetClipboardText(editText_.substr(lo, hi - lo).c_str());
                    if (key == SDLK_X)
                        deleteEditSelection();
                }
                return true;
            }
            else if (ctrl && key == SDLK_V)
            {
                if (SDL_HasClipboardText())
                {
                    char *clip = SDL_GetClipboardText();
                    if (clip)
                    {
                        std::string s(clip);
                        SDL_free(clip);
                        // Strip newlines for single-line filename input
                        s.erase(std::remove_if(s.begin(), s.end(), [](char c)
                                               { return c == '\r' || c == '\n'; }),
                                s.end());
                        handleEditTextInput(s);
                    }
                }
                return true;
            }
            else if (key == SDLK_BACKSPACE)
            {
                if (hasEditSelection())
                {
                    deleteEditSelection();
                }
                else if (editCursor_ > 0 && !editText_.empty())
                {
                    editText_.erase(editCursor_ - 1, 1);
                    editCursor_--;
                }
                return true;
            }
            else if (key == SDLK_DELETE)
            {
                if (hasEditSelection())
                {
                    deleteEditSelection();
                }
                else if (editCursor_ < (int)editText_.size())
                {
                    editText_.erase(editCursor_, 1);
                }
                return true;
            }
            else if (key == SDLK_LEFT)
            {
                if (shift)
                {
                    if (editSelAnchor_ < 0)
                        editSelAnchor_ = editCursor_;
                }
                else
                {
                    if (hasEditSelection())
                    {
                        editCursor_ = std::min(editSelAnchor_, editCursor_);
                        editSelAnchor_ = -1;
                        return true;
                    }
                    editSelAnchor_ = -1;
                }
                if (editCursor_ > 0)
                    editCursor_--;
                return true;
            }
            else if (key == SDLK_RIGHT)
            {
                if (shift)
                {
                    if (editSelAnchor_ < 0)
                        editSelAnchor_ = editCursor_;
                }
                else
                {
                    if (hasEditSelection())
                    {
                        editCursor_ = std::max(editSelAnchor_, editCursor_);
                        editSelAnchor_ = -1;
                        return true;
                    }
                    editSelAnchor_ = -1;
                }
                if (editCursor_ < (int)editText_.size())
                    editCursor_++;
                return true;
            }
            else if (key == SDLK_HOME)
            {
                if (shift)
                {
                    if (editSelAnchor_ < 0)
                        editSelAnchor_ = editCursor_;
                }
                else
                {
                    editSelAnchor_ = -1;
                }
                editCursor_ = 0;
                return true;
            }
            else if (key == SDLK_END)
            {
                if (shift)
                {
                    if (editSelAnchor_ < 0)
                        editSelAnchor_ = editCursor_;
                }
                else
                {
                    editSelAnchor_ = -1;
                }
                editCursor_ = (int)editText_.size();
                return true;
            }
            return false;
        }

        bool handleEditTextInput(const std::string &text)
        {
            if (editMode_ == EditMode::NONE)
                return false;
            if (hasEditSelection())
                deleteEditSelection();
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

        PixelRect selectedBarRect() const { return selectedBarRect_; }

        bool isSearchOpen() const { return searchOpen_; }
        bool isSearchFocused() const { return searchOpen_ && searchInputFocused_; }
        bool isSearchDragging() const { return searchDragging_; }
        void clearSearchDrag() { searchDragging_ = false; }

        bool isPointInSearchInput(int px, int py) const
        {
            return searchOpen_ && !searchInputRect_.empty() && searchInputRect_.contains(px, py) &&
                   !(!searchClearRect_.empty() && searchClearRect_.contains(px, py));
        }

        bool isPointInSearchInteractive(int px, int py) const
        {
            if (!searchIconRect_.empty() && searchIconRect_.contains(px, py))
                return true;
            if (!searchOpen_)
                return false;
            if (!searchClearRect_.empty() && searchClearRect_.contains(px, py))
                return true;
            if (!searchResultsArea_.empty() && searchResultsArea_.contains(px, py) && lastSearchRowH_ > 0)
            {
                int idx = searchScrollTop_ + (py - searchResultsArea_.y) / lastSearchRowH_;
                if (idx >= 0 && idx < (int)searchResults_.size())
                    return true;
            }
            return false;
        }

        void openSearch()
        {
            searchOpen_ = true;
            searchInputFocused_ = true;
            searchCursor_ = (int)searchQuery_.size();
            searchSelAnchor_ = -1;
            if (!searchQuery_.empty())
                runRootSearch();
        }

        void closeSearch()
        {
            searchOpen_ = false;
            searchInputFocused_ = false;
            searchDragging_ = false;
        }

        bool handleSearchMouseDown(int px, int py, bool shift)
        {
            if (!searchIconRect_.empty() && searchIconRect_.contains(px, py))
            {
                if (searchOpen_)
                    closeSearch();
                else
                    openSearch();
                return true;
            }
            if (!searchOpen_)
                return false;

            if (!searchClearRect_.empty() && searchClearRect_.contains(px, py))
            {
                if (!searchQuery_.empty())
                {
                    searchQuery_.clear();
                    searchCursor_ = 0;
                    searchSelAnchor_ = -1;
                    searchResults_.clear();
                    searchSelectedIdx_ = 0;
                    searchScrollTop_ = 0;
                    searchInputFocused_ = true;
                }
                else
                {
                    closeSearch();
                }
                return true;
            }

            if (!searchInputRect_.empty() && searchInputRect_.contains(px, py))
            {
                searchInputFocused_ = true;
                int idx = searchIndexAtPixelX(px);
                if (shift)
                {
                    if (searchSelAnchor_ < 0)
                        searchSelAnchor_ = searchCursor_;
                }
                else
                {
                    searchSelAnchor_ = idx;
                }
                searchCursor_ = idx;
                searchDragging_ = true;
                return true;
            }

            if (!searchResultsArea_.empty() && searchResultsArea_.contains(px, py) && lastSearchRowH_ > 0)
            {
                searchInputFocused_ = false;
                int idx = searchScrollTop_ + (py - searchResultsArea_.y) / lastSearchRowH_;
                if (idx >= 0 && idx < (int)searchResults_.size())
                {
                    searchSelectedIdx_ = idx;
                    openSearchResult(idx);
                }
                return true;
            }

            searchInputFocused_ = false;
            return false;
        }

        bool handleSearchMouseDrag(int px)
        {
            if (!searchOpen_ || !searchDragging_)
                return false;
            if (searchSelAnchor_ < 0)
                searchSelAnchor_ = searchCursor_;
            searchCursor_ = searchIndexAtPixelX(px);
            return true;
        }

        bool handleSearchKey(const SDL_Event &event)
        {
            if (!searchOpen_)
                return false;

            auto key = event.key.key;
            bool ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
            bool shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;

            if (key == SDLK_ESCAPE)
            {
                closeSearch();
                return true;
            }

            if (searchInputFocused_)
            {
                if (ctrl && key == SDLK_A)
                {
                    searchSelAnchor_ = 0;
                    searchCursor_ = (int)searchQuery_.size();
                    return true;
                }
                if (ctrl && (key == SDLK_C || key == SDLK_X))
                {
                    if (hasSearchSelection())
                    {
                        int lo = std::min(searchSelAnchor_, searchCursor_);
                        int hi = std::max(searchSelAnchor_, searchCursor_);
                        SDL_SetClipboardText(searchQuery_.substr(lo, hi - lo).c_str());
                        if (key == SDLK_X)
                        {
                            deleteSearchSelection();
                            runRootSearch();
                        }
                    }
                    return true;
                }
                if (ctrl && key == SDLK_V)
                {
                    if (SDL_HasClipboardText())
                    {
                        char *clip = SDL_GetClipboardText();
                        if (clip)
                        {
                            std::string s(clip);
                            SDL_free(clip);
                            s.erase(std::remove_if(s.begin(), s.end(), [](char c)
                                                   { return c == '\r' || c == '\n'; }),
                                    s.end());
                            handleSearchTextInput(s);
                        }
                    }
                    return true;
                }
                if (key == SDLK_BACKSPACE)
                {
                    if (hasSearchSelection())
                    {
                        deleteSearchSelection();
                        runRootSearch();
                    }
                    else if (searchCursor_ > 0 && !searchQuery_.empty())
                    {
                        searchQuery_.erase(searchCursor_ - 1, 1);
                        searchCursor_--;
                        runRootSearch();
                    }
                    return true;
                }
                if (key == SDLK_DELETE)
                {
                    if (hasSearchSelection())
                    {
                        deleteSearchSelection();
                        runRootSearch();
                    }
                    else if (searchCursor_ < (int)searchQuery_.size())
                    {
                        searchQuery_.erase(searchCursor_, 1);
                        runRootSearch();
                    }
                    return true;
                }
                if (key == SDLK_LEFT)
                {
                    if (shift)
                    {
                        if (searchSelAnchor_ < 0)
                            searchSelAnchor_ = searchCursor_;
                    }
                    else
                    {
                        if (hasSearchSelection())
                        {
                            searchCursor_ = std::min(searchSelAnchor_, searchCursor_);
                            searchSelAnchor_ = -1;
                            return true;
                        }
                        searchSelAnchor_ = -1;
                    }
                    if (searchCursor_ > 0)
                        searchCursor_--;
                    return true;
                }
                if (key == SDLK_RIGHT)
                {
                    if (shift)
                    {
                        if (searchSelAnchor_ < 0)
                            searchSelAnchor_ = searchCursor_;
                    }
                    else
                    {
                        if (hasSearchSelection())
                        {
                            searchCursor_ = std::max(searchSelAnchor_, searchCursor_);
                            searchSelAnchor_ = -1;
                            return true;
                        }
                        searchSelAnchor_ = -1;
                    }
                    if (searchCursor_ < (int)searchQuery_.size())
                        searchCursor_++;
                    return true;
                }
                if (key == SDLK_HOME)
                {
                    if (shift)
                    {
                        if (searchSelAnchor_ < 0)
                            searchSelAnchor_ = searchCursor_;
                    }
                    else
                        searchSelAnchor_ = -1;
                    searchCursor_ = 0;
                    return true;
                }
                if (key == SDLK_END)
                {
                    if (shift)
                    {
                        if (searchSelAnchor_ < 0)
                            searchSelAnchor_ = searchCursor_;
                    }
                    else
                        searchSelAnchor_ = -1;
                    searchCursor_ = (int)searchQuery_.size();
                    return true;
                }
            }

            if (key == SDLK_UP)
            {
                if (!searchResults_.empty() && searchSelectedIdx_ > 0)
                {
                    searchSelectedIdx_--;
                    if (searchSelectedIdx_ < searchScrollTop_)
                        searchScrollTop_ = searchSelectedIdx_;
                }
                return true;
            }
            if (key == SDLK_DOWN)
            {
                if (!searchResults_.empty() && searchSelectedIdx_ < (int)searchResults_.size() - 1)
                {
                    searchSelectedIdx_++;
                    if (searchSelectedIdx_ >= searchScrollTop_ + std::max(1, lastSearchVisCap_))
                        searchScrollTop_ = searchSelectedIdx_ - std::max(1, lastSearchVisCap_) + 1;
                }
                return true;
            }
            if (key == SDLK_RETURN || key == SDLK_KP_ENTER)
            {
                if (!searchResults_.empty())
                    openSearchResult(searchSelectedIdx_);
                return true;
            }

            return searchInputFocused_;
        }

        bool handleSearchTextInput(const std::string &text)
        {
            if (!searchOpen_ || !searchInputFocused_)
                return false;
            if (hasSearchSelection())
                deleteSearchSelection();
            searchQuery_.insert(searchCursor_, text);
            searchCursor_ += (int)text.size();
            runRootSearch();
            return true;
        }

    private:
        struct SearchResult
        {
            std::string fullPath;
            std::string relPath;
            int line = 0;
            std::string preview;
            bool isFileMatch = false;
        };

        const ThemeData &theme_;

        OpenFileCallback onOpenFile_;
        OpenFileAtLineCallback onOpenFileAtLine_;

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
        mutable int lastOriginX_ = 0;
        mutable int lastOriginY_ = 0;
        mutable PixelRect selectedBarRect_{};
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
        int editSelAnchor_ = -1;
        bool editDragging_ = false;
        mutable PixelRect editInputRect_{};
        mutable std::vector<int> editCharXs_;

        // Root search state
        bool searchOpen_ = false;
        bool searchInputFocused_ = false;
        bool searchDragging_ = false;
        std::string searchQuery_;
        int searchCursor_ = 0;
        int searchSelAnchor_ = -1;
        std::vector<SearchResult> searchResults_;
        int searchSelectedIdx_ = 0;
        int searchScrollTop_ = 0;
        int searchHoverIdx_ = -1;
        mutable int lastSearchRowH_ = 36;
        mutable int lastSearchVisCap_ = 1;
        mutable PixelRect searchIconRect_{};
        mutable PixelRect searchInputRect_{};
        mutable PixelRect searchClearRect_{};
        mutable PixelRect searchResultsArea_{};
        mutable bool searchIconHovered_ = false;
        mutable bool searchClearHovered_ = false;
        mutable std::vector<int> searchCharXs_;

        int searchIndexAtPixelX(int px) const
        {
            if (searchCharXs_.empty())
                return std::clamp(searchCursor_, 0, (int)searchQuery_.size());
            int bestIdx = 0;
            int bestDist = std::abs(px - searchCharXs_[0]);
            for (int i = 1; i < (int)searchCharXs_.size(); ++i)
            {
                int d = std::abs(px - searchCharXs_[i]);
                if (d < bestDist)
                {
                    bestDist = d;
                    bestIdx = i;
                }
            }
            return std::clamp(bestIdx, 0, (int)searchQuery_.size());
        }

        bool hasSearchSelection() const
        {
            return searchSelAnchor_ >= 0 && searchSelAnchor_ != searchCursor_;
        }

        void deleteSearchSelection()
        {
            if (!hasSearchSelection())
                return;
            int a = std::clamp(searchSelAnchor_, 0, (int)searchQuery_.size());
            int b = std::clamp(searchCursor_, 0, (int)searchQuery_.size());
            int lo = std::min(a, b);
            int hi = std::max(a, b);
            searchQuery_.erase(lo, hi - lo);
            searchCursor_ = lo;
            searchSelAnchor_ = -1;
        }

        void openSearchResult(int idx)
        {
            if (idx < 0 || idx >= (int)searchResults_.size())
                return;
            const auto &res = searchResults_[idx];
            if (onOpenFileAtLine_)
                onOpenFileAtLine_(res.fullPath, res.line);
            else if (onOpenFile_)
                onOpenFile_(res.fullPath);
        }

        static std::string toLowerCopy(const std::string &s)
        {
            std::string out = s;
            for (char &c : out)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        static bool isSkippedSearchDir(const std::string &name)
        {
            return name == ".git" || name == "build" || name == "build_asan" ||
                   name == "build_release" || name == "build_release_fixed" ||
                   name == "build_tsan" || name == "build-nopet" ||
                   name == "node_modules" || name == ".cache" || name == "tmp";
        }

        static bool isBinaryExt(const std::string &ext)
        {
            std::string e = toLowerCopy(ext);
            return e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".gif" ||
                   e == ".glb" || e == ".gltf" || e == ".ttf" || e == ".otf" ||
                   e == ".o" || e == ".a" || e == ".so" || e == ".pdf" ||
                   e == ".zip" || e == ".tar" || e == ".gz" || e == ".exe";
        }

        // Async root search worker state
        std::thread searchWorker_;
        std::mutex searchMutex_;
        std::condition_variable searchCv_;
        bool searchStop_ = false;
        bool searchRequested_ = false;
        std::string pendingSearchQuery_;
        std::string pendingSearchRoot_;
        std::vector<SearchResult> pendingResults_;
        std::atomic<uint64_t> searchGen_{0};
        std::atomic<bool> searchRunning_{false};
        std::atomic<bool> hasPendingSearchResults_{false};

        static bool containsCaseInsensitive(const std::string &haystack, const std::string &needleLower)
        {
            if (needleLower.empty())
                return true;
            auto it = std::search(
                haystack.begin(), haystack.end(),
                needleLower.begin(), needleLower.end(),
                [](char a, char b)
                { return std::tolower(static_cast<unsigned char>(a)) == b; });
            return it != haystack.end();
        }

        void runRootSearch()
        {
            uint64_t gen = ++searchGen_;
            if (searchQuery_.empty() || rootPath_.empty())
            {
                std::lock_guard<std::mutex> lk(searchMutex_);
                searchRequested_ = false;
                pendingResults_.clear();
                searchResults_.clear();
                searchSelectedIdx_ = 0;
                searchScrollTop_ = 0;
                searchRunning_.store(false);
                hasPendingSearchResults_.store(false);
                return;
            }
            {
                std::lock_guard<std::mutex> lk(searchMutex_);
                pendingSearchQuery_ = searchQuery_;
                pendingSearchRoot_ = rootPath_;
                searchRequested_ = true;
                searchRunning_.store(true);
                (void)gen;
            }
            searchCv_.notify_one();
        }

        void searchWorkerLoop()
        {
            while (true)
            {
                std::string query;
                std::string root;
                uint64_t gen = 0;
                {
                    std::unique_lock<std::mutex> lk(searchMutex_);
                    searchCv_.wait(lk, [this]()
                                   { return searchStop_ || searchRequested_; });
                    if (searchStop_)
                        return;
                    query = pendingSearchQuery_;
                    root = pendingSearchRoot_;
                    searchRequested_ = false;
                    gen = searchGen_.load();
                }

                std::vector<SearchResult> localRes;
                executeSearch(query, root, gen, localRes);

                if (searchStop_)
                    return;
                if (searchGen_.load() == gen)
                {
                    std::lock_guard<std::mutex> lk(searchMutex_);
                    if (searchGen_.load() == gen)
                    {
                        pendingResults_ = std::move(localRes);
                        hasPendingSearchResults_.store(true);
                        searchRunning_.store(false);
                    }
                }
            }
        }

        void executeSearch(const std::string &query, const std::string &root, uint64_t gen,
                           std::vector<SearchResult> &out) const
        {
            if (query.empty() || root.empty())
                return;

            constexpr size_t kMaxResults = 300;
            constexpr uintmax_t kMaxFileSize = 256 * 1024;

            bool useRegex = false;
            std::regex rx;
            std::string queryLower = toLowerCopy(query);
            if (query.rfind("re:", 0) == 0 && query.size() > 3)
            {
                try
                {
                    rx = std::regex(query.substr(3), std::regex::icase);
                    useRegex = true;
                }
                catch (...)
                {
                    useRegex = false;
                }
            }
            else if (query.find('*') != std::string::npos || query.find('?') != std::string::npos)
            {
                std::string rxStr;
                for (char ch : query)
                {
                    if (ch == '*')
                        rxStr += ".*";
                    else if (ch == '?')
                        rxStr += '.';
                    else if (std::string(".^$+()[]{}|\\").find(ch) != std::string::npos)
                    {
                        rxStr += '\\';
                        rxStr += ch;
                    }
                    else
                        rxStr += ch;
                }
                try
                {
                    rx = std::regex(rxStr, std::regex::icase);
                    useRegex = true;
                }
                catch (...)
                {
                    useRegex = false;
                }
            }

            auto matchesText = [&](const std::string &haystack) -> bool
            {
                if (useRegex)
                    return std::regex_search(haystack, rx);
                return containsCaseInsensitive(haystack, queryLower);
            };

            size_t rootPrefixLen = root.size();
            if (rootPrefixLen > 0 && root.back() != '/' && root.back() != '\\')
                ++rootPrefixLen;

            std::error_code ec;
            fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
            for (const auto &entry : it)
            {
                if (searchStop_ || searchGen_.load() != gen || out.size() >= kMaxResults)
                    break;
                std::string fname = entry.path().filename().string();
                if (entry.is_directory(ec))
                {
                    if (isSkippedSearchDir(fname) || (!fname.empty() && fname[0] == '.'))
                        it.disable_recursion_pending();
                    continue;
                }
                if (!entry.is_regular_file(ec))
                    continue;

                std::string fullPath = entry.path().string();
                std::string relPath = (fullPath.size() > rootPrefixLen) ? fullPath.substr(rootPrefixLen) : fname;

                if (matchesText(relPath))
                {
                    out.push_back({fullPath, relPath, 0, "", true});
                    if (out.size() >= kMaxResults)
                        break;
                }

                if (isBinaryExt(entry.path().extension().string()))
                    continue;
                auto fsize = entry.file_size(ec);
                if (ec || fsize > kMaxFileSize)
                    continue;

                std::ifstream fin(fullPath, std::ios::binary);
                if (!fin.is_open())
                    continue;

                std::string line;
                int lineNum = 0;
                bool checkedBinary = false;
                while (std::getline(fin, line))
                {
                    ++lineNum;
                    if ((lineNum & 63) == 0 && (searchStop_ || searchGen_.load() != gen))
                        return;
                    if (!checkedBinary)
                    {
                        checkedBinary = true;
                        if (line.find('\0') != std::string::npos)
                            break;
                    }
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    if (matchesText(line))
                    {
                        size_t firstNonWs = line.find_first_not_of(" \t");
                        std::string trimmed = (firstNonWs == std::string::npos) ? "" : line.substr(firstNonWs);
                        if (trimmed.size() > 140)
                            trimmed = trimmed.substr(0, 140) + "...";
                        out.push_back({fullPath, relPath, lineNum, trimmed, false});
                        if (out.size() >= kMaxResults)
                            break;
                    }
                }
            }
        }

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
