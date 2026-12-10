#pragma once

// =============================================================================
// ide_shell.hpp — 5-Zone Pixel IDE Shell (Top toggles, Activity Bar, AI, Status)
// =============================================================================

#include <array>
#include <string>
#include <vector>
#include <SDL3/SDL.h>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"
#include "ai_panel.hpp"
#include "layout_manager.hpp"
#include "pixel_popup_menu.hpp"

namespace xterm
{

    struct ShellLayout
    {
        PixelRect topBar{};
        PixelRect activityBar{};
        PixelRect workspace{};
        PixelRect aiPanel{};
        PixelRect statusBar{};
    };

    struct ShellState
    {
        bool ideMode = false;
        bool sidebarVisible = true;
        bool bottomVisible = true;
        bool dashboardVisible = true;
        bool aiVisible = true;
        bool settingsOpen = false;
        int activeActivity = 0; // 0=Explorer, 1=Search, 2=Git, 3=Debug, 4=Inspector
        LayoutManager::ShellStatusInfo status{};
        bool autoSaveEnabled = true;
        std::vector<std::string> recentFiles;
        std::vector<std::string> recentFolders;
    };

    enum class ShellAction
    {
        None,
        Consumed,
        ToggleSidebar,
        ToggleBottom,
        ToggleDashboard,
        ToggleAI,
        ActivateExplorer,
        ActivateSearch,
        ActivateGit,
        ActivateDebug,
        OpenDiagnostics,
        OpenSettings,
        CycleTheme,
        LayoutChanged,
        FileCommand
    };

    class IDEShell
    {
    public:
        ~IDEShell();
        void shutdown();
        void computeLayout(int winW, int winH, bool ideMode, const UITheme &theme);

        const ShellLayout &layout() const { return layout_; }
        const std::array<PixelRect, 6> &activityRects() const { return activityRects_; }
        std::vector<PixelRect> getTopBarInteractiveRects() const;

        bool aiVisible() const { return showAI_; }
        void toggleAI() { showAI_ = !showAI_; }
        void setAIVisible(bool v) { showAI_ = v; }
        AIPanel &aiPanel() { return aiPanel_; }
        bool isFileMenuOpen() const { return fileMenu_.isOpen(); }
        std::string takeFileCommand()
        {
            std::string cmd = std::move(pendingFileCmd_);
            pendingFileCmd_.clear();
            return cmd;
        }

        ShellAction handleEvent(const SDL_Event &ev, bool ideMode);
        void render(UIRenderer &ui, const ShellState &state, const UITheme &theme);

    private:
        ShellLayout layout_{};
        bool showAI_ = true;
        int aiPanelWidth_ = 300;
        bool resizingAI_ = false;

        int winW_ = 1100;
        int hoverTopBtn_ = -1;      // 0..3
        int hoverActivityBtn_ = -1; // 0..4, 5=theme
        bool hoverThemePill_ = false;
        bool hoverDiagPill_ = false;
        bool hoverFileMenuBtn_ = false;

        PixelRect fileMenuBtnRect_{};
        PixelPopupMenu fileMenu_{};
        std::string pendingFileCmd_;
        bool cachedAutoSave_ = true;
        std::vector<std::string> cachedRecentFiles_;
        std::vector<std::string> cachedRecentFolders_;
        std::array<PixelRect, 4> topToggleRects_{};
        std::array<PixelRect, 6> activityRects_{};
        PixelRect themePillRect_{};
        PixelRect diagPillRect_{};
        PixelRect aiComposerRect_{};
        AIPanel aiPanel_{};
        SDL_Cursor *sizeWECursor_ = nullptr;
        SDL_Cursor *ibeamCursor_ = nullptr;
        SDL_Cursor *arrowCursor_ = nullptr;
        SDL_Cursor *pointerCursor_ = nullptr;
        int cursorMode_ = 0; // 0=arrow, 1=sizeWE, 2=ibeam, 3=pointer

        void updateCursor(int mode);
        void openFileDropdown();

        void updateHitRects(bool ideMode, const UITheme &theme);
        void drawTopBarToggles(UIRenderer &ui, const ShellState &state, const UITheme &theme);
        void drawActivityBar(UIRenderer &ui, const ShellState &state, const UITheme &theme);
        void drawAIPanelStub(UIRenderer &ui, const UITheme &theme);
        void drawStatusBar(UIRenderer &ui, const ShellState &state, const UITheme &theme);
    };

} // namespace xterm
