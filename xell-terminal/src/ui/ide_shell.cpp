#include "ide_shell.hpp"
#include "../settings/keymap_manager.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace xterm
{

    IDEShell::~IDEShell()
    {
        shutdown();
    }

    void IDEShell::shutdown()
    {
        if (sizeWECursor_)
        {
            SDL_DestroyCursor(sizeWECursor_);
            sizeWECursor_ = nullptr;
        }
        if (ibeamCursor_)
        {
            SDL_DestroyCursor(ibeamCursor_);
            ibeamCursor_ = nullptr;
        }
        if (arrowCursor_)
        {
            SDL_DestroyCursor(arrowCursor_);
            arrowCursor_ = nullptr;
        }
        if (pointerCursor_)
        {
            SDL_DestroyCursor(pointerCursor_);
            pointerCursor_ = nullptr;
        }
        cursorMode_ = 0;
    }

    void IDEShell::updateCursor(int mode)
    {
        if (mode == cursorMode_)
            return;
        if (!sizeWECursor_)
            sizeWECursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
        if (!ibeamCursor_)
            ibeamCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
        if (!arrowCursor_)
            arrowCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
        if (!pointerCursor_)
            pointerCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
        SDL_Cursor *cur = arrowCursor_;
        if (mode == 1)
            cur = sizeWECursor_;
        else if (mode == 2)
            cur = ibeamCursor_;
        else if (mode == 3)
            cur = pointerCursor_;
        SDL_SetCursor(cur);
        cursorMode_ = mode;
    }

    void IDEShell::computeLayout(int winW, int winH, bool ideMode, const UITheme &theme)
    {
        winW_ = std::max(1, winW);
        const int topH = theme.metrics.topBarHeight;

        if (!ideMode)
        {
            layout_.topBar = {0, 0, winW, topH};
            layout_.activityBar = {};
            layout_.statusBar = {};
            layout_.aiPanel = {};
            layout_.workspace = {0, topH, winW, std::max(1, winH - topH)};
            updateHitRects(false, theme);
            return;
        }

        const int statusH = theme.metrics.statusBarHeight;
        const int actW = theme.metrics.activityBarWidth;
        const int bodyY = topH;
        const int bodyH = std::max(1, winH - topH - statusH);

        layout_.topBar = {0, 0, winW, topH};
        layout_.statusBar = {0, std::max(topH, winH - statusH), winW, statusH};
        layout_.activityBar = {0, bodyY, actW, bodyH};

        int maxAiW = std::max(240, winW / 2);
        int aiW = showAI_ ? std::clamp(aiPanelWidth_, 240, maxAiW) : 0;
        if (winW - actW - aiW < 260)
            aiW = 0;

        layout_.aiPanel = (aiW > 0) ? PixelRect{winW - aiW, bodyY, aiW, bodyH} : PixelRect{};
        layout_.workspace = {actW, bodyY, std::max(120, winW - actW - aiW), bodyH};

        updateHitRects(true, theme);
    }

    void IDEShell::updateHitRects(bool ideMode, const UITheme &theme)
    {
        if (!ideMode)
        {
            topToggleRects_.fill({});
            activityRects_.fill({});
            themePillRect_ = {};
            fileMenuBtnRect_ = {};
            fileMenu_.close();
            return;
        }

        const int btnW = 26;
        const int btnH = 22;
        const int gap = 6;
        const int by = (theme.metrics.topBarHeight - btnH) / 2;
        fileMenuBtnRect_ = {84, by, 44, btnH};
        int rightX = winW_ - 12;

        for (int i = 3; i >= 0; --i)
        {
            rightX -= btnW;
            topToggleRects_[static_cast<size_t>(i)] = {rightX, by, btnW, btnH};
            rightX -= gap;
        }

        const int actW = layout_.activityBar.w;
        const int actY = layout_.activityBar.y;
        const int itemSize = 36;
        const int itemX = (actW - itemSize) / 2;
        for (int i = 0; i < 5; ++i)
        {
            activityRects_[static_cast<size_t>(i)] = {itemX, actY + 8 + i * 42, itemSize, itemSize};
        }
        // Bottom-anchored theme switcher icon
        activityRects_[5] = {itemX, layout_.activityBar.y + layout_.activityBar.h - itemSize - 10, itemSize, itemSize};

        // Approximate theme pill hit area on the far right of status bar
        themePillRect_ = {winW_ - 120, layout_.statusBar.y + 2, 112, std::max(18, layout_.statusBar.h - 4)};

        if (!layout_.aiPanel.empty())
        {
            const int pad = theme.metrics.panelPadding;
            const int compH = 60;
            aiComposerRect_ = {layout_.aiPanel.x + pad, layout_.aiPanel.y + layout_.aiPanel.h - compH - pad,
                               layout_.aiPanel.w - pad * 2, compH};
        }
        else
        {
            aiComposerRect_ = {};
        }
    }

    std::vector<PixelRect> IDEShell::getTopBarInteractiveRects() const
    {
        std::vector<PixelRect> rects;
        rects.reserve(5);
        if (!fileMenuBtnRect_.empty())
            rects.push_back(fileMenuBtnRect_);
        for (const auto &r : topToggleRects_)
        {
            if (!r.empty())
                rects.push_back(r);
        }
        return rects;
    }

    void IDEShell::openFileDropdown()
    {
        std::vector<PopupMenuItem> recentSub;
        for (size_t i = 0; i < cachedRecentFolders_.size() && i < 6; ++i)
        {
            const std::string &p = cachedRecentFolders_[i];
            std::string name = std::filesystem::path(p).filename().string();
            if (name.empty())
                name = p;
            recentSub.push_back({"recent:" + p, name + "  (Folder)", "", true});
        }
        if (!cachedRecentFolders_.empty() && !cachedRecentFiles_.empty())
            recentSub.push_back({"sep_rec", "", "", false, true});
        for (size_t i = 0; i < cachedRecentFiles_.size() && i < 8; ++i)
        {
            const std::string &p = cachedRecentFiles_[i];
            std::string name = std::filesystem::path(p).filename().string();
            if (name.empty())
                name = p;
            recentSub.push_back({"recent:" + p, name, "", true});
        }
        if (recentSub.empty())
            recentSub.push_back({"none", "(No recent items)", "", false});

        std::vector<PopupMenuItem> items = {
            {"new_file", "New File", "Ctrl+N", true},
            {"new_folder", "New Folder", "", true},
            {"sep1", "", "", false, true},
            {"open_file", "Open File...", "Ctrl+O", true},
            {"open_folder", "Open Folder...", "Ctrl+Shift+O", true},
            {"open_recent", "Open Recent", "", true, false, false, false, true, std::move(recentSub)},
            {"sep2", "", "", false, true},
            {"save", "Save", "Ctrl+S", true},
            {"save_as", "Save As...", "Ctrl+Shift+S", true},
            {"save_all", "Save All", "", true},
            {"auto_save", "Auto Save", "", true, false, false, cachedAutoSave_},
            {"revert_file", "Revert File", "", true},
            {"sep3", "", "", false, true},
            {"close_editor", "Close Editor", "Ctrl+W", true},
            {"close_folder", "Close Folder", "", true},
            {"sep4", "", "", false, true},
            {"exit", "Exit", "Ctrl+Q", true},
        };
        fileMenu_.open(fileMenuBtnRect_.x, layout_.topBar.h + 2, std::move(items));
    }

    ShellAction IDEShell::handleEvent(const SDL_Event &ev, bool ideMode)
    {
        if (!ideMode)
            return ShellAction::None;

        if (fileMenu_.isOpen())
        {
            if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE)
            {
                fileMenu_.close();
                return ShellAction::Consumed;
            }
            if (ev.type == SDL_EVENT_MOUSE_MOTION)
            {
                bool overItem = fileMenu_.handleMotion(static_cast<int>(ev.motion.x), static_cast<int>(ev.motion.y));
                updateCursor(overItem ? 3 : 0);
                return ShellAction::Consumed;
            }
            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT)
            {
                const int mx = static_cast<int>(ev.button.x);
                const int my = static_cast<int>(ev.button.y);
                if (fileMenuBtnRect_.contains(mx, my))
                {
                    fileMenu_.close();
                    return ShellAction::Consumed;
                }
                std::string cmd;
                fileMenu_.handleClick(mx, my, cmd);
                if (!cmd.empty())
                {
                    pendingFileCmd_ = std::move(cmd);
                    return ShellAction::FileCommand;
                }
                return ShellAction::Consumed;
            }
        }

        if (ev.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
        {
            bool changed = (hoverTopBtn_ != -1 || hoverActivityBtn_ != -1 || hoverThemePill_ || hoverDiagPill_ || hoverFileMenuBtn_);
            hoverTopBtn_ = -1;
            hoverActivityBtn_ = -1;
            hoverThemePill_ = false;
            hoverDiagPill_ = false;
            hoverFileMenuBtn_ = false;
            aiPanel_.clearHover();
            return changed ? ShellAction::Consumed : ShellAction::None;
        }

        if (ev.type == SDL_EVENT_KEY_DOWN)
        {
            const auto &key = ev.key;
            bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
            bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;
            if (ctrl && shift && key.key == SDLK_I)
            {
                toggleAI();
                return ShellAction::ToggleAI;
            }
            if (!layout_.aiPanel.empty() && aiPanel_.isComposerFocused() &&
                !KeymapManager::instance().matches(KeyAction::OpenSettings, key))
            {
                if (aiPanel_.handleEvent(ev, layout_.aiPanel))
                    return ShellAction::Consumed;
            }
            return ShellAction::None;
        }

        if (ev.type == SDL_EVENT_TEXT_INPUT)
        {
            if (!layout_.aiPanel.empty() && aiPanel_.isComposerFocused())
            {
                if (aiPanel_.handleEvent(ev, layout_.aiPanel))
                    return ShellAction::Consumed;
            }
            return ShellAction::None;
        }

        if (ev.type == SDL_EVENT_MOUSE_WHEEL)
        {
            int wx = static_cast<int>(ev.wheel.mouse_x);
            int wy = static_cast<int>(ev.wheel.mouse_y);
            if (wx == 0 && wy == 0)
            {
                float fmx = -1.0f, fmy = -1.0f;
                SDL_GetMouseState(&fmx, &fmy);
                wx = static_cast<int>(fmx);
                wy = static_cast<int>(fmy);
            }
            if (!layout_.aiPanel.empty() && layout_.aiPanel.contains(wx, wy))
            {
                if (aiPanel_.handleEvent(ev, layout_.aiPanel))
                    return ShellAction::Consumed;
            }
            return ShellAction::None;
        }

        if (ev.type == SDL_EVENT_MOUSE_MOTION)
        {
            const int x = static_cast<int>(ev.motion.x);
            const int y = static_cast<int>(ev.motion.y);

            if (resizingAI_ && (ev.motion.state & SDL_BUTTON_LMASK))
            {
                aiPanelWidth_ = std::clamp(winW_ - x, 240, std::max(240, winW_ / 2));
                updateCursor(1);
                return ShellAction::LayoutChanged;
            }

            bool aiChanged = false;
            if (!layout_.aiPanel.empty() && (aiPanel_.isDraggingScrollbar() || layout_.aiPanel.contains(x, y)))
                aiChanged = aiPanel_.handleEvent(ev, layout_.aiPanel);
            else
                aiPanel_.clearHover();

            const int prevTop = hoverTopBtn_;
            const int prevActivity = hoverActivityBtn_;
            const bool prevTheme = hoverThemePill_;
            const bool prevDiag = hoverDiagPill_;
            const bool prevFileBtn = hoverFileMenuBtn_;

            hoverFileMenuBtn_ = fileMenuBtnRect_.contains(x, y);

            hoverTopBtn_ = -1;
            for (int i = 0; i < 4; ++i)
            {
                if (topToggleRects_[static_cast<size_t>(i)].contains(x, y))
                {
                    hoverTopBtn_ = i;
                    break;
                }
            }

            hoverActivityBtn_ = -1;
            for (int i = 0; i < 6; ++i)
            {
                if (activityRects_[static_cast<size_t>(i)].contains(x, y))
                {
                    hoverActivityBtn_ = i;
                    break;
                }
            }

            hoverThemePill_ = themePillRect_.contains(x, y);
            hoverDiagPill_ = diagPillRect_.contains(x, y);

            const bool onAiEdge = !layout_.aiPanel.empty() &&
                                  y >= layout_.aiPanel.y && y < layout_.aiPanel.y + layout_.aiPanel.h &&
                                  std::abs(x - layout_.aiPanel.x) <= 6;
            const bool onShellClickable = (hoverTopBtn_ != -1 || hoverActivityBtn_ != -1 || hoverThemePill_ || hoverDiagPill_ || hoverFileMenuBtn_);
            if (onAiEdge)
                updateCursor(1);
            else if (onShellClickable || (!layout_.aiPanel.empty() && aiPanel_.wantsPointerCursor(x, y)))
                updateCursor(3);
            else if (!layout_.aiPanel.empty() && aiPanel_.wantsIBeamCursor(x, y))
                updateCursor(2);
            else if (cursorMode_ != 0)
                updateCursor(0);

            if (aiChanged || hoverTopBtn_ != prevTop || hoverActivityBtn_ != prevActivity ||
                hoverThemePill_ != prevTheme || hoverDiagPill_ != prevDiag || hoverFileMenuBtn_ != prevFileBtn)
            {
                return ShellAction::Consumed;
            }
            return ShellAction::None;
        }

        if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT)
        {
            if (!layout_.aiPanel.empty() && aiPanel_.handleEvent(ev, layout_.aiPanel))
                return ShellAction::Consumed;
            if (resizingAI_)
            {
                resizingAI_ = false;
                updateCursor(0);
                return ShellAction::Consumed;
            }
            return ShellAction::None;
        }

        if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT)
        {
            const int x = static_cast<int>(ev.button.x);
            const int y = static_cast<int>(ev.button.y);

            // 1. AI Panel left-edge resize handle
            if (!layout_.aiPanel.empty() &&
                y >= layout_.aiPanel.y && y < layout_.aiPanel.y + layout_.aiPanel.h &&
                std::abs(x - layout_.aiPanel.x) <= 6)
            {
                resizingAI_ = true;
                updateCursor(1);
                return ShellAction::Consumed;
            }

            // 1b. Interactive AI Panel events
            if (!layout_.aiPanel.empty() && layout_.aiPanel.contains(x, y))
            {
                aiPanel_.handleEvent(ev, layout_.aiPanel);
                return ShellAction::Consumed;
            }
            aiPanel_.unfocus();

            // 2. Top-bar File menu button & layout toggles
            if (fileMenuBtnRect_.contains(x, y))
            {
                if (fileMenu_.isOpen())
                    fileMenu_.close();
                else
                    openFileDropdown();
                return ShellAction::Consumed;
            }
            if (topToggleRects_[0].contains(x, y))
                return ShellAction::ToggleSidebar;
            if (topToggleRects_[1].contains(x, y))
                return ShellAction::ToggleBottom;
            if (topToggleRects_[2].contains(x, y))
                return ShellAction::ToggleDashboard;
            if (topToggleRects_[3].contains(x, y))
            {
                toggleAI();
                return ShellAction::ToggleAI;
            }

            // 3. Activity Bar buttons
            if (activityRects_[0].contains(x, y))
                return ShellAction::ActivateExplorer;
            if (activityRects_[1].contains(x, y))
                return ShellAction::ActivateSearch;
            if (activityRects_[2].contains(x, y))
                return ShellAction::ActivateGit;
            if (activityRects_[3].contains(x, y))
                return ShellAction::ActivateDebug;
            if (activityRects_[4].contains(x, y))
                return ShellAction::ToggleDashboard;
            if (activityRects_[5].contains(x, y))
                return ShellAction::OpenSettings;

            // 4. Status bar theme & diagnostics pills
            if (themePillRect_.contains(x, y))
                return ShellAction::CycleTheme;
            if (diagPillRect_.contains(x, y))
                return ShellAction::OpenDiagnostics;

            // Consume clicks inside Activity Bar, AI Panel, or Status Bar so workspace doesn't react
            if (layout_.activityBar.contains(x, y) ||
                layout_.aiPanel.contains(x, y) ||
                layout_.statusBar.contains(x, y))
            {
                return ShellAction::Consumed;
            }
        }

        return ShellAction::None;
    }

    void IDEShell::render(UIRenderer &ui, const ShellState &state, const UITheme &theme)
    {
        if (!state.ideMode)
            return;

        cachedAutoSave_ = state.autoSaveEnabled;
        cachedRecentFiles_ = state.recentFiles;
        cachedRecentFolders_ = state.recentFolders;

        drawTopBarToggles(ui, state, theme);
        drawActivityBar(ui, state, theme);
        if (!layout_.aiPanel.empty())
            aiPanel_.render(ui, layout_.aiPanel, theme);
        drawStatusBar(ui, state, theme);
        int winH = layout_.statusBar.y + layout_.statusBar.h;
        fileMenu_.render(ui, {0, 0, winW_, winH}, theme);
    }

    void IDEShell::drawTopBarToggles(UIRenderer &ui, const ShellState &state, const UITheme &theme)
    {
        // Top-bar "File" menu button
        if (!fileMenuBtnRect_.empty())
        {
            bool active = fileMenu_.isOpen();
            bool hov = hoverFileMenuBtn_;
            if (active || hov)
            {
                Color bg = active ? theme.controls.itemSelected : theme.controls.buttonHover;
                Color border = active ? theme.text.accent.withAlpha(140) : theme.surfaces.borderSubtle;
                ui.fillRoundedRect(fileMenuBtnRect_, 5.0f, bg);
                ui.strokeRoundedRect(fileMenuBtnRect_, 5.0f, border, 1.0f);
            }
            Color fg = (active || hov) ? theme.text.primary : theme.text.secondary;
            int lw = ui.measureText("File", UIFontRole::UISmall).first;
            int lh = ui.lineHeight(UIFontRole::UISmall);
            ui.drawText(fileMenuBtnRect_.x + (fileMenuBtnRect_.w - lw) / 2,
                        fileMenuBtnRect_.y + (fileMenuBtnRect_.h - lh) / 2,
                        "File", UIFontRole::UISmall, fg);
        }
        const std::array<bool, 4> activeFlags = {
            state.sidebarVisible,
            state.bottomVisible,
            state.dashboardVisible,
            state.aiVisible};

        for (int i = 0; i < 4; ++i)
        {
            const PixelRect &r = topToggleRects_[static_cast<size_t>(i)];
            if (r.empty())
                continue;

            const bool hovered = (hoverTopBtn_ == i);
            const bool on = activeFlags[static_cast<size_t>(i)];

            PixelRect drawR = hovered ? PixelRect{r.x - 1, r.y - 1, r.w + 2, r.h + 2} : r;
            if (hovered)
            {
                Color gradTop = Color::lerp(theme.controls.itemActive, theme.text.accent, 0.25f);
                ui.fillRoundedRectGradient(drawR, 6.0f, gradTop, theme.controls.itemHover);
                ui.strokeRoundedRect(drawR, 6.0f, theme.surfaces.borderStrong, 1.0f);
            }

            // Mini pane frame icon (bumps up 1px on hover)
            const int bumpY = hovered ? -1 : 0;
            PixelRect box = {r.x + 5, r.y + 4 + bumpY, r.w - 10, r.h - 8};
            Color frameCol = (on || hovered) ? theme.text.primary : theme.text.muted;
            ui.strokeRoundedRect(box, 2.5f, frameCol, 1.0f);

            Color fillCol = (on || hovered) ? theme.text.accent : theme.text.muted;
            if (i == 0) // Left sidebar
                ui.fillRect({box.x + 2, box.y + 2, 4, box.h - 4}, fillCol);
            else if (i == 1) // Bottom panel
                ui.fillRect({box.x + 2, box.y + box.h - 6, box.w - 4, 4}, fillCol);
            else if (i == 2) // Inspector (inner right)
                ui.fillRect({box.x + box.w - 7, box.y + 2, 3, box.h - 4}, fillCol);
            else if (i == 3) // AI Assistant (far right)
                ui.fillRect({box.x + box.w - 5, box.y + 2, 3, box.h - 4}, fillCol);
        }
    }

    void IDEShell::drawActivityBar(UIRenderer &ui, const ShellState &state, const UITheme &theme)
    {
        const PixelRect &ab = layout_.activityBar;
        if (ab.empty())
            return;

        ui.fillSurface(ab, theme.surfaces.activityBarBg);
        ui.drawHairlineV(ab.x + ab.w - 1, ab.y, ab.h, theme.surfaces.borderSubtle);

        static constexpr std::array<const char *, 6> kLabels = {"E", "S", "G", "D", "I", "T"};
        const std::array<bool, 6> isActive = {
            state.sidebarVisible && state.activeActivity == 0,
            state.activeActivity == 1,
            state.sidebarVisible && state.activeActivity == 2,
            state.activeActivity == 3,
            state.dashboardVisible,
            state.settingsOpen};

        for (int i = 0; i < 6; ++i)
        {
            const PixelRect &r = activityRects_[static_cast<size_t>(i)];
            const bool active = isActive[static_cast<size_t>(i)];
            const bool hovered = (hoverActivityBtn_ == i);

            if (active)
            {
                Color actTop = Color::lerp(theme.surfaces.activityBarBg, theme.text.accent, 0.18f).withAlpha(215);
                Color actBot = Color::lerp(theme.surfaces.activityBarBg, theme.text.accent, 0.07f).withAlpha(190);
                ui.fillRoundedRectGradient(r, 6.0f, actTop, actBot);
                ui.fillRect({ab.x, r.y + 7, 2, r.h - 14}, theme.text.accent);
            }
            else if (hovered)
            {
                ui.fillRoundedRect(r, 8.0f, theme.controls.itemHover);
            }

            Color iconCol = active ? theme.text.primary : (hovered ? theme.text.secondary : theme.text.muted);

            // Minimal geometric glyphs for each activity bar item
            int cx = r.x + r.w / 2;
            int cy = r.y + r.h / 2;
            if (i == 0) // Explorer (files)
            {
                ui.strokeRoundedRect({cx - 7, cy - 8, 11, 14}, 2.0f, iconCol, 1.2f);
                ui.drawHairlineH(cx - 4, cy - 3, 5, iconCol);
                ui.drawHairlineH(cx - 4, cy + 1, 5, iconCol);
            }
            else if (i == 1) // Search (smooth lens + diagonal handle)
            {
                ui.fillCircle(static_cast<float>(cx - 2), static_cast<float>(cy - 2), 6.5f, iconCol);
                ui.fillCircle(static_cast<float>(cx - 2), static_cast<float>(cy - 2), 4.7f,
                              active ? Color::lerp(theme.surfaces.activityBarBg, theme.text.accent, 0.12f)
                                     : theme.surfaces.activityBarBg);
                ui.drawLineThick(static_cast<float>(cx + 2), static_cast<float>(cy + 2),
                                 static_cast<float>(cx + 7), static_cast<float>(cy + 7), 1.6f, iconCol);
            }
            else if (i == 2) // Git (branch nodes)
            {
                ui.fillCircle(static_cast<float>(cx - 4), static_cast<float>(cy - 5), 2.4f, iconCol);
                ui.fillCircle(static_cast<float>(cx - 4), static_cast<float>(cy + 6), 2.4f, iconCol);
                ui.fillCircle(static_cast<float>(cx + 5), static_cast<float>(cy - 1), 2.4f, iconCol);
                ui.drawLineThick(static_cast<float>(cx - 4), static_cast<float>(cy - 3),
                                 static_cast<float>(cx - 4), static_cast<float>(cy + 4), 1.4f, iconCol);
                ui.drawLineThick(static_cast<float>(cx - 3), static_cast<float>(cy + 1),
                                 static_cast<float>(cx + 4), static_cast<float>(cy - 1), 1.4f, iconCol);
            }
            else if (i == 3) // Run (crisp SDF play triangle inside rounded frame)
            {
                Color runCol = hovered ? theme.status.success : iconCol;
                ui.strokeRoundedRect({cx - 7, cy - 7, 14, 14}, 3.5f, runCol, 1.2f);
                ui.drawPlayIcon({cx - 5, cy - 5, 10, 10}, runCol);
            }
            else if (i == 4) // Inspector
            {
                ui.strokeRoundedRect({cx - 7, cy - 7, 14, 14}, 2.5f, iconCol, 1.2f);
                ui.drawHairlineH(cx - 4, cy - 3, 8, iconCol);
                ui.drawHairlineH(cx - 4, cy + 1, 6, iconCol);
                ui.drawHairlineH(cx - 4, cy + 5, 4, iconCol);
            }
            else // Settings (crisp vector gear)
            {
                Color bgFill = active ? Color::lerp(theme.surfaces.activityBarBg, theme.text.accent, 0.12f)
                                      : theme.surfaces.activityBarBg;
                for (int t = 0; t < 8; ++t)
                {
                    float ang = static_cast<float>(t) * 0.78539816f;
                    float x1 = static_cast<float>(cx) + std::cos(ang) * 4.5f;
                    float y1 = static_cast<float>(cy) + std::sin(ang) * 4.5f;
                    float x2 = static_cast<float>(cx) + std::cos(ang) * 7.8f;
                    float y2 = static_cast<float>(cy) + std::sin(ang) * 7.8f;
                    ui.drawLineThick(x1, y1, x2, y2, 2.0f, iconCol);
                }
                ui.fillCircle(static_cast<float>(cx), static_cast<float>(cy), 5.6f, iconCol);
                ui.fillCircle(static_cast<float>(cx), static_cast<float>(cy), 3.4f, bgFill);
                ui.fillCircle(static_cast<float>(cx), static_cast<float>(cy), 1.6f, iconCol);
            }
            (void)kLabels;
        }
    }

    void IDEShell::drawAIPanelStub(UIRenderer &ui, const UITheme &theme)
    {
        const PixelRect &ap = layout_.aiPanel;
        ui.pushClip(ap);

        ui.fillSurface(ap, theme.ai.bg);
        ui.drawHairlineV(ap.x, ap.y, ap.h, theme.surfaces.borderSubtle);

        // Header
        const int hdrH = theme.metrics.panelHeaderHeight;
        ui.drawText(ap.x + theme.metrics.panelPadding, ap.y + (hdrH - ui.lineHeight(UIFontRole::UISmall)) / 2,
                    "AI ASSISTANT", UIFontRole::UISmall, theme.text.secondary);
        ui.drawHairlineH(ap.x, ap.y + hdrH - 1, ap.w, theme.surfaces.borderSubtle);

        // Welcome assistant message preview (sleek frosted ring + thin geometric sparkle)
        const int pad = theme.metrics.panelPadding;
        int msgY = ap.y + hdrH + pad;
        const float avCx = static_cast<float>(ap.x + pad + 11);
        const float avCy = static_cast<float>(msgY + 11);
        ui.fillCircle(avCx, avCy, 11.0f, theme.controls.itemHover);
        ui.strokeRoundedRect({static_cast<int>(avCx) - 11, static_cast<int>(avCy) - 11, 22, 22}, 11.0f,
                             theme.surfaces.borderStrong, 1.0f);
        ui.drawLineThick(avCx, avCy - 5.5f, avCx + 3.8f, avCy, 1.15f, theme.text.accent);
        ui.drawLineThick(avCx + 3.8f, avCy, avCx, avCy + 5.5f, 1.15f, theme.text.accent);
        ui.drawLineThick(avCx, avCy + 5.5f, avCx - 3.8f, avCy, 1.15f, theme.text.accent);
        ui.drawLineThick(avCx - 3.8f, avCy, avCx, avCy - 5.5f, 1.15f, theme.text.accent);

        const int textX = ap.x + pad + 32;
        const int textW = std::max(40, ap.w - pad * 2 - 32);
        const int lh = ui.lineHeight(UIFontRole::UIRegular);
        ui.drawText(textX, msgY + 2, "Ready for Xell workspace",
                    UIFontRole::UIRegular, theme.ai.assistantText, textW);
        ui.drawText(textX, msgY + 2 + lh + 2, "context & code help.",
                    UIFontRole::UIRegular, theme.text.secondary, textW);

        // Bottom composer dock preview
        const int compH = 60;
        PixelRect comp{ap.x + pad, ap.y + ap.h - compH - pad, ap.w - pad * 2, compH};
        ui.fillRoundedRect(comp, static_cast<float>(theme.metrics.inputRadius), theme.ai.composerBg);
        ui.strokeRoundedRect(comp, static_cast<float>(theme.metrics.inputRadius), theme.ai.composerBorder, 1.0f);
        ui.drawText(comp.x + 12, comp.y + 11, "Type a prompt...",
                    UIFontRole::UIRegular, theme.ai.placeholderText, comp.w - 48);

        PixelRect sendBtn{comp.x + comp.w - 32, comp.y + comp.h - 32, 24, 24};
        ui.fillRoundedRect(sendBtn, 7.0f, theme.ai.sendButtonBg);
        ui.strokeRoundedRect(sendBtn, 7.0f, theme.surfaces.borderSubtle, 1.0f);
        // Vector paper-plane / send arrow
        const float sx = static_cast<float>(sendBtn.x + sendBtn.w * 0.5f);
        const float sy = static_cast<float>(sendBtn.y + sendBtn.h * 0.5f);
        ui.fillTriangle({sx - 5.0f, sy - 4.5f}, {sx + 5.5f, sy}, {sx - 2.0f, sy}, theme.ai.sendIcon);
        ui.fillTriangle({sx - 5.0f, sy + 4.5f}, {sx + 5.5f, sy}, {sx - 2.0f, sy}, theme.ai.sendIcon);

        ui.popClip();
    }

    void IDEShell::drawStatusBar(UIRenderer &ui, const ShellState &state, const UITheme &theme)
    {
        const PixelRect &sb = layout_.statusBar;
        if (sb.empty())
            return;

        ui.pushClip(sb);
        ui.fillSurface(sb, theme.surfaces.statusBarBg);
        ui.drawHairlineH(sb.x, sb.y, sb.w, theme.surfaces.borderSubtle);

        const int textH = ui.lineHeight(UIFontRole::UISmall);
        const int ty = sb.y + (sb.h - textH) / 2;
        const float cy = static_cast<float>(sb.y) + static_cast<float>(sb.h) * 0.5f;

        // Left: Vector Git branch icon + branch name + Vector Error/Warning icons
        int lx = sb.x + 12;
        Color branchCol = theme.text.secondary;
        ui.fillCircle(static_cast<float>(lx + 3), cy - 3.5f, 1.8f, branchCol);
        ui.fillCircle(static_cast<float>(lx + 3), cy + 3.5f, 1.8f, branchCol);
        ui.fillCircle(static_cast<float>(lx + 8), cy - 1.0f, 1.8f, branchCol);
        ui.drawLineThick(static_cast<float>(lx + 3), cy - 2.0f, static_cast<float>(lx + 3), cy + 2.0f, 1.2f, branchCol);
        ui.drawLineThick(static_cast<float>(lx + 3), cy + 1.5f, static_cast<float>(lx + 8), cy - 0.5f, 1.2f, branchCol);
        lx += 15;

        std::string branch = state.status.gitBranch.empty() ? "main" : state.status.gitBranch;
        ui.drawText(lx, ty, branch, UIFontRole::UISmall, theme.text.primary);
        lx += ui.measureText(branch, UIFontRole::UISmall).first + 16;

        std::string errStr = std::to_string(state.status.errors);
        std::string warnStr = std::to_string(state.status.warnings);
        int errTextW = ui.measureText(errStr, UIFontRole::UISmall).first;
        int warnTextW = ui.measureText(warnStr, UIFontRole::UISmall).first;
        int diagContentW = 13 + errTextW + 12 + 13 + warnTextW;

        diagPillRect_ = {lx - 6, sb.y + 3, diagContentW + 12, std::max(16, sb.h - 6)};
        if (hoverDiagPill_)
        {
            Color gradTop = Color::lerp(theme.controls.itemActive, theme.text.accent, 0.22f);
            ui.fillRoundedRectGradient(diagPillRect_, 5.0f, gradTop, theme.controls.itemHover);
            ui.strokeRoundedRect(diagPillRect_, 5.0f, theme.surfaces.borderStrong, 1.0f);
        }

        // Error circle icon + count
        Color errCol = state.status.errors > 0
                           ? theme.status.error
                           : (hoverDiagPill_ ? theme.text.primary : theme.text.secondary);
        ui.fillCircle(static_cast<float>(lx + 5), cy, 4.5f, errCol);
        ui.drawLineThick(static_cast<float>(lx + 3.2f), cy - 1.8f, static_cast<float>(lx + 6.8f), cy + 1.8f, 1.1f, theme.surfaces.statusBarBg);
        ui.drawLineThick(static_cast<float>(lx + 6.8f), cy - 1.8f, static_cast<float>(lx + 3.2f), cy + 1.8f, 1.1f, theme.surfaces.statusBarBg);
        lx += 13;
        ui.drawText(lx, ty, errStr, UIFontRole::UISmall, errCol);
        lx += errTextW + 12;

        // Warning triangle icon + count
        Color warnCol = state.status.warnings > 0
                            ? theme.status.warning
                            : (hoverDiagPill_ ? theme.text.primary : theme.text.secondary);
        ui.fillTriangle(
            {static_cast<float>(lx + 5), cy - 4.5f},
            {static_cast<float>(lx + 0.5f), cy + 4.0f},
            {static_cast<float>(lx + 9.5f), cy + 4.0f},
            warnCol);
        lx += 13;
        ui.drawText(lx, ty, warnStr, UIFontRole::UISmall, warnCol);

        // Right: Theme pill + Language + Encoding + Spaces + Ln/Col
        int rx = sb.x + sb.w - 10;

        std::string themeLabel = theme.displayName;
        int themeW = ui.measureText(themeLabel, UIFontRole::UISmall).first + 14;
        rx -= themeW;
        themePillRect_ = {rx, sb.y + 3, themeW, std::max(16, sb.h - 6)};
        ui.fillRoundedRect(themePillRect_, 5.0f, hoverThemePill_ ? theme.controls.itemActive : theme.controls.itemHover);
        ui.drawText(rx + 7, ty, themeLabel, UIFontRole::UISmall, theme.text.accent);
        rx -= 12;

        std::vector<std::string> rightItems = {
            state.status.language.empty() ? "Xell" : state.status.language,
            "LF",
            "UTF-8",
            "Spaces: " + std::to_string(state.status.tabSize),
            "Ln " + std::to_string(state.status.line) + ", Col " + std::to_string(state.status.col)};

        for (const auto &item : rightItems)
        {
            int w = ui.measureText(item, UIFontRole::UISmall).first;
            rx -= w;
            if (rx <= lx + 20)
                break;
            ui.drawText(rx, ty, item, UIFontRole::UISmall, theme.text.secondary);
            rx -= 14;
        }

        ui.popClip();
    }

} // namespace xterm
