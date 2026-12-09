#pragma once

// =============================================================================
// editor_widget.hpp — Unified editor component for the Xell Terminal IDE
// =============================================================================
// Combines TextBuffer + EditorView + EditorInput + StatusBar into a single
// component that can be dropped into the terminal's main loop.
//
// Usage:
//   ThemeData theme = loadDefaultTheme();
//   EditorWidget editor(theme);
//   editor.openFile("hello.xel");
//   editor.resize(cols, rows);
//
//   // In the event loop:
//   auto action = editor.handleEvent(sdl_event);
//   if (action == EditorAction::SAVE) editor.save();
//
//   // In the render loop:
//   auto output = editor.render();
//   // blit output.cells to the screen
// =============================================================================

#include <string>
#include <vector>
#include <memory>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include "text_buffer.hpp"
#include "editor_view.hpp"
#include "editor_input.hpp"
#include "../terminal/types.hpp"
#include "../theme/theme_loader.hpp"
#include "../ui/file_tree.hpp" // for fileIconForName
#include "../ui/markdown_view.hpp"
#include "../ui/editor_minimap.hpp"
#include "../renderer/ui_renderer.hpp"

namespace xterm
{

    // ─── Status bar info ─────────────────────────────────────────────────

    struct StatusBarInfo
    {
        std::string filename;
        bool modified = false;
        int cursorRow = 1; // 1-based
        int cursorCol = 1; // 1-based
        int totalLines = 0;
        std::string encoding = "UTF-8";
        std::string language = "Xell";
        std::string message; // transient status message
    };

    // ─── Tab (for future multi-tab support) ──────────────────────────────

    struct EditorTab
    {
        std::unique_ptr<TextBuffer> buffer;
        std::unique_ptr<EditorView> view;
        std::string filePath;
        bool markdownPreview = false;
        int mdPreviewScrollY = 0;
    };

    // ─── Editor Widget ───────────────────────────────────────────────────

    class EditorWidget
    {
    public:
        explicit EditorWidget(const ThemeData &theme)
            : theme_(theme)
        {
            loadThemeColors();
            applyUITheme(ThemeRegistry::instance().active());
            // Start with no tabs — user opens files from file tree
        }

        // ── File operations ─────────────────────────────────────────

        void openFile(const std::string &path)
        {
            // Check if file is already open — switch to existing tab
            for (int i = 0; i < (int)tabs_.size(); i++)
            {
                if (tabs_[i].filePath == path)
                {
                    switchTab(i);
                    statusMessage_ = "Switched to: " + std::filesystem::path(path).filename().string();
                    return;
                }
            }

            auto buf = std::make_unique<TextBuffer>();
            if (buf->loadFromFile(path))
            {
                auto view = std::make_unique<EditorView>(*buf, theme_);
                if (hasUITheme_)
                    view->applyUITheme(currentUITheme_);
                view->setRect(editorRect());

                tabs_.push_back({std::move(buf), std::move(view), path});
                activeTab_ = (int)tabs_.size() - 1;
                input_ = std::make_unique<EditorInput>(*activeView());
                statusMessage_ = "Opened: " + std::filesystem::path(path).filename().string();
            }
            else
            {
                statusMessage_ = "Failed to open: " + path;
            }
        }

        void newFile()
        {
            auto buf = std::make_unique<TextBuffer>();
            auto view = std::make_unique<EditorView>(*buf, theme_);
            if (hasUITheme_)
                view->applyUITheme(currentUITheme_);
            view->setRect(editorRect());

            tabs_.push_back({std::move(buf), std::move(view), ""});
            activeTab_ = (int)tabs_.size() - 1;
            input_ = std::make_unique<EditorInput>(*activeView());
            statusMessage_ = "New file";
        }

        void openInMemoryReadOnlyTab(const std::string &displayName,
                                     const std::string &syntaxHintPath,
                                     const std::string &content)
        {
            for (int i = 0; i < (int)tabs_.size(); ++i)
            {
                if (tabs_[i].filePath == displayName)
                {
                    tabs_[i].buffer->loadFromString(content, syntaxHintPath);
                    tabs_[i].view->setReadOnly(true);
                    switchTab(i);
                    return;
                }
            }

            auto buf = std::make_unique<TextBuffer>();
            buf->loadFromString(content, syntaxHintPath);
            auto view = std::make_unique<EditorView>(*buf, theme_);
            if (hasUITheme_)
                view->applyUITheme(currentUITheme_);
            view->setReadOnly(true);
            view->setRect(editorRect());

            tabs_.push_back({std::move(buf), std::move(view), displayName});
            activeTab_ = (int)tabs_.size() - 1;
            input_ = std::make_unique<EditorInput>(*activeView());
            statusMessage_ = displayName;
        }

        bool save()
        {
            if (activeTab_ < 0)
                return false;
            auto &tab = tabs_[activeTab_];
            if (tab.filePath.empty())
            {
                statusMessage_ = "No file path — use Save As";
                return false;
            }
            if (tab.buffer->saveToFile(tab.filePath))
            {
                tab.buffer->markSaved();
                statusMessage_ = "Saved: " + std::filesystem::path(tab.filePath).filename().string();
                return true;
            }
            statusMessage_ = "Save failed!";
            return false;
        }

        bool saveAs(const std::string &path)
        {
            if (activeTab_ < 0)
                return false;
            auto &tab = tabs_[activeTab_];
            if (tab.buffer->saveToFile(path))
            {
                tab.filePath = path;
                tab.buffer->setFilePath(path);
                tab.buffer->markSaved();
                statusMessage_ = "Saved: " + std::filesystem::path(path).filename().string();
                return true;
            }
            statusMessage_ = "Save failed!";
            return false;
        }

        void closeTab()
        {
            if (activeTab_ < 0 || tabs_.empty())
                return;
            tabs_.erase(tabs_.begin() + activeTab_);
            if (activeTab_ >= (int)tabs_.size())
                activeTab_ = (int)tabs_.size() - 1;
            if (activeTab_ >= 0)
                input_ = std::make_unique<EditorInput>(*activeView());
            else
                input_.reset();
            clampTabScroll();
        }

        void closeTabByPath(const std::string &path)
        {
            for (int i = 0; i < (int)tabs_.size(); i++)
            {
                if (tabs_[i].filePath == path)
                {
                    tabs_.erase(tabs_.begin() + i);
                    if (i < activeTab_)
                        activeTab_--;
                    if (activeTab_ >= (int)tabs_.size())
                        activeTab_ = (int)tabs_.size() - 1;
                    if (activeTab_ >= 0)
                        input_ = std::make_unique<EditorInput>(*activeView());
                    else
                        input_.reset();
                    clampTabScroll();
                    return;
                }
            }
        }

        void closeTabByIndex(int index)
        {
            if (index < 0 || index >= (int)tabs_.size())
                return;
            tabs_.erase(tabs_.begin() + index);
            if (index < activeTab_)
                activeTab_--;
            if (activeTab_ >= (int)tabs_.size())
                activeTab_ = (int)tabs_.size() - 1;
            if (activeTab_ >= 0)
                input_ = std::make_unique<EditorInput>(*activeView());
            else
                input_.reset();
            clampTabScroll();
        }

        void moveTab(int fromIdx, int toIdx)
        {
            int n = (int)tabs_.size();
            if (fromIdx < 0 || fromIdx >= n || toIdx < 0 || toIdx >= n || fromIdx == toIdx)
                return;
            auto tab = std::move(tabs_[fromIdx]);
            tabs_.erase(tabs_.begin() + fromIdx);
            tabs_.insert(tabs_.begin() + toIdx, std::move(tab));
            if (activeTab_ == fromIdx)
                activeTab_ = toIdx;
            else if (fromIdx < activeTab_ && toIdx >= activeTab_)
                activeTab_--;
            else if (fromIdx > activeTab_ && toIdx <= activeTab_)
                activeTab_++;
        }

        EditorTab detachTab(int index)
        {
            if (index < 0 || index >= (int)tabs_.size())
                return {};
            EditorTab tab = std::move(tabs_[index]);
            tabs_.erase(tabs_.begin() + index);
            if (index < activeTab_)
                activeTab_--;
            if (activeTab_ >= (int)tabs_.size())
                activeTab_ = (int)tabs_.size() - 1;
            if (activeTab_ >= 0)
                input_ = std::make_unique<EditorInput>(*activeView());
            else
                input_.reset();
            clampTabScroll();
            return tab;
        }

        void attachTab(EditorTab tab)
        {
            if (!tab.buffer || !tab.view)
                return;
            tab.view->setRect(editorRect());
            tabs_.push_back(std::move(tab));
            activeTab_ = (int)tabs_.size() - 1;
            input_ = std::make_unique<EditorInput>(*activeView());
            clampTabScroll();
        }

        std::string tabLabelAt(int index) const
        {
            if (index < 0 || index >= (int)tabs_.size())
                return "";
            if (tabs_[index].filePath.empty())
                return "Untitled";
            return std::filesystem::path(tabs_[index].filePath).filename().string();
        }

        void switchTab(int index)
        {
            if (index >= 0 && index < (int)tabs_.size())
            {
                activeTab_ = index;
                input_ = std::make_unique<EditorInput>(*activeView());
            }
        }

        void nextTab()
        {
            if (tabs_.size() > 1)
                switchTab((activeTab_ + 1) % (int)tabs_.size());
        }

        void prevTab()
        {
            if (tabs_.size() > 1)
                switchTab((activeTab_ - 1 + (int)tabs_.size()) % (int)tabs_.size());
        }

        // ── Layout ──────────────────────────────────────────────────

        void resize(int totalCols, int totalRows)
        {
            totalCols_ = totalCols;
            totalRows_ = totalRows;

            // Recompute layout for all tabs
            auto rect = editorRect();
            for (auto &tab : tabs_)
                tab.view->setRect(rect);
            clampTabScroll();
        }

        // ── Event handling ──────────────────────────────────────────

        EditorAction handleEvent(const SDL_Event &event)
        {
            if (!input_)
                return EditorAction::NONE;

            if (event.type == SDL_EVENT_KEY_DOWN)
            {
                if (activeView() && activeView()->isReadOnly())
                {
                    auto sym = event.key.key;
                    bool ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
                    if (sym == SDLK_BACKSPACE || sym == SDLK_DELETE || sym == SDLK_RETURN ||
                        sym == SDLK_KP_ENTER || sym == SDLK_TAB ||
                        (ctrl && (sym == SDLK_X || sym == SDLK_V || sym == SDLK_Z || sym == SDLK_Y || sym == SDLK_S)))
                    {
                        return EditorAction::HANDLED;
                    }
                }
                return input_->handleKeyDown(event);
            }

            if (event.type == SDL_EVENT_TEXT_INPUT)
            {
                if (activeView() && activeView()->isReadOnly())
                    return EditorAction::HANDLED;
                return input_->handleTextInput(event);
            }

            if (event.type == SDL_EVENT_MOUSE_WHEEL)
            {
                // Check if mouse is in editor area
                return input_->handleMouseWheel(static_cast<int>(event.wheel.y));
            }

            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
            {
                int screenRow = static_cast<int>(event.button.y); // caller should convert to cell coords
                int screenCol = static_cast<int>(event.button.x);
                bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
                return input_->handleMouseClick(screenRow, screenCol, shift);
            }

            if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_LMASK))
            {
                int screenRow = static_cast<int>(event.motion.y);
                int screenCol = static_cast<int>(event.motion.x);
                return input_->handleMouseDrag(screenRow, screenCol);
            }

            return EditorAction::NONE;
        }

        // ── Cell-coordinate mouse handlers (called by LayoutManager) ─

        EditorAction handleLocalClick(int cellRow, int cellCol, bool shift)
        {
            if (!input_)
                return EditorAction::NONE;
            // cellRow/cellCol are already in editor-local cell coordinates
            // Row 0 = tab bar, optional row 1 = breadcrumb, then code
            if (showTabBar_ && cellRow == 0)
            {
                handleTabBarClick(cellCol);
                return EditorAction::HANDLED;
            }
            if (showBreadcrumbBar() && cellRow == 1)
                return EditorAction::HANDLED;

            // Check if click is on the scrollbar column (rightmost) — vertical scrollbar
            auto view = activeView();
            int tabOffset = topChromeRows();
            if (view && view->getRect().w > 0)
            {
                int editorW = view->getRect().w;
                int visibleH = view->codeTextHeight();
                int gutterW = view->gutterWidth();
                int codeW = view->codeAreaWidth();

                // Vertical scrollbar (rightmost column)
                if (cellCol >= editorW - 1)
                {
                    draggingVScroll_ = true;
                    int codeRow = cellRow - tabOffset;
                    int maxTop = view->maxScrollTop();
                    if (maxTop > 0 && visibleH > 0)
                    {
                        float ratio = std::clamp((float)codeRow / (float)visibleH, 0.0f, 1.0f);
                        int targetLine = (int)(ratio * maxTop);
                        view->scrollTo(targetLine);
                    }
                    return EditorAction::HANDLED;
                }

                // Horizontal scrollbar (dedicated bottom row of editor viewport when shown)
                int hBarRow = tabOffset + view->getRect().h - 1;
                if (view->hasHorizontalScrollbar() && cellRow == hBarRow &&
                    cellCol >= gutterW && cellCol < gutterW + codeW - 1)
                {
                    draggingHScroll_ = true;
                    int maxWidth = view->maxLineWidth();
                    if (maxWidth > codeW)
                    {
                        int trackWidth = codeW - 1;
                        float ratio = (float)(cellCol - gutterW) / (float)trackWidth;
                        int targetCol = (int)(ratio * maxWidth) - codeW / 2;
                        view->scrollHorizontalTo(std::max(0, targetCol));
                        return EditorAction::HANDLED;
                    }
                }
            }

            // ── Gutter click: toggle breakpoint ─────────────────────
            if (view)
            {
                int gutterW = view->gutterWidth();
                int codeRow = cellRow - tabOffset;
                if (cellCol < gutterW && codeRow >= 0 && codeRow < view->codeTextHeight())
                {
                    int bufRow = view->scrollTopLine() + codeRow;
                    if (bufRow < tabs_[activeTab_].buffer->lineCount())
                    {
                        view->toggleBreakpoint(bufRow);
                        // Signal to layout_manager via a flag
                        lastToggledBreakpointLine_ = bufRow;
                        return EditorAction::HANDLED;
                    }
                }
            }

            // Don't move cursor if clicking past the last line of the file
            if (view)
            {
                int codeRow = cellRow - tabOffset;
                int bufRow = view->scrollTopLine() + codeRow;
                if (codeRow < 0 || codeRow >= view->codeTextHeight() ||
                    bufRow >= tabs_[activeTab_].buffer->lineCount())
                    return EditorAction::HANDLED; // consume click but don't move cursor
            }

            // Subtract tab bar offset
            return input_->handleMouseClick(cellRow - tabOffset, cellCol, shift);
        }

        EditorAction handleLocalDrag(int cellRow, int cellCol)
        {
            if (!input_)
                return EditorAction::NONE;

            if ((showTabBar_ && cellRow == 0) || (showBreadcrumbBar() && cellRow == 1))
            {
                if (!draggingVScroll_ && !draggingHScroll_ && !draggingMinimap_)
                    return EditorAction::HANDLED;
            }

            // Check for scrollbar drag
            auto view = activeView();
            int tabOffset = topChromeRows();
            if (view && view->getRect().w > 0)
            {
                int editorW = view->getRect().w;
                int visibleH = view->codeTextHeight();
                int gutterW = view->gutterWidth();
                int codeW = view->codeAreaWidth();

                // Vertical scrollbar drag
                if (draggingVScroll_ || (!draggingHScroll_ && cellCol >= editorW - 1))
                {
                    draggingVScroll_ = true;
                    int codeRow = cellRow - tabOffset;
                    int maxTop = view->maxScrollTop();
                    if (maxTop > 0 && visibleH > 0)
                    {
                        float ratio = std::clamp((float)codeRow / (float)visibleH, 0.0f, 1.0f);
                        int targetLine = (int)(ratio * maxTop);
                        view->scrollTo(targetLine);
                    }
                    return EditorAction::HANDLED;
                }

                // Horizontal scrollbar drag
                int hBarRow = tabOffset + view->getRect().h - 1;
                if (draggingHScroll_ || (view->hasHorizontalScrollbar() && cellRow == hBarRow &&
                                         cellCol >= gutterW && cellCol < gutterW + codeW - 1))
                {
                    draggingHScroll_ = true;
                    int maxWidth = view->maxLineWidth();
                    if (maxWidth > codeW)
                    {
                        int trackWidth = codeW - 1;
                        float ratio = std::clamp((float)(cellCol - gutterW) / (float)trackWidth, 0.0f, 1.0f);
                        int targetCol = (int)(ratio * maxWidth) - codeW / 2;
                        view->scrollHorizontalTo(std::max(0, targetCol));
                    }
                    return EditorAction::HANDLED;
                }
            }

            if ((showTabBar_ && cellRow == 0) || (showBreadcrumbBar() && cellRow == 1))
                return EditorAction::HANDLED;

            return input_->handleMouseDrag(cellRow - tabOffset, cellCol);
        }

        EditorAction handleLocalWheel(int delta)
        {
            if (!input_)
                return EditorAction::NONE;
            return input_->handleMouseWheel(delta);
        }

        // Horizontal scroll (for 2-finger swipe and Shift+scroll)
        EditorAction handleLocalHScroll(int delta)
        {
            auto view = activeView();
            if (!view)
                return EditorAction::NONE;
            view->scrollHorizontalBySmooth(static_cast<float>(delta));
            return EditorAction::HANDLED;
        }

        // ── Clipboard operations ────────────────────────────────────

        std::string getClipboardText() const
        {
            if (!activeView())
                return "";
            std::string text = activeView()->getSelectedText();
            if (text.empty())
            {
                // Copy whole line if no selection
                auto &buf = *tabs_[activeTab_].buffer;
                auto cursor = activeView()->cursor();
                text = buf.getLine(cursor.row) + "\n";
            }
            return text;
        }

        void pasteText(const std::string &text)
        {
            if (activeView() && !activeView()->isReadOnly())
                activeView()->insertText(text);
        }

        void cut()
        {
            if (!activeView() || activeView()->isReadOnly())
                return;
            if (activeView()->selection().active)
            {
                // Cut is handled by caller: they get text, then we delete
                activeView()->deleteSelected();
            }
        }

        // ── Rendering ───────────────────────────────────────────────

        struct FullRenderOutput
        {
            std::vector<std::vector<Cell>> cells; // [row][col] — full screen
            int cursorScreenRow = -1;
            int cursorScreenCol = -1;
        };

        void renderInto(std::vector<std::vector<Cell>> &target, int originX, int originY,
                        int &cursorScreenRow, int &cursorScreenCol)
        {
            // ── Tab bar (row 0) ──────────────────────────────────────
            if (showTabBar_ && originY >= 0 && originY < (int)target.size())
            {
                if (pixelTabBar_)
                {
                    int maxCols = std::min(totalCols_, (int)target[originY].size() - originX);
                    for (int c = 0; c < maxCols; ++c)
                    {
                        auto &cell = target[originY][originX + c];
                        cell.ch = U' ';
                        cell.bg = tabBarBg_;
                        cell.fg = tabInactiveFg_;
                        cell.underline = false;
                        cell.dirty = true;
                    }
                }
                else
                {
                    renderTabBar(target[originY], originX);
                }
            }

            // ── Breadcrumb bar (row 1 when enabled) ───────────────────
            if (showBreadcrumbBar() && originY + 1 >= 0 && originY + 1 < (int)target.size())
            {
                int maxCols = std::min(totalCols_, (int)target[originY + 1].size() - originX);
                for (int c = 0; c < maxCols; ++c)
                {
                    auto &cell = target[originY + 1][originX + c];
                    cell.ch = U' ';
                    cell.bg = tabBarBg_;
                    cell.fg = tabInactiveFg_;
                    cell.underline = false;
                    cell.dirty = true;
                }
            }

            // ── Editor area ──────────────────────────────────────────
            if (activeTab_ >= 0 && activeView())
            {
                int startRow = topChromeRows();
                int edCurRow = -1;
                int edCurCol = -1;
                activeView()->renderInto(target, originX, originY + startRow, edCurRow, edCurCol);

                // Map cursor position
                if (edCurRow >= 0)
                {
                    cursorScreenRow = edCurRow + startRow;
                    cursorScreenCol = edCurCol;
                }
                else
                {
                    cursorScreenRow = -1;
                    cursorScreenCol = -1;
                }
            }
            else
            {
                cursorScreenRow = -1;
                cursorScreenCol = -1;
                int startRow = topChromeRows();
                int endRow = totalRows_ - (showStatusBar_ ? 1 : 0);
                Color blankBg = hasUITheme_ ? currentUITheme_.surfaces.editorBg.withAlpha(255) : Color::fromHex(0x0B111CFF);
                for (int r = startRow; r < endRow; ++r)
                {
                    int tr = originY + r;
                    if (tr < 0 || tr >= (int)target.size())
                        continue;
                    int maxC = std::min(totalCols_, (int)target[tr].size() - originX);
                    for (int c = 0; c < maxC; ++c)
                    {
                        auto &cell = target[tr][originX + c];
                        cell.ch = U' ';
                        cell.bg = blankBg;
                        cell.fg = tabActiveFg_;
                        cell.bold = false;
                        cell.italic = false;
                        cell.underline = false;
                        cell.dirty = true;
                    }
                }
            }

            // ── Status bar (last row, disabled when IDE shell renders status bar) ──
            if (showStatusBar_)
            {
                int statusRow = originY + totalRows_ - 1;
                if (statusRow >= 0 && statusRow < (int)target.size())
                    renderStatusBar(target[statusRow], originX);
            }
        }

        FullRenderOutput render()
        {
            FullRenderOutput out;
            out.cells.resize(totalRows_);
            for (auto &row : out.cells)
                row.resize(totalCols_);

            renderInto(out.cells, 0, 0, out.cursorScreenRow, out.cursorScreenCol);
            return out;
        }

        // ── Status info ─────────────────────────────────────────────

        StatusBarInfo getStatusInfo() const
        {
            StatusBarInfo info;
            if (activeTab_ >= 0)
            {
                auto &tab = tabs_[activeTab_];
                info.filename = tab.filePath.empty() ? "Untitled" : tab.buffer->fileName();
                info.modified = tab.buffer->isModified();
                info.cursorRow = activeView()->cursor().row + 1;
                info.cursorCol = activeView()->cursor().col + 1;
                info.totalLines = tab.buffer->lineCount();
                // Language label based on extension
                {
                    std::string ext = std::filesystem::path(tab.filePath).extension().string();
                    if (ext == ".nxel")
                        info.language = "Xell Notebook";
                    else if (ext == ".xell_meta")
                        info.language = "Xell Meta";
                    else if (ext == ".xesy")
                        info.language = "Xell Dialect";
                    else
                        info.language = "Xell";
                }
            }
            info.message = statusMessage_;
            return info;
        }

        // ── Accessors ───────────────────────────────────────────────

        int tabCount() const { return (int)tabs_.size(); }
        int activeTabIndex() const { return activeTab_; }
        EditorView *currentView() const { return activeView(); }
        bool hasUnsavedChanges() const
        {
            for (auto &tab : tabs_)
                if (tab.buffer->isModified())
                    return true;
            return false;
        }

        void setShowTabBar(bool show) { showTabBar_ = show; }
        bool pixelTabBarEnabled() const { return pixelTabBar_; }
        bool showBreadcrumbBar() const { return showTabBar_ && !tabs_.empty() && totalRows_ >= 4; }
        int topChromeRows() const { return (showTabBar_ ? 1 : 0) + (showBreadcrumbBar() ? 1 : 0); }

        void toggleMarkdownPreview()
        {
            if (activeTab_ >= 0 && activeTab_ < (int)tabs_.size())
                tabs_[activeTab_].markdownPreview = !tabs_[activeTab_].markdownPreview;
        }
        bool isMarkdownPreview() const
        {
            return activeTab_ >= 0 && activeTab_ < (int)tabs_.size() && tabs_[activeTab_].markdownPreview;
        }
        bool handleMarkdownPreviewWheel(int delta)
        {
            if (!isMarkdownPreview())
                return false;
            auto &tab = tabs_[activeTab_];
            tab.mdPreviewScrollY = std::clamp(tab.mdPreviewScrollY - delta * 36, 0, mdMaxScrollY_);
            return true;
        }
        bool handleMarkdownPreviewClick(int px, int py)
        {
            if (!isMarkdownPreview())
                return false;
            for (const auto &hit : mdCopyHits_)
            {
                if (hit.rect.contains(px, py))
                {
                    SDL_SetClipboardText(hit.code.c_str());
                    mdCopiedBlockIdx_ = hit.blockIndex;
                    mdCopiedUntilMs_ = SDL_GetTicks() + 1400;
                    return true;
                }
            }
            return true;
        }
        void renderMarkdownPreview(UIRenderer &ui, const PixelRect &bodyRect, const UITheme &theme,
                                   int hoverX = -1, int hoverY = -1) const
        {
            if (!isMarkdownPreview() || bodyRect.empty())
                return;
            if (mdCopiedBlockIdx_ >= 0 && SDL_GetTicks() > mdCopiedUntilMs_)
                mdCopiedBlockIdx_ = -1;

            const auto &tab = tabs_[activeTab_];
            std::string md;
            for (int r = 0; r < tab.buffer->lineCount(); ++r)
            {
                if (r > 0)
                    md.push_back('\n');
                md += tab.buffer->getLine(r);
            }

            ui.pushClip(bodyRect);
            ui.fillSurface(bodyRect, theme.surfaces.editorBg);
            PixelRect inner{bodyRect.x + 24, bodyRect.y + 14, std::max(80, bodyRect.w - 48), std::max(20, bodyRect.h - 24)};
            mdCopyHits_.clear();
            int totalH = MarkdownView::measureHeight(ui, md, inner.w);
            mdMaxScrollY_ = std::max(0, totalH - inner.h);
            int scrollY = std::clamp(tab.mdPreviewScrollY, 0, mdMaxScrollY_);
            const_cast<EditorTab &>(tabs_[activeTab_]).mdPreviewScrollY = scrollY;
            MarkdownView::render(ui, inner, scrollY, md, theme, mdCopyHits_, hoverX, hoverY, mdCopiedBlockIdx_);
            if (mdMaxScrollY_ > 0)
            {
                float visRatio = static_cast<float>(inner.h) / static_cast<float>(std::max(1, totalH));
                float scrRatio = static_cast<float>(scrollY) / static_cast<float>(mdMaxScrollY_);
                ui.drawScrollbar({bodyRect.x + bodyRect.w - 9, bodyRect.y + 2, 8, bodyRect.h - 4},
                                 visRatio, scrRatio, theme, false);
            }
            ui.popClip();
        }
        void renderPixelBreadcrumbBar(UIRenderer &ui, const PixelRect &barRect, const std::string &workspaceRoot,
                                      const UITheme &theme, int hoverX = -1, int hoverY = -1) const
        {
            breadcrumbHits_.clear();
            if (!showBreadcrumbBar() || barRect.empty())
                return;
            const auto &tab = tabs_[activeTab_];
            std::string sym;
            int symLine = -1;
            if (tab.buffer && tab.view)
                symLine = EditorMinimap::findEnclosingSymbolLine(*tab.buffer, tab.view->cursor().row, &sym);
            EditorMinimap::renderBreadcrumbBar(ui, barRect, tab.filePath, workspaceRoot, sym, symLine,
                                               theme, hoverX, hoverY, breadcrumbHits_);
        }
        bool isHoveringBreadcrumb(int absX, int absY) const
        {
            for (const auto &h : breadcrumbHits_)
            {
                if (h.rect.contains(absX, absY))
                    return true;
            }
            return false;
        }
        bool handleBreadcrumbClick(int absX, int absY, std::string &revealPathOut, int &jumpLineOut) const
        {
            revealPathOut.clear();
            jumpLineOut = -1;
            for (const auto &h : breadcrumbHits_)
            {
                if (h.rect.contains(absX, absY))
                {
                    if (h.isSymbol)
                        jumpLineOut = h.symbolLine;
                    else
                        revealPathOut = h.fullPath;
                    return true;
                }
            }
            return false;
        }

        void renderPixelTabBar(UIRenderer &ui, const PixelRect &barRect, const UITheme &theme) const
        {
            if (!showTabBar_ || barRect.empty())
                return;

            ui.pushClip(barRect);
            ui.fillSurface(barRect, theme.surfaces.titleBarBg);
            ui.drawHairlineH(barRect.x, barRect.y + barRect.h - 1, barRect.w, theme.surfaces.borderSubtle);

            tabHitRects_.resize(tabs_.size());
            tabCloseRects_.resize(tabs_.size());

            const int runBtnSpace = 34;
            const int tabsRightLimit = std::max(barRect.x + 8, barRect.x + barRect.w - runBtnSpace);
            int x = barRect.x;
            const int tabH = std::max(14, barRect.h);
            const int tabY = barRect.y;
            const int textH = ui.lineHeight(UIFontRole::UIRegular);

            for (size_t i = 0; i < tabs_.size(); ++i)
            {
                const auto &tab = tabs_[i];
                const bool active = ((int)i == activeTab_);
                const bool hovered = ((int)i == hoveredTabIdx_);
                std::string fname = tab.filePath.empty() ? "Untitled" : std::filesystem::path(tab.filePath).filename().string();

                int labelW = ui.measureText(fname, UIFontRole::UIRegular).first;
                int tabW = std::min(200, std::max(84, 14 + 14 + labelW + 24));
                if (x >= tabsRightLimit - 4)
                {
                    tabHitRects_[i] = {};
                    tabCloseRects_[i] = {};
                    continue;
                }

                PixelRect tr{x, tabY, std::min(tabW, tabsRightLimit - x), tabH};
                tabHitRects_[i] = {tr.x - barRect.x, tr.y - barRect.y, tr.w, tr.h};

                if (active)
                {
                    if (tabDragActive_ && (int)i == tabDragSourceIdx_)
                    {
                        ui.fillRect(tr, theme.controls.itemHover.withAlpha(90));
                    }
                    else
                    {
                        Color tabTop = Color::lerp(theme.surfaces.editorBg, theme.text.accent, 0.16f).withAlpha(220);
                        Color tabBot = Color::lerp(theme.surfaces.editorBg, theme.text.accent, 0.05f).withAlpha(200);
                        ui.fillRoundedRectGradient(tr, 0.0f, tabTop, tabBot);
                        ui.fillRect({tr.x, tr.y, tr.w, 2}, theme.text.accent.withAlpha(185));
                        if (tr.x > barRect.x)
                            ui.drawHairlineV(tr.x, tr.y, tr.h, theme.surfaces.borderSubtle);
                        ui.drawHairlineV(tr.x + tr.w - 1, tr.y, tr.h, theme.surfaces.borderSubtle);
                    }
                }
                else if (tabDragActive_ && (int)i == tabDragSourceIdx_)
                {
                    ui.fillRect(tr, theme.controls.itemHover.withAlpha(90));
                }
                else if (hovered)
                {
                    ui.fillRect(tr, theme.controls.itemHover);
                    ui.drawHairlineV(tr.x + tr.w - 1, tr.y + 4, std::max(0, tr.h - 8), theme.surfaces.borderSubtle);
                }
                else
                {
                    ui.drawHairlineV(tr.x + tr.w - 1, tr.y + 5, std::max(0, tr.h - 10), theme.surfaces.borderSubtle);
                }

                // Per-extension file icon (Xell PNG or Nerd Font devicon)
                Color iconCol = fileIconColor(fname, false);
                std::string iconGlyph = fileIconForName(fname, false);
                int iconY = tr.y + (tr.h - 13) / 2;
                FileIconRenderer::instance().drawFileIcon(ui, tr.x + 8, iconY, 13, fname, iconGlyph,
                                                          active ? iconCol : iconCol.withAlpha(190));

                // Filename
                int textX = tr.x + 25;
                int textMaxW = std::max(12, tr.w - 46);
                Color labelCol = active ? theme.text.primary : theme.text.secondary;
                if (tabDragActive_ && (int)i == tabDragSourceIdx_)
                    labelCol = theme.text.muted;
                ui.drawText(textX, tr.y + (tr.h - textH) / 2, fname, UIFontRole::UIRegular,
                            labelCol, textMaxW);

                // Close button (or modified dot)
                PixelRect closeR{tr.x + tr.w - 20, tr.y + (tr.h - 14) / 2, 14, 14};
                tabCloseRects_[i] = {closeR.x - barRect.x, closeR.y - barRect.y, closeR.w, closeR.h};

                const bool closeHover = ((int)i == hoveredCloseIdx_);
                if (tab.buffer->isModified() && !hovered && !closeHover)
                {
                    ui.fillCircle(static_cast<float>(closeR.x + 7), static_cast<float>(closeR.y + 7), 3.0f, theme.text.accent);
                }
                else if (active || hovered)
                {
                    if (closeHover)
                        ui.fillRoundedRect(closeR, 4.0f, theme.controls.itemHover);
                    Color xCol = closeHover ? theme.text.primary : theme.text.muted;
                    float cx = static_cast<float>(closeR.x + 7);
                    float cy = static_cast<float>(closeR.y + 7);
                    ui.drawLineThick(cx - 2.8f, cy - 2.8f, cx + 2.8f, cy + 2.8f, 1.2f, xCol);
                    ui.drawLineThick(cx + 2.8f, cy - 2.8f, cx - 2.8f, cy + 2.8f, 1.2f, xCol);
                }

                x += tr.w;
            }

            if (tabDragActive_ && tabDragInsertIdx_ >= 0)
            {
                int insertX = barRect.x + 4;
                if (tabs_.empty() || tabDragInsertIdx_ <= 0)
                {
                    insertX = barRect.x + 4;
                }
                else if (tabDragInsertIdx_ < (int)tabHitRects_.size() && !tabHitRects_[tabDragInsertIdx_].empty())
                {
                    insertX = barRect.x + tabHitRects_[tabDragInsertIdx_].x - 2;
                }
                else
                {
                    for (int idx = (int)tabHitRects_.size() - 1; idx >= 0; --idx)
                    {
                        if (!tabHitRects_[idx].empty())
                        {
                            insertX = barRect.x + tabHitRects_[idx].x + tabHitRects_[idx].w + 2;
                            break;
                        }
                    }
                }
                insertX = std::clamp(insertX, barRect.x + 2, barRect.x + barRect.w - 3);
                ui.fillRoundedRect({insertX - 1, tabY + 1, 3, tabH - 2}, 1.5f, theme.text.accent);
                ui.fillCircle(static_cast<float>(insertX) + 0.5f, static_cast<float>(tabY + 2), 2.5f, theme.text.accent);
                ui.fillCircle(static_cast<float>(insertX) + 0.5f, static_cast<float>(tabY + tabH - 2), 2.5f, theme.text.accent);

                if (tabDragCursorX_ >= 0 && !tabDragRawLabel_.empty())
                {
                    int ghostLabelW = ui.measureText(tabDragRawLabel_, UIFontRole::UIRegular).first;
                    int ghostW = std::clamp(ghostLabelW + 28, 64, 180);
                    int ghostX = std::clamp(barRect.x + tabDragCursorX_ - ghostW / 2,
                                            barRect.x + 2, std::max(barRect.x + 2, barRect.x + barRect.w - ghostW - 2));
                    PixelRect ghostR{ghostX, tabY, ghostW, tabH};
                    ui.fillRoundedRect(ghostR, 6.0f, theme.controls.itemSelected.withAlpha(205));
                    ui.strokeRoundedRect(ghostR, 6.0f, theme.text.accent.withAlpha(210), 1.2f);
                    ui.drawText(ghostR.x + 12, ghostR.y + (ghostR.h - textH) / 2,
                                tabDragRawLabel_, UIFontRole::UIRegular, theme.text.primary, ghostR.w - 20);
                }
            }

            // Right-aligned Run ▶ button
            const int runSz = std::min(22, std::max(16, barRect.h - 4));
            PixelRect runR{barRect.x + barRect.w - runSz - 6, barRect.y + (barRect.h - runSz) / 2, runSz, runSz};
            tabRunBtnRect_ = {runR.x - barRect.x, runR.y - barRect.y, runR.w, runR.h};
            if (tabRunBtnHovered_)
            {
                ui.fillRoundedRect(runR, 5.0f, theme.controls.itemHover);
                ui.strokeRoundedRect(runR, 5.0f, theme.status.success.withAlpha(110), 1.0f);
            }
            {
                Color playCol = tabRunBtnHovered_ ? theme.status.success : theme.text.secondary;
                ui.drawPlayIcon({runR.x + 3, runR.y + 3, std::max(8, runR.w - 6), std::max(8, runR.h - 6)}, playCol);
            }

            ui.popClip();
        }

        bool isPointInTabRunButton(int localX, int localY) const
        {
            return !tabRunBtnRect_.empty() && tabRunBtnRect_.contains(localX, localY);
        }

        int pixelTabIndexAt(int localX, int localY, bool *isCloseOut = nullptr) const
        {
            if (isCloseOut)
                *isCloseOut = false;
            for (size_t i = 0; i < tabCloseRects_.size(); ++i)
            {
                if (!tabCloseRects_[i].empty() && tabCloseRects_[i].contains(localX, localY))
                {
                    if (isCloseOut)
                        *isCloseOut = true;
                    return static_cast<int>(i);
                }
            }
            for (size_t i = 0; i < tabHitRects_.size(); ++i)
            {
                if (!tabHitRects_[i].empty() && tabHitRects_[i].contains(localX, localY))
                    return static_cast<int>(i);
            }
            return -1;
        }

        bool handlePixelTabClick(int localX, int localY)
        {
            for (size_t i = 0; i < tabCloseRects_.size(); ++i)
            {
                if (!tabCloseRects_[i].empty() && tabCloseRects_[i].contains(localX, localY))
                {
                    closeTabByIndex(static_cast<int>(i));
                    return true;
                }
            }
            for (size_t i = 0; i < tabHitRects_.size(); ++i)
            {
                if (!tabHitRects_[i].empty() && tabHitRects_[i].contains(localX, localY))
                {
                    switchTab(static_cast<int>(i));
                    return true;
                }
            }
            return false;
        }

        void handlePixelTabMotion(int localX, int localY)
        {
            hoveredTabIdx_ = -1;
            hoveredCloseIdx_ = -1;
            tabRunBtnHovered_ = false;
            if (localX < 0 || localY < 0)
                return;
            if (!tabRunBtnRect_.empty() && tabRunBtnRect_.contains(localX, localY))
            {
                tabRunBtnHovered_ = true;
                return;
            }
            for (size_t i = 0; i < tabHitRects_.size(); ++i)
            {
                if (!tabHitRects_[i].empty() && tabHitRects_[i].contains(localX, localY))
                {
                    hoveredTabIdx_ = static_cast<int>(i);
                    if (i < tabCloseRects_.size() && tabCloseRects_[i].contains(localX, localY))
                        hoveredCloseIdx_ = static_cast<int>(i);
                    break;
                }
            }
        }
        void setStatusMessage(const std::string &msg) { statusMessage_ = msg; }
        void setFocusedPane(bool focused) { isFocusedPane_ = focused; }

        void applyUITheme(const UITheme &t)
        {
            currentUITheme_ = t;
            hasUITheme_ = true;
            tabBarBg_ = t.surfaces.titleBarBg.withAlpha(255);
            tabActiveBg_ = t.controls.tabActiveBg.withAlpha(255);
            tabInactiveBg_ = t.controls.tabInactiveBg.withAlpha(255);
            tabActiveFg_ = t.text.primary;
            tabInactiveFg_ = t.text.secondary;
            tabBorder_ = t.surfaces.borderSubtle;
            tabHoverBg_ = Color::lerp(tabBarBg_, Color::white(), 0.06f);
            statusBarBg_ = t.surfaces.titleBarBg.withAlpha(255);
            statusBarFg_ = t.text.secondary;
            for (auto &tab : tabs_)
            {
                if (tab.view)
                    tab.view->applyUITheme(t);
            }
        }
        void clearScrollbarDrag()
        {
            draggingVScroll_ = false;
            draggingHScroll_ = false;
            draggingMinimap_ = false;
        }
        bool isDraggingScrollbar() const { return draggingVScroll_ || draggingHScroll_ || draggingMinimap_; }

        void renderPixelScrollbars(UIRenderer &ui, const PixelRect &bodyRect, const UITheme &theme) const
        {
            vScrollRect_ = {};
            hScrollRect_ = {};
            minimapRect_ = {};
            if (bodyRect.empty() || isMarkdownPreview())
                return;
            auto *view = activeView();
            if (!view || activeTab_ < 0 || activeTab_ >= (int)tabs_.size())
                return;

            lastBodyRect_ = bodyRect;
            const int maxTop = view->maxScrollTop();
            const int visLines = std::max(1, view->codeTextHeight());
            const bool hasH = view->hasHorizontalScrollbar();
            const int barThick = 8;

            const bool showMini = (bodyRect.w >= 320 && bodyRect.h >= 60);
            const int miniW = showMini ? 68 : 0;
            if (showMini)
            {
                PixelRect mm{bodyRect.x + bodyRect.w - barThick - miniW - 2, bodyRect.y,
                             miniW, std::max(16, bodyRect.h - (hasH ? barThick + 2 : 0))};
                minimapRect_ = {mm.x - bodyRect.x, mm.y - bodyRect.y, mm.w, mm.h};
                EditorMinimap::renderMinimap(ui, mm, *tabs_[activeTab_].buffer, view,
                                             view->scrollTopLine(), visLines, view->cursor().row,
                                             theme, minimapHovered_ || draggingMinimap_);
            }

            if (maxTop > 0 && bodyRect.h > 16)
            {
                PixelRect track{bodyRect.x + bodyRect.w - barThick - 1, bodyRect.y + 2,
                                barThick, std::max(8, bodyRect.h - (hasH ? barThick + 4 : 4))};
                vScrollRect_ = {track.x - bodyRect.x, track.y - bodyRect.y, track.w, track.h};
                float visRatio = static_cast<float>(visLines) / static_cast<float>(visLines + maxTop);
                float scrRatio = static_cast<float>(view->scrollTopLine()) / static_cast<float>(maxTop);
                ui.drawScrollbar(track, visRatio, scrRatio, theme, vScrollHovered_ || draggingVScroll_);
            }

            if (hasH && bodyRect.w > 24)
            {
                int codeW = std::max(1, view->codeAreaWidth());
                int maxW = std::max(codeW + 1, view->maxLineWidth());
                int gutterPx = 0; // span across bottom of bodyRect cleanly
                PixelRect track{bodyRect.x + gutterPx + 2, bodyRect.y + bodyRect.h - barThick - 1,
                                std::max(8, bodyRect.w - gutterPx - (maxTop > 0 ? barThick + 4 : 4)), barThick};
                hScrollRect_ = {track.x - bodyRect.x, track.y - bodyRect.y, track.w, track.h};
                float visRatio = static_cast<float>(codeW) / static_cast<float>(maxW);
                float scrRatio = static_cast<float>(view->scrollLeftCol()) / static_cast<float>(std::max(1, maxW - codeW));
                ui.drawScrollbarH(track, visRatio, scrRatio, theme, hScrollHovered_ || draggingHScroll_);
            }
        }

        bool handlePixelScrollbarClick(int bodyLocalX, int bodyLocalY)
        {
            auto *view = activeView();
            if (!view)
                return false;
            if (!vScrollRect_.empty() && vScrollRect_.contains(bodyLocalX, bodyLocalY))
            {
                draggingVScroll_ = true;
                return handlePixelScrollbarDrag(bodyLocalX, bodyLocalY);
            }
            if (!minimapRect_.empty() && minimapRect_.contains(bodyLocalX, bodyLocalY))
            {
                draggingMinimap_ = true;
                return handlePixelScrollbarDrag(bodyLocalX, bodyLocalY);
            }
            if (!hScrollRect_.empty() && hScrollRect_.contains(bodyLocalX, bodyLocalY))
            {
                draggingHScroll_ = true;
                return handlePixelScrollbarDrag(bodyLocalX, bodyLocalY);
            }
            return false;
        }

        bool handlePixelScrollbarDrag(int bodyLocalX, int bodyLocalY)
        {
            auto *view = activeView();
            if (!view)
                return false;
            if (draggingVScroll_ && !vScrollRect_.empty())
            {
                int maxTop = view->maxScrollTop();
                if (maxTop > 0)
                {
                    float ratio = std::clamp(static_cast<float>(bodyLocalY - vScrollRect_.y) /
                                                 static_cast<float>(std::max(1, vScrollRect_.h)),
                                             0.0f, 1.0f);
                    view->scrollTo(static_cast<int>(std::lround(ratio * maxTop)));
                }
                return true;
            }
            if (draggingMinimap_ && !minimapRect_.empty() && activeTab_ >= 0 && activeTab_ < (int)tabs_.size())
            {
                int target = EditorMinimap::targetScrollRow(minimapRect_, bodyLocalY,
                                                            tabs_[activeTab_].buffer->lineCount(),
                                                            std::max(1, view->codeTextHeight()));
                view->scrollTo(target);
                return true;
            }
            if (draggingHScroll_ && !hScrollRect_.empty())
            {
                int codeW = std::max(1, view->codeAreaWidth());
                int maxW = view->maxLineWidth();
                if (maxW > codeW)
                {
                    float ratio = std::clamp(static_cast<float>(bodyLocalX - hScrollRect_.x) /
                                                 static_cast<float>(std::max(1, hScrollRect_.w)),
                                             0.0f, 1.0f);
                    view->scrollHorizontalTo(static_cast<int>(std::lround(ratio * (maxW - codeW))));
                }
                return true;
            }
            return false;
        }

        bool updatePixelScrollbarHover(int bodyLocalX, int bodyLocalY) const
        {
            vScrollHovered_ = (bodyLocalX >= 0 && bodyLocalY >= 0 &&
                               !vScrollRect_.empty() && vScrollRect_.contains(bodyLocalX, bodyLocalY));
            hScrollHovered_ = (bodyLocalX >= 0 && bodyLocalY >= 0 &&
                               !hScrollRect_.empty() && hScrollRect_.contains(bodyLocalX, bodyLocalY));
            minimapHovered_ = (bodyLocalX >= 0 && bodyLocalY >= 0 &&
                               !minimapRect_.empty() && minimapRect_.contains(bodyLocalX, bodyLocalY));
            return vScrollHovered_ || hScrollHovered_ || minimapHovered_;
        }
        bool setScrollbarProximity(bool showV, bool showH)
        {
            auto view = activeView();
            if (!view)
                return false;
            return view->setScrollbarVisibility(showV || draggingVScroll_, showH || draggingHScroll_);
        }
        void scrollTabBar(int delta)
        {
            tabScrollOffset_ += delta;
            clampTabScroll();
        }
        int tabIndexAtCol(int col, bool *isCloseBtn = nullptr,
                          bool *isLeftArrow = nullptr, bool *isRightArrow = nullptr) const
        {
            if (isCloseBtn)
                *isCloseBtn = false;
            if (isLeftArrow)
                *isLeftArrow = false;
            if (isRightArrow)
                *isRightArrow = false;
            if (!showTabBar_ || col < 0 || col >= totalCols_)
                return -1;

            int totalW = computeTabBarTotalWidth();
            bool hasLeft = (tabScrollOffset_ > 0);
            bool hasRight = (totalW - tabScrollOffset_ > totalCols_);

            if (hasLeft && col == 0)
            {
                if (isLeftArrow)
                    *isLeftArrow = true;
                return -1;
            }
            if (hasRight && col == totalCols_ - 1)
            {
                if (isRightArrow)
                    *isRightArrow = true;
                return -1;
            }

            int c = -tabScrollOffset_;
            for (int i = 0; i < (int)tabs_.size(); i++)
            {
                int labelLen = utf8Len(formatTabLabel(i));
                int tabEnd = c + labelLen;
                if (col >= c && col < tabEnd)
                {
                    if (isCloseBtn)
                        *isCloseBtn = (col >= tabEnd - 3);
                    return i;
                }
                c = tabEnd + 1; // +1 for separator │
            }
            return -1;
        }

        int insertIndexAtCol(int col) const
        {
            if (!showTabBar_)
                return (int)tabs_.size();
            int c = -tabScrollOffset_;
            for (int i = 0; i < (int)tabs_.size(); i++)
            {
                int labelLen = utf8Len(formatTabLabel(i));
                int mid = c + labelLen / 2;
                if (col < mid)
                    return i;
                c += labelLen + 1; // +1 for separator │
            }
            return (int)tabs_.size();
        }

        int pixelInsertIndexAt(int localX) const
        {
            if (!showTabBar_)
                return (int)tabs_.size();
            for (size_t i = 0; i < tabHitRects_.size(); ++i)
            {
                if (tabHitRects_[i].empty())
                    continue;
                if (localX < tabHitRects_[i].x + tabHitRects_[i].w / 2)
                    return static_cast<int>(i);
            }
            return (int)tabs_.size();
        }

        void setTabDragPreview(int sourceIdx, int insertIdx, const std::string &filename, int cursorLocalX = -1)
        {
            tabDragActive_ = true;
            tabDragSourceIdx_ = sourceIdx;
            tabDragInsertIdx_ = std::clamp(insertIdx, 0, (int)tabs_.size());
            tabDragCursorX_ = cursorLocalX;
            if (sourceIdx >= 0 && sourceIdx < (int)tabs_.size())
            {
                tabDragLabel_ = formatTabLabel(sourceIdx);
                const std::string &fp = tabs_[sourceIdx].filePath;
                tabDragRawLabel_ = fp.empty() ? "Untitled" : std::filesystem::path(fp).filename().string();
            }
            else
            {
                std::string name = filename.empty() ? "Untitled" : std::filesystem::path(filename).filename().string();
                tabDragRawLabel_ = name;
                tabDragLabel_ = " " + fileIconForName(name, false) + " " + name + " \xC3\x97 ";
            }
            tabDragWidth_ = utf8Len(tabDragLabel_) + 1; // +1 for separator │
            if (tabAnimOffset_.size() != tabs_.size())
                tabAnimOffset_.assign(tabs_.size(), 0.0f);
        }

        void clearTabDragPreview()
        {
            tabDragActive_ = false;
            tabDragSourceIdx_ = -1;
            tabDragInsertIdx_ = -1;
            tabDragCursorX_ = -1;
            tabDragRawLabel_.clear();
        }

        bool hasActiveAnimation() const
        {
            for (int i = 0; i < (int)tabs_.size() && i < (int)tabAnimOffset_.size(); i++)
            {
                if (std::abs(tabAnimTarget(i) - tabAnimOffset_[i]) >= 0.05f)
                    return true;
            }
            auto *view = activeView();
            return view && view->hasActiveAnimation();
        }

        bool tickAnimations(float dt)
        {
            bool active = false;
            if (tabAnimOffset_.size() != tabs_.size())
                tabAnimOffset_.resize(tabs_.size(), 0.0f);

            if (dt > 0.0f)
            {
                float alpha = 1.0f - std::exp(-20.0f * dt);
                for (int i = 0; i < (int)tabs_.size(); i++)
                {
                    float target = tabAnimTarget(i);
                    float diff = target - tabAnimOffset_[i];
                    if (std::abs(diff) >= 0.05f)
                    {
                        tabAnimOffset_[i] += diff * alpha;
                        if (std::abs(target - tabAnimOffset_[i]) < 0.05f)
                            tabAnimOffset_[i] = target;
                        active = true;
                    }
                    else if (tabAnimOffset_[i] != target)
                    {
                        tabAnimOffset_[i] = target;
                        active = true;
                    }
                }
            }

            auto *view = activeView();
            if (view && view->tickSmoothScroll(dt))
                active = true;

            return active || hasActiveAnimation();
        }

        // Go to a specific line (0-based)
        void goToLine(int line)
        {
            auto view = activeView();
            if (!view || activeTab_ < 0)
                return;
            auto &buf = *tabs_[activeTab_].buffer;
            line = std::max(0, std::min(line, buf.lineCount() - 1));
            view->setCursor({line, 0});
            statusMessage_ = "Line " + std::to_string(line + 1);
        }

        // Check if editor has a selection
        bool hasSelection() const
        {
            auto view = activeView();
            return view && view->selection().active;
        }

        // Get selected text (empty if no selection)
        std::string getSelectedText() const
        {
            auto view = activeView();
            if (!view || activeTab_ < 0)
                return "";
            return view->getSelectedText();
        }

        // Get the text buffer for regex searching
        const TextBuffer *activeBuffer() const
        {
            if (activeTab_ >= 0 && activeTab_ < (int)tabs_.size())
                return tabs_[activeTab_].buffer.get();
            return nullptr;
        }

        // Get mutable buffer (for replace operations)
        TextBuffer *activeBufferMut()
        {
            if (activeTab_ >= 0 && activeTab_ < (int)tabs_.size())
                return tabs_[activeTab_].buffer.get();
            return nullptr;
        }

        bool cursorScreenPos(int &outRow, int &outCol) const
        {
            auto view = activeView();
            if (!view)
                return false;
            if (!view->cursorScreenPos(outRow, outCol))
                return false;
            outRow += (showTabBar_ ? 1 : 0);
            return true;
        }

        uint64_t activeBufferVersion() const
        {
            return activeBuffer() ? activeBuffer()->version() : 0;
        }

        // Set cursor to specific row/col and ensure visible
        void setCursorPosition(int row, int col)
        {
            auto view = activeView();
            if (!view)
                return;
            view->setCursor({row, col});
        }

        std::string getCurrentFilePath() const
        {
            if (activeTab_ >= 0 && activeTab_ < (int)tabs_.size())
                return tabs_[activeTab_].filePath;
            return "";
        }

        // Get text from line 0 to the cursor row (inclusive)
        std::string getTextToCursorLine() const
        {
            auto view = activeView();
            if (!view || activeTab_ < 0)
                return "";
            auto &buf = *tabs_[activeTab_].buffer;
            int endRow = view->cursor().row;
            std::string result;
            for (int r = 0; r <= endRow && r < buf.lineCount(); r++)
            {
                if (r > 0)
                    result += '\n';
                result += buf.getLine(r);
            }
            return result;
        }

        // Get the full buffer content (all lines)
        std::string getFullBufferText() const
        {
            if (activeTab_ < 0 || activeTab_ >= (int)tabs_.size())
                return "";
            auto &buf = *tabs_[activeTab_].buffer;
            std::string result;
            for (int r = 0; r < buf.lineCount(); r++)
            {
                if (r > 0)
                    result += '\n';
                result += buf.getLine(r);
            }
            return result;
        }

        // Hover support for tab bar
        void setHoverCol(int col) { hoverCol_ = col; }

        // ── Inline diagnostics ──────────────────────────────────────

        void setEditorDiagnostics(const std::unordered_map<int, int> &diags)
        {
            if (activeView())
                activeView()->setDiagnostics(diags);
        }

        void clearEditorDiagnostics()
        {
            if (activeView())
                activeView()->clearDiagnostics();
        }

        // ── Debug support ───────────────────────────────────────────

        void setDebugLine(int line)
        {
            if (activeView())
                activeView()->setDebugLine(line);
        }

        void clearDebugLine()
        {
            if (activeView())
                activeView()->setDebugLine(-1);
        }

        void toggleBreakpoint(int line, const std::string &type = "pause")
        {
            if (activeView())
                activeView()->toggleBreakpoint(line, type);
        }

        void addBreakpoint(int line, const std::string &type = "pause")
        {
            if (activeView())
                activeView()->addBreakpoint(line, type);
        }

        void removeBreakpoint(int line)
        {
            if (activeView())
                activeView()->removeBreakpoint(line);
        }

        void clearBreakpoints()
        {
            if (activeView())
                activeView()->clearBreakpoints();
        }

        const std::unordered_map<int, std::string> *breakpoints() const
        {
            auto view = activeView();
            return view ? &view->breakpoints() : nullptr;
        }

        // Check if a breakpoint was toggled by a gutter click (returns line, -1 if none).
        // Consuming it resets to -1.
        int consumeBreakpointToggle()
        {
            int line = lastToggledBreakpointLine_;
            lastToggledBreakpointLine_ = -1;
            return line;
        }

        // Get the buffer row at the cursor position (0-based)
        int cursorRow() const
        {
            auto view = activeView();
            return view ? view->cursor().row : -1;
        }

        // ── Autocomplete support ────────────────────────────────────

        // Insert text at the current cursor position
        void insertTextAtCursor(const std::string &text)
        {
            auto view = activeView();
            if (!view)
                return;
            view->insertText(text);
        }

        // Set ghost text (inline autocomplete suggestion)
        void setGhostText(const std::string &text, int line, int col)
        {
            auto view = activeView();
            if (view)
                view->setGhostText(text, line, col);
        }

        void clearGhostText()
        {
            auto view = activeView();
            if (view)
                view->clearGhostText();
        }

        // Set active tab stop highlight (for snippet mode)
        void setActiveTabStop(int line, int col, int length)
        {
            auto view = activeView();
            if (view)
                view->setActiveTabStop(line, col, length);
        }

        void clearActiveTabStop()
        {
            auto view = activeView();
            if (view)
                view->clearActiveTabStop();
        }

        // Set selection range in the active editor
        void setSelection(int startRow, int startCol, int endRow, int endCol)
        {
            auto view = activeView();
            if (!view)
                return;
            view->setCursor({startRow, startCol});
            view->selection().active = true;
            view->selection().anchor = {startRow, startCol};
            view->selection().cursor = {endRow, endCol};
            view->setCursor({endRow, endCol});
        }

        void clearSelection()
        {
            auto view = activeView();
            if (view)
                view->clearSelection();
        }

        // Check if ghost text is currently showing
        bool hasGhostText() const
        {
            auto view = activeView();
            return view && view->hasGhostText();
        }

        // Get the ghost text string (for Tab acceptance)
        std::string getGhostText() const
        {
            auto view = activeView();
            if (view && view->hasGhostText())
                return view->ghostText();
            return "";
        }

        // ── Tab bar click ────────────────────────────────────────

        void handleTabBarClick(int col)
        {
            bool isClose = false;
            bool isLeft = false;
            bool isRight = false;
            int idx = tabIndexAtCol(col, &isClose, &isLeft, &isRight);
            if (isLeft)
            {
                scrollTabBar(-12);
                return;
            }
            if (isRight)
            {
                scrollTabBar(12);
                return;
            }
            if (idx >= 0)
            {
                if (isClose)
                    closeTabByIndex(idx);
                else
                    switchTab(idx);
            }
        }

    private:
        const ThemeData &theme_;

        std::vector<EditorTab> tabs_;
        int activeTab_ = -1;
        std::unique_ptr<EditorInput> input_;

        int totalCols_ = 80;
        int totalRows_ = 24;
        bool showTabBar_ = true;
        int tabScrollOffset_ = 0;
        bool isFocusedPane_ = true;
        bool draggingVScroll_ = false;
        bool draggingHScroll_ = false;
        bool draggingMinimap_ = false;
        std::string statusMessage_;
        int hoverCol_ = -1;

        // Live sliding tab-bar drag preview state
        bool tabDragActive_ = false;
        int tabDragSourceIdx_ = -1;
        int tabDragInsertIdx_ = -1;
        int tabDragCursorX_ = -1;
        std::string tabDragLabel_;
        std::string tabDragRawLabel_;
        int tabDragWidth_ = 0;
        std::vector<float> tabAnimOffset_;

        // Breakpoint toggle notification: set by gutter click, consumed by layout manager
        int lastToggledBreakpointLine_ = -1;

        // Theme colors
        Color tabBarBg_ = {30, 30, 30};
        Color tabActiveBg_ = {38, 38, 38};
        Color tabInactiveBg_ = {24, 24, 24};
        Color tabActiveFg_ = {230, 230, 230};
        Color tabInactiveFg_ = {128, 128, 128};
        Color tabBorder_ = {51, 51, 51};
        Color tabHoverBg_ = {45, 45, 45};
        Color statusBarBg_ = {0, 122, 204};
        Color statusBarFg_ = {255, 255, 255};
        UITheme currentUITheme_{};
        bool hasUITheme_ = false;
        bool showStatusBar_ = false;
        bool pixelTabBar_ = true;
        mutable std::vector<PixelRect> tabHitRects_;
        mutable std::vector<PixelRect> tabCloseRects_;
        mutable int hoveredTabIdx_ = -1;
        mutable int hoveredCloseIdx_ = -1;
        mutable PixelRect tabRunBtnRect_{};
        mutable bool tabRunBtnHovered_ = false;
        mutable PixelRect lastBodyRect_{};
        mutable PixelRect vScrollRect_{};
        mutable PixelRect hScrollRect_{};
        mutable PixelRect minimapRect_{};
        mutable bool vScrollHovered_ = false;
        mutable bool hScrollHovered_ = false;
        mutable bool minimapHovered_ = false;
        mutable std::vector<MarkdownCopyHit> mdCopyHits_;
        mutable std::vector<BreadcrumbHit> breadcrumbHits_;
        mutable int mdMaxScrollY_ = 0;
        mutable int mdCopiedBlockIdx_ = -1;
        mutable Uint64 mdCopiedUntilMs_ = 0;

        void loadThemeColors()
        {
            tabBarBg_ = getUIColor(theme_, "tab_bar_bg", tabBarBg_);
            tabActiveBg_ = getUIColor(theme_, "tab_active_bg", tabActiveBg_);
            tabInactiveBg_ = getUIColor(theme_, "tab_inactive_bg", tabInactiveBg_);
            tabActiveFg_ = getUIColor(theme_, "tab_active_fg", tabActiveFg_);
            tabInactiveFg_ = getUIColor(theme_, "tab_inactive_fg", tabInactiveFg_);
            tabBorder_ = getUIColor(theme_, "tab_border", tabBorder_);
            statusBarBg_ = getUIColor(theme_, "statusbar_bg", statusBarBg_);
            statusBarFg_ = getUIColor(theme_, "statusbar_fg", statusBarFg_);
        }

        EditorView *activeView() const
        {
            if (activeTab_ >= 0 && activeTab_ < (int)tabs_.size())
                return tabs_[activeTab_].view.get();
            return nullptr;
        }

        Rect editorRect() const
        {
            int startRow = topChromeRows();
            int statusRows = showStatusBar_ ? 1 : 0;
            int height = totalRows_ - startRow - statusRows;
            return {0, startRow, totalCols_, std::max(1, height)};
        }

        std::string formatTabLabel(int index) const
        {
            const auto &tab = tabs_[index];
            std::string label = " ";
            std::string filename;
            if (tab.filePath.empty())
                filename = "Untitled";
            else
                filename = std::filesystem::path(tab.filePath).filename().string();
            label += fileIconForName(filename, false) + " " + filename;
            if (tab.buffer->isModified())
                label += " \xE2\x97\x8F"; // ●
            label += " \xC3\x97 ";        // ×
            return label;
        }

        int computeTabBarTotalWidth() const
        {
            int w = 0;
            for (int i = 0; i < (int)tabs_.size(); i++)
                w += utf8Len(formatTabLabel(i)) + 1; // +1 for separator │
            return w;
        }

        void clampTabScroll()
        {
            int maxScroll = std::max(0, computeTabBarTotalWidth() - totalCols_);
            tabScrollOffset_ = std::clamp(tabScrollOffset_, 0, maxScroll);
        }

        static Color blendColor(Color a, Color b, float t)
        {
            float inv = 1.0f - t;
            return {
                static_cast<uint8_t>(std::clamp(a.r * inv + b.r * t, 0.0f, 255.0f)),
                static_cast<uint8_t>(std::clamp(a.g * inv + b.g * t, 0.0f, 255.0f)),
                static_cast<uint8_t>(std::clamp(a.b * inv + b.b * t, 0.0f, 255.0f))};
        }

        float tabAnimTarget(int i) const
        {
            if (!tabDragActive_)
                return 0.0f;
            if (tabDragSourceIdx_ < 0)
                return (i >= tabDragInsertIdx_) ? static_cast<float>(tabDragWidth_) : 0.0f;
            if (i == tabDragSourceIdx_)
                return 0.0f;
            if (tabDragInsertIdx_ <= tabDragSourceIdx_)
                return (i >= tabDragInsertIdx_ && i < tabDragSourceIdx_) ? static_cast<float>(tabDragWidth_) : 0.0f;
            return (i > tabDragSourceIdx_ && i < tabDragInsertIdx_) ? -static_cast<float>(tabDragWidth_) : 0.0f;
        }

        // ── Tab bar rendering ────────────────────────────────────────

        void renderTabBar(std::vector<Cell> &row, int originX = 0) const
        {
            int maxCols = std::min(totalCols_, (int)row.size() - originX);
            if (maxCols <= 0) return;

            // Fill background
            for (int c = 0; c < maxCols; c++)
            {
                auto &cell = row[originX + c];
                cell.ch = U' ';
                cell.bg = tabBarBg_;
                cell.fg = tabInactiveFg_;
                cell.underline = false;
                cell.dirty = true;
            }

            // Render each non-dragged tab shifted by its animated offset
            int baseCol = -tabScrollOffset_;
            for (int i = 0; i < (int)tabs_.size(); i++)
            {
                std::string label = formatTabLabel(i);
                int labelLen = utf8Len(label);

                if (tabDragActive_ && i == tabDragSourceIdx_)
                {
                    baseCol += labelLen + 1;
                    continue;
                }

                int shift = (i < (int)tabAnimOffset_.size()) ? static_cast<int>(std::lround(tabAnimOffset_[i])) : 0;
                int col = baseCol + shift;
                baseCol += labelLen + 1;

                if (col >= maxCols)
                    continue;

                bool active = (i == activeTab_);
                Color fg = active ? tabActiveFg_ : tabInactiveFg_;
                Color bg = active ? tabActiveBg_ : tabInactiveBg_;

                // Check if hover is on the × close button (last 3 display cols: "× ")
                bool hoverOnClose = (!tabDragActive_ && hoverCol_ >= col + labelLen - 3 && hoverCol_ < col + labelLen);

                if (!tabDragActive_ && !active && hoverCol_ >= col && hoverCol_ < col + labelLen && !hoverOnClose)
                    bg = tabHoverBg_;

                // Write label with per-character color override for × hover, clipped to [0, maxCols)
                {
                    size_t si = 0;
                    int c = col;
                    int charIdx = 0;
                    while (si < label.size() && c < maxCols)
                    {
                        char32_t ch = utf8Decode(label, si);
                        if (c >= 0)
                        {
                            auto &cell = row[originX + c];
                            cell.ch = ch;
                            cell.fg = fg;
                            cell.bg = bg;
                            cell.underline = false;
                            // If hovering on × region, make those chars red bg
                            if (hoverOnClose && charIdx >= labelLen - 3)
                            {
                                cell.bg = {180, 40, 40};
                                cell.fg = {255, 255, 255};
                            }
                            cell.dirty = true;
                        }
                        c++;
                        charIdx++;
                    }
                    col = c;
                }

                // Tab separator
                if (col >= 0 && col < maxCols)
                {
                    auto &cell = row[originX + col];
                    cell.ch = U'│';
                    cell.fg = tabBorder_;
                    cell.bg = tabBarBg_;
                    cell.underline = false;
                    cell.dirty = true;
                }
            }

            // Render dragged tab preview cleanly inside the opened gap
            if (tabDragActive_ && tabDragInsertIdx_ >= 0)
            {
                int gapCol = -tabScrollOffset_;
                int limit = std::min(tabDragInsertIdx_, (int)tabs_.size());
                for (int i = 0; i < limit; i++)
                    gapCol += utf8Len(formatTabLabel(i)) + 1;
                if (tabDragSourceIdx_ >= 0 && tabDragInsertIdx_ > tabDragSourceIdx_)
                    gapCol -= tabDragWidth_;

                Color previewBg = blendColor(tabActiveBg_, statusBarBg_, 0.35f);
                size_t si = 0;
                int c = gapCol;
                while (si < tabDragLabel_.size() && c < maxCols)
                {
                    char32_t ch = utf8Decode(tabDragLabel_, si);
                    if (c >= 0)
                    {
                        auto &cell = row[originX + c];
                        cell.ch = ch;
                        cell.fg = tabActiveFg_;
                        cell.bg = previewBg;
                        cell.underline = true;
                        cell.dirty = true;
                    }
                    c++;
                }
                if (c >= 0 && c < maxCols)
                {
                    auto &cell = row[originX + c];
                    cell.ch = U'│';
                    cell.fg = statusBarBg_;
                    cell.bg = tabBarBg_;
                    cell.underline = false;
                    cell.dirty = true;
                }
            }

            // Scroll indicators when tabs overflow
            if (tabScrollOffset_ > 0 && maxCols > 0)
            {
                auto &cell = row[originX];
                cell.ch = U'\u25C0'; // ◀
                cell.fg = tabActiveFg_;
                cell.bg = tabBarBg_;
                cell.dirty = true;
            }
            int totalW = computeTabBarTotalWidth();
            if (totalW - tabScrollOffset_ > maxCols && maxCols > 1)
            {
                auto &cell = row[originX + maxCols - 1];
                cell.ch = U'\u25B6'; // ▶
                cell.fg = tabActiveFg_;
                cell.bg = tabBarBg_;
                cell.dirty = true;
            }
        }

        // ── Status bar rendering ─────────────────────────────────────

        void renderStatusBar(std::vector<Cell> &row, int originX = 0) const
        {
            int maxCols = std::min(totalCols_, (int)row.size() - originX);
            if (maxCols <= 0) return;

            Color barBg = Color::fromHex(0x0E1522FF);
            Color barFg = Color::fromHex(0x8B9BB4FF);
            if (!isFocusedPane_)
            {
                barBg = Color::fromHex(0x0B111CFF);
                barFg = Color::fromHex(0x5A6B85FF);
            }

            // Fill background
            for (int c = 0; c < maxCols; c++)
            {
                auto &cell = row[originX + c];
                cell.ch = U' ';
                cell.bg = barBg;
                cell.fg = barFg;
                cell.dirty = true;
            }

            // Left side: mode + file info
            std::string left = " EDIT";
            if (activeTab_ >= 0)
            {
                auto info = getStatusInfo();
                left += " │ " + info.filename;
                if (info.modified)
                    left += " [+]";
            }

            // Right side: cursor position + language
            std::string right;
            if (activeTab_ >= 0)
            {
                auto info = getStatusInfo();
                right = "Ln " + std::to_string(info.cursorRow) +
                        ", Col " + std::to_string(info.cursorCol) +
                        " │ " + info.language +
                        " │ " + info.encoding + " ";
            }

            // Write left (UTF-8 aware)
            utf8Write(row, originX, left, barFg, barBg);

            // Write right (right-aligned, UTF-8 aware)
            int rightLen = utf8Len(right);
            int rightStart = originX + maxCols - rightLen;
            if (rightStart >= originX)
                utf8Write(row, rightStart, right, barFg, barBg);

            // Center: transient message (truncate so it never overlaps right-side info)
            if (!statusMessage_.empty())
            {
                int leftLen = utf8Len(left);
                int msgLen = utf8Len(statusMessage_);
                int msgStart = originX + (maxCols - msgLen) / 2;
                if (msgStart < originX + leftLen + 2)
                    msgStart = originX + leftLen + 2;
                int avail = (rightStart > originX ? rightStart : originX + maxCols) - msgStart - 2;
                if (avail > 0 && msgStart < originX + maxCols)
                {
                    std::string msg = statusMessage_;
                    if (utf8Len(msg) > avail)
                    {
                        // Truncate by codepoints to fit avail
                        size_t si = 0;
                        int count = 0;
                        while (si < msg.size() && count < avail)
                        {
                            utf8Decode(msg, si);
                            count++;
                        }
                        msg.resize(si);
                    }
                    utf8Write(row, msgStart, msg, statusBarFg_, barBg);
                }
            }
        }
    };

} // namespace xterm
