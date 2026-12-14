#pragma once

// =============================================================================
// layout_manager.hpp — Layout orchestrator for the Xell Terminal IDE
// =============================================================================
// Manages the IDE layout: sidebar (file tree), editor area, bottom panel.
// Handles resize, focus routing, and rendering composition.
//
// Layout:
// ┌──────────────────────────────────────────────────────────────┐
// │ Tab Bar (editor tabs)                                        │
// ├─────────────┬────────────────────────────────────────────────┤
// │  Sidebar    │  Editor Area                                   │
// │  (file tree)│                                                │
// │             │                                                │
// │             │                                                │
// │             ├────────────────────────────────────────────────┤
// │             │  Bottom Panel (REPL / Terminal / Output)       │
// │             │                                                │
// ├─────────────┴────────────────────────────────────────────────┤
// │ Status Bar                                                   │
// └──────────────────────────────────────────────────────────────┘
// =============================================================================

#include <string>
#include "extension_overlay.hpp"
#include <vector>
#include <memory>
#include <fstream>
#include <unordered_map>
#include <chrono>
#include "../settings/keymap_manager.hpp"
#include <future>
#include <mutex>
#include <regex>
#include <SDL3/SDL.h>
#include "pixel_popup_menu.hpp"
#include "../terminal/types.hpp"
#include "../editor/editor_view.hpp"
#include "../editor/editor_widget.hpp"
#include "../theme/theme.hpp"
#include "../theme/theme_loader.hpp"
#include "../renderer/ui_renderer.hpp"
#include "panel.hpp"
#include "file_tree.hpp"
#include "repl_panel.hpp"
#include "git_panel.hpp"
#include "git_diff_engine.hpp"
#include "visual_effects.hpp"
#include "config_manager.hpp"
#include "autocomplete.hpp"
#include "dashboard_panel.hpp"
#include "debug_client.hpp"
#include "../lang/language_registry.hpp"
#include "../lang/formatter.hpp"
#include "../lang/treesitter_engine.hpp"
#include "../lang/lsp_client.hpp"
#include "../lang/dap_client.hpp"
#include "../lang/tool_manager.hpp"
#include "../settings/settings_paths.hpp"
#include "../settings/workspace_config.hpp"
#include "task_picker_modal.hpp"

namespace xterm
{

    // ─── Focus regions ───────────────────────────────────────────────────

    enum class FocusRegion
    {
        Sidebar,
        Editor,
        BottomPanel,
        Dashboard,
    };

    enum class SidebarView
    {
        Explorer,
        Git,
    };

    enum class DropZone
    {
        NONE,
        CENTER,
        LEFT,
        RIGHT,
        TOP,
        BOTTOM,
        TAB_BAR,
    };

    struct DragState
    {
        bool active = false;
        bool dragging = false;
        bool fromFileTree = false;
        int sourcePane = -1;
        int sourceTab = -1;
        std::string filePath;
        std::string label;
        int startRow = 0;
        int startCol = 0;
        int startPxX = 0;
        int startPxY = 0;
        int currentPxX = 0;
        int currentPxY = 0;
        int insertIdx = -1;
        int targetPane = -1;
        DropZone dropZone = DropZone::NONE;
    };

    // ─── Layout Manager ──────────────────────────────────────────────────

    class LayoutManager
    {
    public:
        struct EditorPane
        {
            std::unique_ptr<EditorWidget> widget;
            Rect rect = {0, 0, 0, 0};
        };

        LayoutManager(const ThemeData &theme)
            : theme_(theme),
              fileTree_(theme),
              replPanel_(theme),
              dashboardPanel_(theme),
              gitPanel_(theme),
              acPopup_(theme)
        {
            panes_.push_back(EditorPane{std::make_unique<EditorWidget>(theme), {0, 0, 0, 0}});
            splitGrid_ = {{0}};
            activePane_ = 0;
            panes_[0].widget->setFocusedPane(true);

            // Wire file tree to open files in editor
            fileTree_.setOnOpenFile([this](const std::string &path)
                                    { activeEditor().openFile(path);
                                      setFocus(FocusRegion::Editor);
                                      syncActivePaneContext(); });
            fileTree_.setOnOpenFileAtLine([this](const std::string &path, int line)
                                          { activeEditor().openFile(path);
                                            if (line > 0)
                                                activeEditor().goToLine(line - 1);
                                            setFocus(FocusRegion::Editor);
                                            syncActivePaneContext(); });

            // Wire git engine to git panel
            gitPanel_.setEngine(&gitEngine_);
            gitPanel_.setOnOpenDiff([this](const std::string &relPath)
                                    { openSideBySideGitDiff(relPath); });

            // Wire dashboard panel to jump to line in editor
            dashboardPanel_.setOnJumpToLine([this](int line)
                                            { activeEditor().goToLine(line - 1); // symbols are 1-based, goToLine is 0-based
                                              setFocus(FocusRegion::Editor); });

            // Wire dashboard panel to open imported file at a specific line
            dashboardPanel_.setOnOpenFileAtLine([this](const std::string &filePath, int line)
                                                { activeEditor().openFile(filePath);
                                                  activeEditor().goToLine(line > 0 ? line - 1 : 0);
                                                  setFocus(FocusRegion::Editor);
                                                  syncActivePaneContext(); });

            // Wire variables tab click to jump to variable definition
            replPanel_.setOnJumpToLine([this](int line)
                                       { activeEditor().goToLine(line - 1); // lines from symbols are 1-based
                                         setFocus(FocusRegion::Editor); });

            // Wire variables/objects tab to open cross-file symbols
            replPanel_.setOnOpenFileAtLine([this](const std::string &filePath, int line)
                                           { activeEditor().openFile(filePath);
                                             activeEditor().goToLine(line > 0 ? line - 1 : 0);
                                             setFocus(FocusRegion::Editor);
                                             syncActivePaneContext(); });

            // Wire lifecycle provider: lazy lookup from trace cache
            replPanel_.setLifecycleProvider([this](const std::string &varName)
                                                -> std::vector<std::string>
                                            { return lifecycleLookup(varName); });

            // Wire active-process guard for killing terminal sessions
            replPanel_.setOnRequestConfirmKill([this](int sessionId, std::string procName)
                                               {
                                                   std::string msg = procName.empty()
                                                                         ? "A process is running in this terminal. Kill anyway?"
                                                                         : ("Process '" + procName + "' is running in this terminal. Kill anyway?");
                                                   confirmModal_.open("Kill Terminal", msg, "Kill", true,
                                                                      [this, sessionId]()
                                                                      {
                                                                          replPanel_.forceKillTerminal(sessionId);
                                                                      });
                                               });

            // Wire dashboard lifecycle provider too
            dashboardPanel_.setLifecycleProvider([this](const std::string &varName)
                                                     -> std::vector<std::string>
                                                 { return lifecycleLookup(varName); });
            // Load config (applies defaults if no file exists)
            configManager_.load();
            configManager_.applyToEffects(effects_);
            autoSaveEnabled_ = configManager_.config().autoSave;

            // Load autocomplete data (language_data.json + snippets)
            {
                std::string langPath = resolveAssetPath("language_data.json");
                std::string snipPath = resolveAssetPath("xell_snippets.json");
                std::cerr << "[autocomplete] language_data: " << langPath << "\n";
                std::cerr << "[autocomplete] snippets:      " << snipPath << "\n";
                if (!acDB_.loadFromJSON(langPath))
                {
                    acDB_.loadFromXellBinary(findXellBinary());
                }
                snippetEngine_.loadSnippets(snipPath);
                acDB_.loadSnippets(snippetEngine_);
                std::cerr << "[autocomplete] loaded " << snippetEngine_.snippets().size()
                          << " snippets\n";
            }

            // Load Language Registry (bundled + user overrides)
            {
                std::string regPath = resolveAssetPath("languages.json");
                if (langRegistry_.loadFromFile(regPath))
                    std::cerr << "[lang] loaded registry: " << regPath
                              << " (" << langRegistry_.allLanguages().size() << " languages)\n";
                std::string userReg = settings_paths::getUserConfigDir() + "/languages.json";
                if (std::filesystem::exists(userReg))
                    langRegistry_.loadFromFile(userReg);

                tsLoader_.addSearchPath(resolveAssetPath("tree-sitter"));
                tsLoader_.addSearchPath(settings_paths::getUserConfigDir() + "/tree-sitter");
                toolManager_.init(settings_paths::getUserConfigDir());
            }

            // Wire LSP diagnostics handler
            lspManager_.setDiagnosticsHandler(
                [this](const std::string &uri, const std::vector<LspDiagnostic> &diags)
                {
                    std::string path = LspClient::fileUriToPath(uri);
                    const TextBuffer *buf = activeEditor().activeBuffer();
                    if (!buf || buf->filePath() != path)
                        return;

                    std::unordered_map<int, int> lineSev;
                    std::vector<std::string> diagLines;
                    for (const auto &d : diags)
                    {
                        int sev = (d.severity <= 1) ? 0 : 1;
                        auto it = lineSev.find(d.range.start.line);
                        if (it == lineSev.end() || sev < it->second)
                            lineSev[d.range.start.line] = sev;

                        std::string prefix = (sev == 0) ? "error" : "warning";
                        diagLines.push_back(prefix + " line " + std::to_string(d.range.start.line + 1) +
                                            ": " + d.message);
                    }
                    if (EditorView *view = activeEditor().activeViewMut())
                        view->setDiagnostics(lineSev);
                    replPanel_.setDiagnosticLines(diagLines);
                });
        }

        ~LayoutManager()
        {
            endDebugSession();
            lspManager_.shutdownAll();
        }

        // ── Initialization ──────────────────────────────────────────

        void setProjectRoot(const std::string &path)
        {
            if (!path.empty())
            {
                std::error_code ec;
                std::filesystem::current_path(path, ec);
            }
            // Close unmodified tabs from previous workspace so stale symbols don't linger
            for (int i = static_cast<int>(panes_.size()) - 1; i >= 0; --i)
            {
                if (panes_[i].widget)
                {
                    panes_[i].widget->closeUnmodifiedTabs();
                    if (panes_[i].widget->tabCount() == 0 && panes_.size() > 1)
                        collapseEmptyPane(i);
                }
            }
            findReplaceActive_ = false;
            compareTargetPath_.clear();
            diffSessionActive_ = false;

            fileTree_.setRoot(path);
            gitEngine_.setWorkDir(path);
            gitPanel_.refreshAsync();
            if (!path.empty())
                replPanel_.resetTerminalsForDirectory(path);
            syncActivePaneContext();

            if (!path.empty())
            {
                workspaceConfig_.loadWorkspace(path);
                if (TextBuffer *buf = activeEditor().activeBufferMut())
                    buf->setTabSize(workspaceConfig_.tabSize(buf->tabSize()));
                configManager_.addRecentFolder(path);
                configManager_.save();
                activeEditor().setStatusMessage("Opened folder: " + std::filesystem::path(path).filename().string());
            }
        }

        void setWindow(SDL_Window *win) { window_ = win; }
        void setOnAddFileToChat(std::function<void(const std::string &)> cb) { onAddFileToChat_ = std::move(cb); }
        bool autoSaveEnabled() const { return autoSaveEnabled_; }
        const std::vector<std::string> &recentFiles() const { return configManager_.config().recentFiles; }
        const std::vector<std::string> &recentFolders() const { return configManager_.config().recentFolders; }
        bool consumePendingQuit()
        {
            if (!pendingQuit_)
                return false;
            pendingQuit_ = false;
            return true;
        }

        // ── Window resize ───────────────────────────────────────────

        void resize(int cols, int rows)
        {
            totalCols_ = cols;
            totalRows_ = rows;
            recalcLayout();
        }

        // ── Cell size (for pixel→cell conversion of mouse events) ───

        void setCellSize(int w, int h)
        {
            cellW_ = w;
            cellH_ = h;
        }

        void setWorkspaceOrigin(int x, int y)
        {
            workspaceOriginX_ = x;
            workspaceOriginY_ = y;
        }

        void shutdownCursors()
        {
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
            if (grabCursor_)
            {
                SDL_DestroyCursor(grabCursor_);
                grabCursor_ = nullptr;
            }
            if (handCursor_)
            {
                SDL_DestroyCursor(handCursor_);
                handCursor_ = nullptr;
            }
            if (resizeEWCursor_)
            {
                SDL_DestroyCursor(resizeEWCursor_);
                resizeEWCursor_ = nullptr;
            }
            if (resizeNSCursor_)
            {
                SDL_DestroyCursor(resizeNSCursor_);
                resizeNSCursor_ = nullptr;
            }
            cursorShape_ = CursorShape::Arrow;
        }

        int cellW() const { return cellW_; }
        int cellH() const { return cellH_; }

        // ── Tick (called each frame for timers) ─────────────────────

        bool tick()
        {
            bool changed = false;

            // Terminal tabs: titles, exit banners, clipboard, new output.
            if (replPanel_.pumpTerminalEvents())
                changed = true;

            // Poll async lint worker first so hasErrors_ and diagnostics are fresh.
            if (pollLintWorker())
                changed = true;

            // Poll active LSP servers
            if (lspManager_.pollAll() > 0)
                changed = true;

            // Poll background tool installer
            {
                ToolInstallResult instRes;
                if (toolManager_.poll(instRes))
                {
                    changed = true;
                    if (!instRes.outputLog.empty())
                        replPanel_.appendOutputLine(instRes.outputLog,
                                                    instRes.success ? REPLLine::INFO : REPLLine::ERROR);
                    if (instRes.success)
                    {
                        activeEditor().setStatusMessage("✓ Installed " + instRes.languageName + " tools (" + instRes.toolName + ")");
                        attachLanguageSystemsForActiveTab();
                    }
                    else
                    {
                        activeEditor().setStatusMessage("✗ Install failed: " + instRes.errorMessage);
                    }
                }
            }

            // Debounced (150ms) LSP didChange sync & Tree-sitter fold sync for active buffer
            if (const TextBuffer *buf = activeEditor().activeBuffer())
            {
                const std::string &path = buf->filePath();
                const uint64_t curVer = buf->version();
                if (path == extObservedPath_ && curVer != extObservedVer_)
                {
                    extObservedVer_ = curVer;
                    auto [cx, cy] = activeCaretPixel();
                    emitExtensionEvent({IdeExtensionEvent::Type::TextEdited, cx, cy, true});
                }
                else if (path != extObservedPath_)
                {
                    extObservedPath_ = path;
                    extObservedVer_ = curVer;
                }
                if (!path.empty())
                {
                    uint64_t ver = buf->version();
                    auto obsIt = lspObservedVersion_.find(path);
                    if (obsIt == lspObservedVersion_.end() || obsIt->second != ver)
                    {
                        lspObservedVersion_[path] = ver;
                        lspPendingEditTime_[path] = Clock::now();
                        if (const EditorView *view = activeEditor().activeView())
                        {
                            if (const TsDocument *tsDoc = view->treeSitterDoc(); tsDoc && tsDoc->isAttached())
                                effects_.codeFolding.setRegionsFromRanges(*buf, tsDoc->queryFoldRanges());
                        }
                    }

                    const LanguageConfig *lang = langRegistry_.detectByPath(path);
                    if (lang && !lang->lsp.command.empty())
                    {
                        auto syncedIt = lspLastSyncedVersion_.find(path);
                        auto timeIt = lspPendingEditTime_.find(path);
                        if (syncedIt != lspLastSyncedVersion_.end() && syncedIt->second != ver &&
                            timeIt != lspPendingEditTime_.end() &&
                            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - timeIt->second).count() >= 150)
                        {
                            if (LspClient *client = lspManager_.findClientForFile(*lang, path, fileTree_.rootPath()))
                            {
                                int docVer = ++lspDocVersions_[path];
                                client->didChange(LspClient::pathToFileUri(path), docVer, buf->snapshot());
                                requestLspInlayHints(client, path, buf);
                            }
                            syncedIt->second = ver;
                        }
                    }
                }
            }

            // Poll async code formatter
            {
                FormatResult fmtRes;
                if (formatter_.poll(fmtRes))
                {
                    changed = true;
                    if (fmtRes.success)
                    {
                        TextBuffer *buf = activeEditor().activeBufferMut();
                        if (buf && buf->filePath() == fmtRes.filePath && buf->getText() != fmtRes.formattedText)
                        {
                            int lastRow = std::max(0, buf->lineCount() - 1);
                            buf->replaceRange({0, 0}, {lastRow, buf->lineLength(lastRow)}, fmtRes.formattedText);
                            activeEditor().setStatusMessage("Formatted " + std::filesystem::path(fmtRes.filePath).filename().string());
                        }
                    }
                    else if (!fmtRes.errorMessage.empty())
                    {
                        activeEditor().setStatusMessage("Format failed: " + fmtRes.errorMessage);
                    }
                }
            }

            auto now = Clock::now();
            float dt = 0.016f;
            if (hasAnimTime_)
            {
                dt = std::chrono::duration<float>(now - lastAnimTime_).count();
                dt = std::clamp(dt, 0.001f, 0.05f);
            }
            lastAnimTime_ = now;
            hasAnimTime_ = true;

            for (auto &pane : panes_)
            {
                if (pane.widget && pane.widget->tickAnimations(dt))
                    changed = true;
            }
            if (replPanel_.tickSmoothScroll(dt))
                changed = true;
            if (fileTree_.tickSmoothScroll(dt))
                changed = true;
            if (gitPanel_.tickSmoothScroll(dt))
                changed = true;
            if (dashboardPanel_.tickSmoothScroll(dt))
                changed = true;

            // Live synchronized side-by-side Git diff
            if (diffSessionActive_)
            {
                if (diffLeftPane_ >= 0 && diffLeftPane_ < (int)panes_.size() &&
                    diffRightPane_ >= 0 && diffRightPane_ < (int)panes_.size() &&
                    panes_[diffLeftPane_].widget && panes_[diffRightPane_].widget)
                {
                    auto *lView = panes_[diffLeftPane_].widget->currentView();
                    auto *rView = panes_[diffRightPane_].widget->currentView();
                    auto *rBuf = panes_[diffRightPane_].widget->activeBuffer();
                    if (lView && rView && rBuf)
                    {
                        int lScr = lView->scrollTopLine();
                        int rScr = rView->scrollTopLine();
                        if (rScr != diffLastRightScroll_)
                        {
                            lView->setScrollTopLine(rScr);
                            diffLastRightScroll_ = rScr;
                            diffLastLeftScroll_ = lView->scrollTopLine();
                            changed = true;
                        }
                        else if (lScr != diffLastLeftScroll_)
                        {
                            rView->setScrollTopLine(lScr);
                            diffLastLeftScroll_ = lScr;
                            diffLastRightScroll_ = rView->scrollTopLine();
                            changed = true;
                        }

                        if (rBuf->version() != diffLastBufferVer_)
                        {
                            diffLastBufferVer_ = rBuf->version();
                            auto res = computeLiveDiff(diffHeadLines_, rBuf->lines());
                            lView->setDiffMarkers(std::move(res.oldMarkers));
                            rView->setDiffMarkers(std::move(res.newMarkers));
                            changed = true;
                        }
                    }
                }
                else
                {
                    diffSessionActive_ = false;
                }
            }

            auto msSinceEdit = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   now - lastEditTime_)
                                   .count();

            // Live lint — run after LINT_DELAY_MS of idle
            if (lintDirty_ && msSinceEdit >= LINT_DELAY_MS)
            {
                lintDirty_ = false;
                runLintOnBuffer();
            }

            // Drain async native file/folder dialog results
            if (pollDialogResults())
                changed = true;

            // Autosave — after AUTOSAVE_DELAY_MS of idle, if enabled, no errors, and file modified
            if (autoSaveEnabled_ && autoSavePending_ && msSinceEdit >= AUTOSAVE_DELAY_MS && !hasErrors_)
            {
                autoSavePending_ = false;
                if (activeEditor().activeTabIndex() >= 0 && activeEditor().hasUnsavedChanges())
                {
                    std::string path = activeEditor().getCurrentFilePath();
                    if (!path.empty())
                    {
                        activeEditor().save();
                        activeEditor().setStatusMessage("Auto-saved ✓");
                        gitPanel_.refreshAsync();
                        changed = true;
                    }
                }
            }

            // Poll for async code execution results
            if (replPanel_.pollAsyncResult())
                changed = true;

            // Autocomplete debounce: auto-show popup after typing delay
            if (acPendingShow_ && focus_ == FocusRegion::Editor)
            {
                auto msSinceKey = std::chrono::duration_cast<std::chrono::milliseconds>(
                                      now - acLastKeyTime_)
                                      .count();
                if (msSinceKey >= AC_DEBOUNCE_MS)
                {
                    acPendingShow_ = false;
                    if (!acModuleName_.empty() || (int)acPrefix_.size() >= AC_MIN_PREFIX)
                    {
                        showAutocomplete();
                        changed = true;
                    }
                }
            }

            // Poll debug session for state updates
            if (pollDebugSession())
                changed = true;

            const bool isDebugPaused = (debugState_.active && debugState_.paused);
            if (isDebugPaused != wasDebugPaused_)
            {
                wasDebugPaused_ = isDebugPaused;
                if (isDebugPaused)
                {
                    auto [bx, by] = editorLineToPixel(std::max(0, debugState_.currentLine - 1), 0);
                    emitExtensionEvent({IdeExtensionEvent::Type::BreakpointHit, bx, by, true});
                }
                else
                {
                    auto [cx, cy] = activeCaretPixel();
                    emitExtensionEvent({IdeExtensionEvent::Type::DebugContinued, cx, cy, true});
                }
            }

            const bool isExec = replPanel_.isExecuting();
            if (isExec != wasExecuting_)
            {
                wasExecuting_ = isExec;
                auto [cx, cy] = activeCaretPixel();
                if (isExec)
                    emitExtensionEvent({IdeExtensionEvent::Type::BuildStarted, cx, cy, true});
                else
                    emitExtensionEvent({IdeExtensionEvent::Type::BuildCompleted, cx, cy, replPanel_.lastExitCode() == 0});
            }

            // Check if editor had a gutter breakpoint toggle
            int toggledBP = activeEditor().consumeBreakpointToggle();
            if (toggledBP >= 0 && debugState_.active)
            {
                if (usingDap_)
                {
                    syncDapBreakpoints();
                }
                else
                {
                    auto bps = activeEditor().breakpoints();
                    if (bps && bps->count(toggledBP))
                        debugClient_.sendAddBreakpoint(toggledBP + 1); // 1-based for interpreter
                    else
                        debugClient_.sendRemoveBreakpoint(toggledBP + 1);
                }
                changed = true;
            }

            return changed;
        }

        // ── Next timeout (for event-driven sleep in main loop) ──────
        int nextTimeoutMs() const
        {
            int timeout = 500;
            auto now = Clock::now();

            if (lintInFlight_ || (debugState_.active && !debugState_.paused) || replPanel_.isExecuting())
            {
                return 16; // poll active background tasks at ~60Hz
            }

            for (const auto &pane : panes_)
            {
                if (pane.widget && pane.widget->hasActiveAnimation())
                    return 16;
            }
            if (replPanel_.hasActiveAnimation() ||
                fileTree_.hasActiveAnimation() ||
                gitPanel_.hasActiveAnimation() ||
                dashboardPanel_.hasActiveAnimation())
            {
                return 16;
            }

            auto msSinceEdit = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   now - lastEditTime_)
                                   .count();

            if (acPendingShow_ && focus_ == FocusRegion::Editor)
            {
                auto msSinceKey = std::chrono::duration_cast<std::chrono::milliseconds>(
                                      now - acLastKeyTime_)
                                      .count();
                int remain = static_cast<int>(AC_DEBOUNCE_MS - msSinceKey);
                if (remain < timeout)
                    timeout = std::max(1, remain);
            }

            if (lintDirty_)
            {
                int remain = static_cast<int>(LINT_DELAY_MS - msSinceEdit);
                if (remain < timeout)
                    timeout = std::max(1, remain);
            }

            if (autoSavePending_ && !hasErrors_)
            {
                int remain = static_cast<int>(AUTOSAVE_DELAY_MS - msSinceEdit);
                if (remain < timeout)
                    timeout = std::max(1, remain);
            }

            if (findReplaceActive_)
                timeout = std::min(timeout, 250);

            return timeout;
        }

        // Call this when the editor buffer changes (key input, paste, etc.)
        void notifyBufferChanged()
        {
            lastEditTime_ = Clock::now();
            lintDirty_ = true;
            autoSavePending_ = true;

            if (!activeEditor().isNotebook())
            {
                std::string p = activeEditor().activeFilePath();
                std::string ext = std::filesystem::path(p).extension().string();
                for (char &c : ext)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (ext == ".md" || ext == ".markdown")
                {
                    std::string content = activeEditor().getActiveContent();
                    for (size_t i = 0; i < panes_.size(); ++i)
                    {
                        if (static_cast<int>(i) != activePane_ && panes_[i].widget)
                            panes_[i].widget->syncContentFromPath(p, content);
                    }
                }
            }

            // Update autocomplete prefix and trigger debounce
            if (focus_ == FocusRegion::Editor)
            {
                updateAcPrefix();
                acLastKeyTime_ = Clock::now();

                if (acPopup_.isVisible())
                {
                    // Already showing — update filter immediately
                    if (acPrefix_.empty() && acModuleName_.empty())
                        dismissAutocomplete();
                    else if (!acModuleName_.empty() && acDB_.hasModuleMembers(acModuleName_))
                    {
                        std::vector<CompletionItem> members;
                        if (acModuleName_ == "__any__")
                            members = acDB_.matchAnyMembers(acPrefix_);
                        else
                            members = acDB_.matchModuleMembers(acModuleName_, acPrefix_);
                        acPopup_.updateFilterItems(acPrefix_, members);
                        updateGhostText();
                    }
                    else
                    {
                        acPopup_.updateFilter(acPrefix_, acDB_);
                        updateGhostText();
                    }
                }
                else if (!acModuleName_.empty() && acDB_.hasModuleMembers(acModuleName_))
                {
                    // -> was typed — immediately show members
                    acPendingShow_ = true;
                    acLastKeyTime_ = Clock::now();
                }
                else if ((int)acPrefix_.size() >= AC_MIN_PREFIX)
                {
                    // Start debounce for auto-show
                    acPendingShow_ = true;
                }
                else
                {
                    // Too short — dismiss ghost
                    activeEditor().clearGhostText();
                }
            }
        }

        // ── Focus management ────────────────────────────────────────

        FocusRegion focus() const { return focus_; }

        void setFocus(FocusRegion region)
        {
            focus_ = region;
            fileTree_.setFocused(region == FocusRegion::Sidebar);
            // Dismiss autocomplete when leaving editor
            if (region != FocusRegion::Editor)
            {
                if (acPopup_.isVisible())
                    dismissAutocomplete();
                if (activeSnippet_.active)
                    commitSnippet();
            }
        }

        void cycleFocus()
        {
            switch (focus_)
            {
            case FocusRegion::Sidebar:
                setFocus(FocusRegion::Editor);
                break;
            case FocusRegion::Editor:
                if (showDashboard_)
                    setFocus(FocusRegion::Dashboard);
                else if (showBottomPanel_)
                    setFocus(FocusRegion::BottomPanel);
                else
                    setFocus(FocusRegion::Sidebar);
                break;
            case FocusRegion::Dashboard:
                if (showBottomPanel_)
                    setFocus(FocusRegion::BottomPanel);
                else
                    setFocus(FocusRegion::Sidebar);
                break;
            case FocusRegion::BottomPanel:
                setFocus(FocusRegion::Sidebar);
                break;
            }
        }

        // ── Toggle panels ───────────────────────────────────────────

        void toggleSidebar()
        {
            showSidebar_ = !showSidebar_;
            recalcLayout();
        }

        void toggleBottomPanel()
        {
            showBottomPanel_ = !showBottomPanel_;
            recalcLayout();
        }

        void openDiagnosticsPanel()
        {
            if (showBottomPanel_ && replPanel_.activeTab() == BottomTab::DIAGNOSTICS)
            {
                toggleBottomPanel();
                return;
            }
            if (!showBottomPanel_)
            {
                showBottomPanel_ = true;
                recalcLayout();
            }
            replPanel_.setActiveTab(BottomTab::DIAGNOSTICS);
            setFocus(FocusRegion::BottomPanel);
        }

        void toggleDashboard()
        {
            showDashboard_ = !showDashboard_;
            recalcLayout();
        }

        bool sidebarVisible() const { return showSidebar_; }
        int sidebarWidthCols() const { return sidebarWidth_; }

        using ExtensionEventFn = std::function<void(const IdeExtensionEvent &)>;
        void setExtensionEventCallback(ExtensionEventFn fn) { extEventFn_ = std::move(fn); }

        /// Collect exact rendered pixel panel surfaces (zero hardcoding).
        void collectLayoutSurfaces(const PixelRect &ws, std::vector<SurfaceRect> &out) const
        {
            lastWorkspacePx_ = ws;
            if (ws.empty() || cellW_ <= 0 || cellH_ <= 0)
                return;
            const int leftDivX = (showSidebar_ && sidebarRect_.w > 0)
                                     ? (ws.x + sidebarRect_.w * cellW_ + cellW_ / 2)
                                     : ws.x;
            const int rightDivX = (showDashboard_ && dashboardRect_.w > 0)
                                      ? (ws.x + dashboardRect_.x * cellW_ - cellW_ / 2)
                                      : (ws.x + ws.w);

            if (showSidebar_ && sidebarRect_.w > 0)
            {
                int sbPxW = std::max(0, leftDivX - ws.x);
                if (sbPxW > 24)
                    out.push_back({0x100AULL, static_cast<float>(ws.x), static_cast<float>(ws.y), static_cast<float>(sbPxW), 2.0f, SurfaceKind::PanelTop});
                if (sidebarView_ == SidebarView::Explorer)
                {
                    PixelRect selBar = fileTree_.selectedBarRect();
                    if (!selBar.empty() && selBar.w > 24)
                    {
                        out.push_back({0x100BULL, static_cast<float>(selBar.x), static_cast<float>(selBar.y),
                                       static_cast<float>(selBar.w), static_cast<float>(selBar.h), SurfaceKind::PanelTop});
                        out.push_back({0x100CULL, static_cast<float>(selBar.x), static_cast<float>(selBar.y),
                                       static_cast<float>(selBar.w), static_cast<float>(selBar.h), SurfaceKind::Obstacle});
                    }
                }
            }

            for (std::size_t i = 0; i < panes_.size(); ++i)
            {
                const auto &pane = panes_[i];
                if (pane.rect.w <= 0 || pane.rect.h <= 0)
                    continue;
                int px = (pane.rect.x <= editorRect_.x) ? leftDivX : (ws.x + pane.rect.x * cellW_);
                int rightEdge = (pane.rect.x + pane.rect.w >= editorRect_.x + editorRect_.w)
                                    ? rightDivX
                                    : (ws.x + (pane.rect.x + pane.rect.w) * cellW_);
                int py = ws.y + pane.rect.y * cellH_;
                int pw = std::max(0, rightEdge - px);
                if (pw > 24)
                    out.push_back({0x3000ULL + static_cast<std::uint64_t>(i), static_cast<float>(px), static_cast<float>(py), static_cast<float>(pw), 2.0f, SurfaceKind::PanelTop});
                if (pane.widget && pane.widget->isNotebook() && pane.widget->activeNotebook())
                {
                    const auto &nbSurfaces = pane.widget->activeNotebook()->petSurfaces();
                    out.insert(out.end(), nbSurfaces.begin(), nbSurfaces.end());
                }
                else if (pane.widget && pane.widget->isMarkdownPreview())
                {
                    const auto &mdSurfaces = pane.widget->markdownPetSurfaces();
                    out.insert(out.end(), mdSurfaces.begin(), mdSurfaces.end());
                }
            }

            if (showBottomPanel_ && bottomRect_.w > 0 && bottomRect_.h > 0)
            {
                int bx = leftDivX;
                int by = ws.y + bottomRect_.y * cellH_;
                int bw = std::max(0, rightDivX - leftDivX);
                if (bw > 24)
                    out.push_back({0x1007ULL, static_cast<float>(bx), static_cast<float>(by), static_cast<float>(bw), 2.0f, SurfaceKind::PanelTop});
            }

            if (showDashboard_ && dashboardRect_.w > 0)
            {
                int dbPxW = std::max(0, (ws.x + ws.w) - rightDivX);
                if (dbPxW > 24)
                    out.push_back({0x1009ULL, static_cast<float>(rightDivX), static_cast<float>(ws.y), static_cast<float>(dbPxW), 2.0f, SurfaceKind::PanelTop});
            }
        }
        bool bottomPanelVisible() const { return showBottomPanel_; }
        bool dashboardVisible() const { return showDashboard_; }

        void setSidebarView(SidebarView v)
        {
            if (!showSidebar_)
                showSidebar_ = true;
            sidebarView_ = v;
            if (v == SidebarView::Git)
                gitPanel_.refreshAsync();
            recalcLayout();
        }
        SidebarView sidebarView() const { return sidebarView_; }

        void runCurrentFile() { handleRunFile(); }
        void runBuildTask() { handleRunBuildTask(); }
        void runWith() { handleRunWith(); }
        void configureWorkspace()
        {
            std::string root = fileTree_.rootPath().empty() ? std::filesystem::current_path().string() : fileTree_.rootPath();
            if (workspaceConfig_.scaffoldWorkspace(root))
            {
                fileTree_.refresh();
                activeEditor().setStatusMessage("Configured .xell-ide/ workspace");
                openFile((std::filesystem::path(root) / ".xell-ide" / "tasks.json").string());
            }
            else
            {
                activeEditor().setStatusMessage("Failed to create .xell-ide/ workspace");
            }
        }

        bool isFindReplaceActive() const { return findReplaceActive_; }

        void openFindBar()
        {
            if (findReplaceActive_ && !findReplaceMode_)
            {
                findReplaceActive_ = false;
                needsFullClear_ = true;
                return;
            }
            showFindReplace(false);
            needsFullClear_ = true;
        }

        void applyUITheme(const UITheme &t)
        {
            replPanel_.applyUITheme(t);
            acPopup_.applyUITheme(t);
            for (auto &pane : panes_)
            {
                if (pane.widget)
                    pane.widget->applyUITheme(t);
            }
            needsFullClear_ = true;
        }

        void clearHoverState()
        {
            setCursorShape(CursorShape::Arrow);
            fileTree_.handlePixelMotion(-1, -1);
            gitPanel_.handlePixelMotion(-1, -1);
            dashboardPanel_.handlePixelMotion(-1, -1);
            replPanel_.setHoverCol(-1);
            replPanel_.setHoverRow(-1);
            replPanel_.handlePixelTabMotion(-1, -1);
            for (auto &pane : panes_)
            {
                if (pane.widget)
                {
                    pane.widget->handlePixelTabMotion(-1, -1);
                    pane.widget->handlePixelTabMotion(-1, -1);
                }
            }
        }

        struct ShellStatusInfo
        {
            std::string title;
            std::string gitBranch;
            int errors = 0;
            int warnings = 0;
            int line = 1;
            int col = 1;
            int tabSize = 4;
            std::string language = "Xell";
        };

        ShellStatusInfo getShellStatusInfo() const
        {
            ShellStatusInfo info;
            info.gitBranch = gitPanel_.branchForStatusBar();
            info.errors = errorCount_;
            info.warnings = warningCount_;
            info.tabSize = configManager_.config().editor.tabSize;
            if (activePane_ >= 0 && activePane_ < (int)panes_.size() && panes_[activePane_].widget)
            {
                auto st = panes_[activePane_].widget->getStatusInfo();
                info.title = st.filename;
                info.line = std::max(1, st.cursorRow);
                info.col = std::max(1, st.cursorCol);
                if (!st.language.empty())
                    info.language = st.language;
                if (const TextBuffer *buf = panes_[activePane_].widget->activeBuffer())
                {
                    if (const LanguageConfig *lang = langRegistry_.detectByPath(buf->filePath()))
                    {
                        info.language = lang->name;
                        info.tabSize = lang->tabSize;
                    }
                }
            }
            return info;
        }

        // ── Event routing ───────────────────────────────────────────

        enum class LayoutAction
        {
            NONE,
            HANDLED,
            TOGGLE_SIDEBAR,
            TOGGLE_BOTTOM,
            CYCLE_FOCUS,
            QUIT,
            SAVE,
            SAVE_AS,
            OPEN_FILE,
            NEW_FILE,
            FIND,
            GOTO_LINE,
            COPY,
            CUT,
            PASTE,
            RUN_SELECTION,      // Ctrl+Enter — run selected code in REPL
            RUN_FILE,           // Ctrl+Shift+B / Ctrl+R — run current file
            INLINE_EVAL,        // Ctrl+Shift+E — evaluate line inline
            GIT_DIFF,           // Ctrl+D — show diff view
            SWITCH_TO_TERMINAL, // Ctrl+T — switch to terminal mode
        };

        LayoutAction handleEvent(const SDL_Event &event)
        {
            // ── Update link hover cursor immediately on Ctrl press/release ──
            if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
                (event.key.key == SDLK_LCTRL || event.key.key == SDLK_RCTRL) &&
                hoverRow_ >= 0 && hoverCol_ >= 0)
            {
                bool ctrl = (event.type == SDL_EVENT_KEY_DOWN) || ((SDL_GetModState() & SDL_KMOD_CTRL) != 0);
                for (const auto &p : panes_)
                {
                    const Rect &r = p.rect;
                    if (hoverCol_ >= r.x && hoverCol_ < r.x + r.w &&
                        hoverRow_ > r.y && hoverRow_ < r.y + r.h &&
                        p.widget && !p.widget->isMarkdownPreview() && !p.widget->isNotebook())
                    {
                        int topRows = p.widget->topChromeRows();
                        int gutterW = p.widget->currentView() ? p.widget->currentView()->gutterWidth() : 0;
                        if (hoverCol_ - r.x >= gutterW && hoverRow_ - r.y >= topRows)
                        {
                            bool onLink = ctrl && !p.widget->linkAtScreenPos(hoverRow_ - r.y - topRows, hoverCol_ - r.x).empty();
                            setCursorShape(onLink ? CursorShape::Hand : CursorShape::IBeam);
                        }
                        break;
                    }
                }
            }

            // ── Task Picker modal intercept ─────────────────────────
            if (taskPicker_.isOpen())
            {
                taskPicker_.handleEvent(event);
                if (event.type == SDL_EVENT_MOUSE_MOTION)
                {
                    setCursorShape(taskPicker_.isPointInInteractive(
                                       static_cast<int>(event.motion.x), static_cast<int>(event.motion.y))
                                       ? CursorShape::Hand
                                       : CursorShape::Arrow);
                }
                return LayoutAction::HANDLED;
            }

            // ── Confirm modal intercept ──────────────────────────────
            if (confirmModal_.isOpen())
            {
                confirmModal_.handleEvent(event);
                if (event.type == SDL_EVENT_MOUSE_MOTION)
                {
                    setCursorShape(confirmModal_.isPointInInteractiveButton(
                                       static_cast<int>(event.motion.x), static_cast<int>(event.motion.y))
                                       ? CursorShape::Hand
                                       : CursorShape::Arrow);
                }
                return LayoutAction::HANDLED;
            }

            // ── File Explorer context menu Escape intercept ──────────
            if (fileContextMenu_.isOpen() && event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)
            {
                fileContextMenu_.close();
                return LayoutAction::HANDLED;
            }

            // ── Git popup menu Escape intercept ─────────────────────
            if (gitPanel_.isMenuOpen() && event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)
            {
                gitPanel_.closeMenu();
                return LayoutAction::HANDLED;
            }

            // ── Rename-symbol dialog intercept ──────────────────────
            if (showRenameDialog_)
            {
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    const auto &key = event.key;
                    if (key.key == SDLK_ESCAPE)
                    {
                        showRenameDialog_ = false;
                    }
                    else if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
                    {
                        if (!renameInput_.empty())
                            requestLspRename(renameInput_);
                        showRenameDialog_ = false;
                    }
                    else if (key.key == SDLK_BACKSPACE)
                    {
                        if (!renameInput_.empty() && renameCursor_ > 0)
                        {
                            renameInput_.erase(renameCursor_ - 1, 1);
                            renameCursor_--;
                        }
                    }
                    return LayoutAction::HANDLED;
                }
                else if (event.type == SDL_EVENT_TEXT_INPUT)
                {
                    std::string text = event.text.text;
                    for (char c : text)
                    {
                        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_')
                        {
                            renameInput_.insert(renameCursor_, 1, c);
                            renameCursor_++;
                        }
                    }
                    return LayoutAction::HANDLED;
                }
            }

            // ── Goto-line dialog intercept ───────────────────────────
            if (showGotoLine_)
            {
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    const auto &key = event.key;
                    if (key.key == SDLK_ESCAPE)
                    {
                        showGotoLine_ = false;
                    }
                    else if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
                    {
                        if (!gotoLineInput_.empty())
                        {
                            try
                            {
                                int line = std::stoi(gotoLineInput_) - 1; // 0-based
                                activeEditor().goToLine(line);
                            }
                            catch (...)
                            {
                            }
                        }
                        showGotoLine_ = false;
                    }
                    else if (key.key == SDLK_BACKSPACE)
                    {
                        if (!gotoLineInput_.empty() && gotoLineCursor_ > 0)
                        {
                            gotoLineInput_.erase(gotoLineCursor_ - 1, 1);
                            gotoLineCursor_--;
                        }
                    }
                    return LayoutAction::HANDLED; // keyboard consumed by dialog
                }
                else if (event.type == SDL_EVENT_TEXT_INPUT)
                {
                    std::string text = event.text.text;
                    // Only allow digits
                    for (char c : text)
                    {
                        if (c >= '0' && c <= '9')
                        {
                            gotoLineInput_.insert(gotoLineCursor_, 1, c);
                            gotoLineCursor_++;
                        }
                    }
                    return LayoutAction::HANDLED; // text input consumed by dialog
                }
                // NOTE: Mouse events fall through so clicks can dismiss the dialog
            }

            // ── Find/Replace dialog intercept ────────────────────────
            if (findReplaceActive_)
            {
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    const auto &key = event.key;
                    bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
                    bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;
                    findCaretResetMs_ = SDL_GetTicks();

                    std::string &field = findReplaceEditingReplace_ ? replaceInput_ : findInput_;
                    int &cursor = findReplaceEditingReplace_ ? replaceCursor_ : findCursor_;
                    cursor = std::clamp(cursor, 0, (int)field.size());

                    if (key.key == SDLK_ESCAPE)
                    {
                        findReplaceActive_ = false;
                        needsFullClear_ = true;
                    }
                    else if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
                    {
                        if (shift)
                            findPrev();
                        else if (findReplaceMode_ && findReplaceEditingReplace_)
                            doReplace();
                        else
                            findNext();
                    }
                    else if (key.key == SDLK_BACKSPACE)
                    {
                        if (!field.empty() && cursor > 0)
                        {
                            field.erase(cursor - 1, 1);
                            cursor--;
                            if (!findReplaceEditingReplace_)
                                updateFindMatches();
                        }
                    }
                    else if (key.key == SDLK_DELETE)
                    {
                        if (cursor < (int)field.size())
                        {
                            field.erase(cursor, 1);
                            if (!findReplaceEditingReplace_)
                                updateFindMatches();
                        }
                    }
                    else if (key.key == SDLK_LEFT)
                    {
                        if (cursor > 0)
                            cursor--;
                    }
                    else if (key.key == SDLK_RIGHT)
                    {
                        if (cursor < (int)field.size())
                            cursor++;
                    }
                    else if (key.key == SDLK_HOME)
                    {
                        cursor = 0;
                    }
                    else if (key.key == SDLK_END)
                    {
                        cursor = (int)field.size();
                    }
                    else if (key.key == SDLK_TAB)
                    {
                        if (findReplaceMode_)
                            findReplaceEditingReplace_ = !findReplaceEditingReplace_;
                    }
                    else if (key.key == SDLK_F3 || (ctrl && key.key == SDLK_G))
                    {
                        if (shift)
                            findPrev();
                        else
                            findNext();
                    }
                    else if (ctrl && key.key == SDLK_F)
                    {
                        findReplaceEditingReplace_ = false;
                    }
                    else if (ctrl && key.key == SDLK_H)
                    {
                        findReplaceMode_ = true;
                        findReplaceEditingReplace_ = true;
                    }
                    else if (ctrl && key.key == SDLK_V)
                    {
                        if (SDL_HasClipboardText())
                        {
                            char *clip = SDL_GetClipboardText();
                            if (clip)
                            {
                                std::string pasted(clip);
                                SDL_free(clip);
                                pasted.erase(std::remove(pasted.begin(), pasted.end(), '\n'), pasted.end());
                                pasted.erase(std::remove(pasted.begin(), pasted.end(), '\r'), pasted.end());
                                field.insert(cursor, pasted);
                                cursor += (int)pasted.size();
                                if (!findReplaceEditingReplace_)
                                    updateFindMatches();
                            }
                        }
                    }
                    return LayoutAction::HANDLED; // keyboard consumed by dialog
                }
                else if (event.type == SDL_EVENT_TEXT_INPUT)
                {
                    findCaretResetMs_ = SDL_GetTicks();
                    std::string text = event.text.text;
                    if (findReplaceEditingReplace_)
                    {
                        replaceCursor_ = std::clamp(replaceCursor_, 0, (int)replaceInput_.size());
                        replaceInput_.insert(replaceCursor_, text);
                        replaceCursor_ += (int)text.size();
                    }
                    else
                    {
                        findCursor_ = std::clamp(findCursor_, 0, (int)findInput_.size());
                        findInput_.insert(findCursor_, text);
                        findCursor_ += (int)text.size();
                        updateFindMatches();
                    }
                    return LayoutAction::HANDLED; // text input consumed by dialog
                }
                // NOTE: Mouse events fall through to the mouse handler below
                // so dialog buttons and input fields can be clicked
            }

            // ── Autocomplete popup intercept ─────────────────────────
            if (focus_ == FocusRegion::Editor && (acPopup_.isVisible() || activeSnippet_.active))
            {
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    const auto &key = event.key;
                    bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
                    bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;

                    if (acPopup_.isVisible())
                    {
                        switch (key.key)
                        {
                        case SDLK_UP:
                            acPopup_.moveUp();
                            updateGhostText();
                            return LayoutAction::HANDLED;
                        case SDLK_DOWN:
                            acPopup_.moveDown();
                            updateGhostText();
                            return LayoutAction::HANDLED;
                        case SDLK_RETURN:
                        case SDLK_KP_ENTER:
                            acceptCompletion();
                            return LayoutAction::HANDLED;
                        case SDLK_TAB:
                            if (!shift)
                            {
                                acceptCompletion();
                                return LayoutAction::HANDLED;
                            }
                            break;
                        case SDLK_ESCAPE:
                            dismissAutocomplete();
                            return LayoutAction::HANDLED;
                        default:
                            break;
                        }
                    }
                    else if (activeSnippet_.active)
                    {
                        // Tab navigation within active snippet
                        if (key.key == SDLK_TAB && !ctrl)
                        {
                            if (shift)
                                snippetPrevStop();
                            else
                                snippetNextStop();
                            return LayoutAction::HANDLED;
                        }
                        if (key.key == SDLK_ESCAPE)
                        {
                            commitSnippet();
                            return LayoutAction::HANDLED;
                        }
                    }
                }
                // Let text input fall through (for typing while popup is visible)
            }

            // ── Ghost text Tab accept (no popup, no snippet, just ghost) ─
            if (focus_ == FocusRegion::Editor && !acPopup_.isVisible() && !activeSnippet_.active)
            {
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    const auto &key = event.key;
                    bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;

                    // Tab accepts ghost text when visible
                    if (key.key == SDLK_TAB && !shift && activeEditor().hasGhostText())
                    {
                        acceptGhostText();
                        return LayoutAction::HANDLED;
                    }
                }
            }

            if (event.type == SDL_EVENT_KEY_DOWN)
            {
                const auto &key = event.key;
                bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
                bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;

                // ── Global & Debug keybindings via KeymapManager ────────
                {
                    auto &km = KeymapManager::instance();
                    if (km.matches(KeyAction::DebugContinueOrStart, key))
                    {
                        if (debugState_.active && debugState_.paused)
                        {
                            if (usingDap_) dapClient_.sendContinue();
                            else debugClient_.sendContinue();
                            activeEditor().setStatusMessage("▶ Continue");
                        }
                        else if (!debugState_.active)
                        {
                            handleDebugLaunch();
                        }
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::DebugToggleBreakpoint, key))
                    {
                        int row = activeEditor().cursorRow();
                        if (row >= 0)
                        {
                            activeEditor().toggleBreakpoint(row);
                            if (debugState_.active)
                            {
                                if (usingDap_)
                                {
                                    syncDapBreakpoints();
                                }
                                else
                                {
                                    auto bps = activeEditor().breakpoints();
                                    if (bps && bps->count(row))
                                        debugClient_.sendAddBreakpoint(row + 1);
                                    else
                                        debugClient_.sendRemoveBreakpoint(row + 1);
                                }
                            }
                            activeEditor().setStatusMessage("Breakpoint toggled at line " + std::to_string(row + 1));
                        }
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::DebugStepOver, key))
                    {
                        if (debugState_.active && debugState_.paused)
                        {
                            if (usingDap_) dapClient_.sendStepOver();
                            else debugClient_.sendStepOver();
                            activeEditor().setStatusMessage("⤳ Step Over");
                        }
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::DebugStepOut, key))
                    {
                        if (debugState_.active && debugState_.paused)
                        {
                            if (usingDap_) dapClient_.sendStepOut();
                            else debugClient_.sendStepOut();
                            activeEditor().setStatusMessage("⤴ Step Out");
                        }
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::DebugStepInto, key))
                    {
                        if (debugState_.active && debugState_.paused)
                        {
                            if (usingDap_) dapClient_.sendStepInto();
                            else debugClient_.sendStepInto();
                            activeEditor().setStatusMessage("⤵ Step Into");
                        }
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::DebugStop, key))
                    {
                        if (debugState_.active)
                        {
                            if (usingDap_) dapClient_.stop();
                            else debugClient_.sendStop();
                            endDebugSession();
                            activeEditor().setStatusMessage("⏹ Debug Stopped");
                            return LayoutAction::HANDLED;
                        }
                    }
                    // Chord completion for Ctrl+K Ctrl+I (Hover Documentation)
                    if (awaitingCtrlKChord_)
                    {
                        awaitingCtrlKChord_ = false;
                        if (ctrl && key.key == SDLK_I &&
                            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - ctrlKTime_).count() <= 1500)
                        {
                            requestLspHover();
                            return LayoutAction::HANDLED;
                        }
                    }
                    if (km.matches(KeyAction::HoverInfo, key) && focus_ == FocusRegion::Editor)
                    {
                        awaitingCtrlKChord_ = true;
                        ctrlKTime_ = Clock::now();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::GotoDefinition, key) && focus_ == FocusRegion::Editor)
                    {
                        requestLspGotoDefinition();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::FindReferences, key) && focus_ == FocusRegion::Editor)
                    {
                        requestLspReferences();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::FormatDocument, key) && focus_ == FocusRegion::Editor)
                    {
                        formatActiveDocument();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::RenameSymbol, key) && focus_ == FocusRegion::Editor)
                    {
                        openRenameDialog();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::Autocomplete, key) && focus_ == FocusRegion::Editor)
                    {
                        acManualTrigger_ = true;
                        updateAcPrefix();
                        showAutocomplete();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::NextBottomTab, key))
                    {
                        if (!showBottomPanel_)
                            toggleBottomPanel();
                        replPanel_.cycleTab();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::PrevBottomTab, key))
                    {
                        if (!showBottomPanel_)
                            toggleBottomPanel();
                        replPanel_.cycleTabPrev();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::ToggleSidebar, key))
                    {
                        toggleSidebar();
                        return LayoutAction::TOGGLE_SIDEBAR;
                    }
                    if (km.matches(KeyAction::ToggleBottomPanel, key))
                    {
                        toggleBottomPanel();
                        return LayoutAction::TOGGLE_BOTTOM;
                    }
                    if (km.matches(KeyAction::PrevTab, key))
                    {
                        activeEditor().prevTab();
                        syncActivePaneContext();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::NextTab, key))
                    {
                        activeEditor().nextTab();
                        syncActivePaneContext();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::RunSelection, key))
                    {
                        handleRunSelection();
                        return LayoutAction::RUN_SELECTION;
                    }
                    if (km.matches(KeyAction::InlineEval, key))
                    {
                        handleInlineEval();
                        return LayoutAction::INLINE_EVAL;
                    }
                    if (km.matches(KeyAction::ToggleDashboard, key))
                    {
                        toggleDashboard();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::ToggleMarkdownPreview, key))
                    {
                        activeEditor().toggleMarkdownPreview();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::ToggleGitPanel, key))
                    {
                        if (!showSidebar_)
                        {
                            showSidebar_ = true;
                            recalcLayout();
                            sidebarView_ = SidebarView::Git;
                        }
                        else
                        {
                            sidebarView_ = (sidebarView_ == SidebarView::Explorer)
                                               ? SidebarView::Git
                                               : SidebarView::Explorer;
                        }
                        if (sidebarView_ == SidebarView::Git)
                            gitPanel_.refreshAsync();
                        setFocus(FocusRegion::Sidebar);
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::NewFile, key))
                    {
                        handleNewFile();
                        return LayoutAction::NEW_FILE;
                    }
                    if (km.matches(KeyAction::OpenFile, key))
                    {
                        handleOpenFileDialog();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::OpenFolder, key))
                    {
                        handleOpenFolderDialog();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::SaveAs, key))
                    {
                        handleSaveAsDialog();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::Save, key))
                    {
                        handleSave();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::CloseTab, key))
                    {
                        handleCloseTab();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::DebugRun, key))
                    {
                        handleDebugRun();
                        return LayoutAction::RUN_SELECTION;
                    }
                    if (km.matches(KeyAction::RunFile, key))
                    {
                        handleRunFile();
                        return LayoutAction::RUN_FILE;
                    }
                    if (km.matches(KeyAction::RunBuildTask, key))
                    {
                        handleRunBuildTask();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::RunWith, key))
                    {
                        handleRunWith();
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::SwitchToTerminal, key))
                    {
                        return LayoutAction::SWITCH_TO_TERMINAL;
                    }
                    if (km.matches(KeyAction::EmergencyStop, key))
                    {
                        if (killRunningProcess())
                        {
                            activeEditor().setStatusMessage("⚠ Terminated with emergency key");
                            replPanel_.appendOutputLine("⚠ Terminated with emergency key", REPLLine::ERROR);
                        }
                        else
                        {
                            activeEditor().setStatusMessage("No running process to stop");
                        }
                        return LayoutAction::HANDLED;
                    }
                    if (km.matches(KeyAction::Quit, key))
                    {
                        if (requestExit())
                            return LayoutAction::QUIT;
                        return LayoutAction::HANDLED;
                    }
                }
            }

            // --- Mouse click: proper pixel→cell conversion, region routing ---
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
            {
                int clickCol = static_cast<int>(event.button.x) / cellW_;
                int clickRow = static_cast<int>(event.button.y) / cellH_;

                if (event.button.button == SDL_BUTTON_LEFT)
                {
                    // ── Goto-line dialog click ───────────────────────
                    if (showGotoLine_)
                    {
                        // Click outside the dialog → dismiss
                        int barRow = editorRect_.y;
                        int barStart = editorRect_.x;
                        int barWidth = std::min(40, editorRect_.w);
                        if (clickRow != barRow || clickCol < barStart || clickCol >= barStart + barWidth)
                        {
                            showGotoLine_ = false;
                        }
                        return LayoutAction::HANDLED;
                    }

                    // ── Find/Replace dialog click ────────────────────
                    if (findReplaceActive_)
                    {
                        int mx = static_cast<int>(event.button.x);
                        int my = static_cast<int>(event.button.y);
                        findCaretResetMs_ = SDL_GetTicks();
                        if (!findCardRect_.empty() && findCardRect_.contains(mx, my))
                        {
                            if (findCloseBtnRect_.contains(mx, my))
                            {
                                findReplaceActive_ = false;
                                needsFullClear_ = true;
                            }
                            else if (findPrevBtnRect_.contains(mx, my))
                            {
                                findPrev();
                            }
                            else if (findNextBtnRect_.contains(mx, my))
                            {
                                findNext();
                            }
                            else if (findCaseBtnRect_.contains(mx, my))
                            {
                                findCaseSensitive_ = !findCaseSensitive_;
                                updateFindMatches();
                            }
                            else if (findRegexBtnRect_.contains(mx, my))
                            {
                                findUseRegex_ = !findUseRegex_;
                                updateFindMatches();
                            }
                            else if (findInputRect_.contains(mx, my))
                            {
                                findReplaceEditingReplace_ = false;
                                findCursor_ = (int)findInput_.size();
                            }
                            else if (findReplaceMode_ && replaceBtnRect_.contains(mx, my))
                            {
                                doReplace();
                            }
                            else if (findReplaceMode_ && replaceAllBtnRect_.contains(mx, my))
                            {
                                doReplaceAll();
                            }
                            else if (findReplaceMode_ && replaceInputRect_.contains(mx, my))
                            {
                                findReplaceEditingReplace_ = true;
                                replaceCursor_ = (int)replaceInput_.size();
                            }
                            return LayoutAction::HANDLED;
                        }
                        else
                        {
                            // Clicked outside dialog → dismiss
                            findReplaceActive_ = false;
                            needsFullClear_ = true;
                            return LayoutAction::HANDLED;
                        }
                    }

                    // Git popup menu takes priority if shown
                    if (gitPanel_.isMenuOpen())
                    {
                        gitPanel_.handleMenuClick(static_cast<int>(event.button.x), static_cast<int>(event.button.y));
                        if (gitPanel_.isEditingCommit())
                            setFocus(FocusRegion::Sidebar);
                        return LayoutAction::HANDLED;
                    }

                    // File Explorer glassmorphic context menu takes priority if shown
                    if (fileContextMenu_.isOpen())
                    {
                        std::string actionId;
                        fileContextMenu_.handleClick(static_cast<int>(event.button.x), static_cast<int>(event.button.y), actionId);
                        if (!actionId.empty())
                            executeContextMenuAction(actionId);
                        return LayoutAction::HANDLED;
                    }

                    // Cancel file tree inline edit if clicking outside the sidebar
                    if (fileTree_.isEditing() && !(showSidebar_ && clickCol < sidebarWidth_))
                    {
                        fileTree_.cancelEdit();
                    }
                    if (gitPanel_.isEditingCommit() && !(showSidebar_ && sidebarView_ == SidebarView::Git && clickCol < sidebarWidth_))
                    {
                        gitPanel_.cancelCommit();
                    }

                    // If sidebar is hidden, double-click at col 0 to reopen
                    if (!showSidebar_ && clickCol == 0 && event.button.clicks >= 2)
                    {
                        toggleSidebar();
                        return LayoutAction::TOGGLE_SIDEBAR;
                    }

                    // Check sidebar resize border (pixel-accurate divider)
                    if (showSidebar_ && std::abs(static_cast<int>(event.button.x) - (sidebarWidth_ * cellW_ + cellW_ / 2)) <= 3)
                    {
                        if (event.button.clicks >= 2)
                        {
                            // Double-click: toggle sidebar collapsed
                            toggleSidebar();
                            return LayoutAction::TOGGLE_SIDEBAR;
                        }
                        resizingSidebar_ = true;
                        return LayoutAction::HANDLED;
                    }

                    // Check bottom panel resize border (just the border row within bottomRect_ columns)
                    if (showBottomPanel_ && clickRow == bottomRect_.y - 1 &&
                        clickCol >= bottomRect_.x && clickCol < bottomRect_.x + bottomRect_.w)
                    {
                        if (event.button.clicks >= 2)
                        {
                            // Double-click: toggle bottom panel
                            toggleBottomPanel();
                            return LayoutAction::TOGGLE_BOTTOM;
                        }
                        resizingBottom_ = true;
                        return LayoutAction::HANDLED;
                    }

                    // Route to sidebar
                    if (showSidebar_ && clickCol < sidebarWidth_)
                    {
                        setFocus(FocusRegion::Sidebar);
                        if (sidebarView_ == SidebarView::Git)
                        {
                            SDL_Keymod mods = SDL_GetModState();
                            bool shift = (mods & SDL_KMOD_SHIFT) != 0;
                            bool ctrl = (mods & SDL_KMOD_CTRL) != 0;
                            gitPanel_.handlePixelClick(static_cast<int>(event.button.x), static_cast<int>(event.button.y), shift, ctrl);
                        }
                        else
                        {
                            SDL_Keymod mods = SDL_GetModState();
                            bool shift = (mods & SDL_KMOD_SHIFT) != 0;
                            bool ctrl = (mods & SDL_KMOD_CTRL) != 0;
                            int mx = static_cast<int>(event.button.x) + workspaceOriginX_;
                            int my = static_cast<int>(event.button.y) + workspaceOriginY_;
                            if (fileTree_.handleSearchMouseDown(mx, my, shift))
                            {
                                if (fileTree_.isPointInSearchInput(mx, my))
                                    setCursorShape(CursorShape::IBeam);
                                return LayoutAction::HANDLED;
                            }
                            if (fileTree_.isSearchOpen())
                                return LayoutAction::HANDLED;
                            if (fileTree_.isEditing() &&
                                fileTree_.handleEditMouseDown(mx, my, shift))
                            {
                                setCursorShape(CursorShape::IBeam);
                                return LayoutAction::HANDLED;
                            }
                            if (fileTree_.handlePixelScrollbarClick(event.button.x, event.button.y))
                            {
                                setCursorShape(CursorShape::Grab);
                                return LayoutAction::HANDLED;
                            }
                            if (ctrl || shift)
                            {
                                fileTree_.handlePixelClick(static_cast<int>(event.button.x), static_cast<int>(event.button.y), shift, ctrl);
                                return LayoutAction::HANDLED;
                            }
                            if (fileTree_.selectPixelAt(event.button.y) && !fileTree_.selectedIsDir())
                            {
                                std::string fp = fileTree_.selectedFilePath();
                                if (!fp.empty())
                                {
                                    drag_ = DragState{};
                                    drag_.active = true;
                                    drag_.fromFileTree = true;
                                    drag_.filePath = fp;
                                    drag_.label = std::filesystem::path(fp).filename().string();
                                    drag_.startRow = clickRow;
                                    drag_.startCol = clickCol;
                                    drag_.startPxX = static_cast<int>(event.button.x);
                                    drag_.startPxY = static_cast<int>(event.button.y);
                                    drag_.currentPxX = drag_.startPxX;
                                    drag_.currentPxY = drag_.startPxY;
                                }
                            }
                            else
                            {
                                fileTree_.handlePixelClick(event.button.x, event.button.y, false);
                            }
                        }
                        return LayoutAction::HANDLED;
                    }

                    // Route to bottom panel
                    if (showBottomPanel_ && clickRow >= bottomRect_.y &&
                        clickRow < bottomRect_.y + bottomRect_.h &&
                        clickCol >= bottomRect_.x && clickCol < bottomRect_.x + bottomRect_.w)
                    {
                        setFocus(FocusRegion::BottomPanel);
                        int localRow = clickRow - bottomRect_.y;
                        int localCol = clickCol - bottomRect_.x;

                        // Tab bar click (row 0 of bottom panel)
                        if (localRow == 0)
                        {
                            if (!replPanel_.handlePixelTabClick(event.button.x - bottomRect_.x * cellW_, event.button.y - bottomRect_.y * cellH_))
                                handleBottomTabClick(localCol);
                        }
                        else if (replPanel_.usesPixelContent())
                        {
                            replPanel_.handlePixelContentClick(
                                event.button.x - bottomRect_.x * cellW_,
                                event.button.y - (bottomRect_.y + 1) * cellH_);
                        }
                        else
                        {
                            int bodyLocalX = static_cast<int>(event.button.x) - bottomRect_.x * cellW_;
                            int bodyLocalY = static_cast<int>(event.button.y) - (bottomRect_.y + 1) * cellH_;
                            if (replPanel_.handlePixelTerminalClick(bodyLocalX, bodyLocalY, event.button.clicks))
                                return LayoutAction::HANDLED;
                            if (replPanel_.handlePixelTerminalScrollbarClick(bodyLocalX, bodyLocalY))
                            {
                                setCursorShape(CursorShape::Grab);
                                return LayoutAction::HANDLED;
                            }
                            replPanel_.handleMouseClick(localRow, localCol, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
                        }
                        return LayoutAction::HANDLED;
                    }

                    // Check dashboard resize border (pixel-accurate divider)
                    if (showDashboard_ && std::abs(static_cast<int>(event.button.x) - (dashboardRect_.x * cellW_ - cellW_ / 2)) <= 3)
                    {
                        if (event.button.clicks >= 2)
                        {
                            // Double-click: toggle dashboard
                            toggleDashboard();
                            return LayoutAction::HANDLED;
                        }
                        resizingDashboard_ = true;
                        return LayoutAction::HANDLED;
                    }

                    // Route to dashboard panel (right side)
                    if (showDashboard_ && clickCol >= dashboardRect_.x &&
                        clickCol < dashboardRect_.x + dashboardRect_.w &&
                        clickRow >= dashboardRect_.y && clickRow < dashboardRect_.y + dashboardRect_.h)
                    {
                        setFocus(FocusRegion::Dashboard);
                        int dbLocalX = static_cast<int>(event.button.x) - dashboardRect_.x * cellW_;
                        int dbLocalY = static_cast<int>(event.button.y);
                        if (dashboardPanel_.handlePixelScrollbarClick(dbLocalX, dbLocalY))
                        {
                            setCursorShape(CursorShape::Grab);
                            return LayoutAction::HANDLED;
                        }
                        dashboardPanel_.handlePixelClick(dbLocalX, dbLocalY, false);
                        return LayoutAction::HANDLED;
                    }

                    // Route to editor region (split dividers + panes)
                    if (clickCol >= editorRect_.x && clickCol < editorRect_.x + editorRect_.w &&
                        clickRow >= editorRect_.y && clickRow < editorRect_.y + editorRect_.h)
                    {
                        // Check split dividers first
                        bool hitSplitV = false;
                        bool hitSplitH = false;
                        if (splitGrid_.size() == 2 && !splitGrid_[0].empty())
                        {
                            int hDivRow = panes_[splitGrid_[0][0]].rect.y + panes_[splitGrid_[0][0]].rect.h;
                            if (clickRow == hDivRow)
                                hitSplitH = true;
                        }
                        for (size_t r = 0; r < splitGrid_.size(); r++)
                        {
                            if (splitGrid_[r].size() == 2)
                            {
                                const Rect &leftR = panes_[splitGrid_[r][0]].rect;
                                int vDivCol = leftR.x + leftR.w;
                                if (clickCol == vDivCol &&
                                    (hitSplitH || (clickRow >= leftR.y && clickRow < leftR.y + leftR.h)))
                                {
                                    hitSplitV = true;
                                }
                            }
                        }
                        if (hitSplitV || hitSplitH)
                        {
                            resizingSplitV_ = hitSplitV;
                            resizingSplitH_ = hitSplitH;
                            return LayoutAction::HANDLED;
                        }

                        // Hit-test editor panes
                        for (int paneIdx = 0; paneIdx < (int)panes_.size(); paneIdx++)
                        {
                            const Rect &r = panes_[paneIdx].rect;
                            if (clickCol >= r.x && clickCol < r.x + r.w &&
                                clickRow >= r.y && clickRow < r.y + r.h)
                            {
                                activePane_ = paneIdx;
                                setFocus(FocusRegion::Editor);
                                syncActivePaneContext();

                                if (acPopup_.isVisible())
                                    dismissAutocomplete();
                                if (activeSnippet_.active)
                                    commitSnippet();

                                int localRow = clickRow - r.y;
                                int localCol = clickCol - r.x;

                                if (localRow == 0)
                                {
                                    int localPxX = static_cast<int>(event.button.x) - r.x * cellW_;
                                    int localPxY = static_cast<int>(event.button.y) - r.y * cellH_;
                                    if (panes_[paneIdx].widget->isPointInTabRunButton(localPxX, localPxY))
                                    {
                                        handleRunFile();
                                        return LayoutAction::HANDLED;
                                    }
                                    bool isClose = false;
                                    int tabIdx = panes_[paneIdx].widget->pixelTabIndexAt(
                                        localPxX,
                                        localPxY,
                                        &isClose);
                                    if (isClose && tabIdx >= 0)
                                    {
                                        panes_[paneIdx].widget->closeTabByIndex(tabIdx);
                                        if (panes_[paneIdx].widget->tabCount() == 0 && panes_.size() > 1)
                                            collapseEmptyPane(paneIdx);
                                        else
                                            syncActivePaneContext();
                                    }
                                    else if (tabIdx >= 0)
                                    {
                                        panes_[paneIdx].widget->switchTab(tabIdx);
                                        syncActivePaneContext();
                                        drag_ = DragState{};
                                        drag_.active = true;
                                        drag_.fromFileTree = false;
                                        drag_.sourcePane = paneIdx;
                                        drag_.sourceTab = tabIdx;
                                        drag_.label = panes_[paneIdx].widget->tabLabelAt(tabIdx);
                                        drag_.startRow = clickRow;
                                        drag_.startCol = clickCol;
                                        drag_.startPxX = static_cast<int>(event.button.x);
                                        drag_.startPxY = static_cast<int>(event.button.y);
                                        drag_.currentPxX = drag_.startPxX;
                                        drag_.currentPxY = drag_.startPxY;
                                    }
                                    return LayoutAction::HANDLED;
                                }

                                if (panes_[paneIdx].widget->showBreadcrumbBar() && localRow == 1)
                                    {
                                        std::string revealPath;
                                        int jumpLine = -1;
                                        if (panes_[paneIdx].widget->handleBreadcrumbClick(
                                                static_cast<int>(event.button.x) + workspaceOriginX_,
                                                static_cast<int>(event.button.y) + workspaceOriginY_,
                                                revealPath, jumpLine))
                                        {
                                            if (jumpLine >= 0 && panes_[paneIdx].widget->currentView())
                                            {
                                                panes_[paneIdx].widget->currentView()->setCursor({jumpLine, 0});
                                                panes_[paneIdx].widget->currentView()->scrollTo(std::max(0, jumpLine - 3));
                                            }
                                            else if (!revealPath.empty())
                                            {
                                                if (!showSidebar_)
                                                {
                                                    showSidebar_ = true;
                                                    recalcLayout();
                                                }
                                                sidebarView_ = SidebarView::Explorer;
                                                fileTree_.revealPath(revealPath);
                                            }
                                        }
                                        return LayoutAction::HANDLED;
                                    }
                                    int bodyLocalX = static_cast<int>(event.button.x) - r.x * cellW_;
                                    int bodyLocalY = static_cast<int>(event.button.y) - (r.y + panes_[paneIdx].widget->topChromeRows()) * cellH_;
                                    if (panes_[paneIdx].widget->isNotebook())
                                    {
                                        panes_[paneIdx].widget->activeNotebook()->handleMouseDown(
                                            static_cast<int>(event.button.x) + workspaceOriginX_,
                                            static_cast<int>(event.button.y) + workspaceOriginY_,
                                            event.button.button, event.button.clicks);
                                        return LayoutAction::HANDLED;
                                    }
                                    if (panes_[paneIdx].widget->isMarkdownPreview())
                                    {
                                        std::string linkUrl;
                                        panes_[paneIdx].widget->handleMarkdownPreviewClick(
                                            static_cast<int>(event.button.x) + workspaceOriginX_,
                                            static_cast<int>(event.button.y) + workspaceOriginY_,
                                            &linkUrl);
                                        if (!linkUrl.empty())
                                            openLinkTarget(linkUrl, panes_[paneIdx].widget->activeFilePath());
                                        return LayoutAction::HANDLED;
                                    }
                                    if (panes_[paneIdx].widget->handlePixelScrollbarClick(bodyLocalX, bodyLocalY))
                                    {
                                        setCursorShape(CursorShape::Grab);
                                        return LayoutAction::HANDLED;
                                    }
                                    if ((SDL_GetModState() & SDL_KMOD_CTRL) != 0)
                                    {
                                        int codeRow = localRow - panes_[paneIdx].widget->topChromeRows();
                                        std::string linkUrl = (codeRow >= 0) ? panes_[paneIdx].widget->linkAtScreenPos(codeRow, localCol) : "";
                                        if (!linkUrl.empty())
                                        {
                                            openLinkTarget(linkUrl, panes_[paneIdx].widget->activeFilePath());
                                            return LayoutAction::HANDLED;
                                        }
                                    }
                                panes_[paneIdx].widget->handleLocalClick(localRow, localCol, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
                                return LayoutAction::HANDLED;
                            }
                        }
                        return LayoutAction::HANDLED;
                    }
                }
                else if (event.button.button == SDL_BUTTON_RIGHT)
                {
                    if (gitPanel_.isMenuOpen() && !(showSidebar_ && sidebarView_ == SidebarView::Git && clickCol < sidebarWidth_))
                        gitPanel_.closeMenu();

                    if (fileContextMenu_.isOpen() && !(showSidebar_ && sidebarView_ == SidebarView::Explorer && clickCol < sidebarWidth_))
                        fileContextMenu_.close();

                    // Right-click context menu for sidebar
                    if (showSidebar_ && clickCol < sidebarWidth_)
                    {
                        if (sidebarView_ == SidebarView::Git)
                        {
                            setFocus(FocusRegion::Sidebar);
                            gitPanel_.handlePixelRightClick(static_cast<int>(event.button.x), static_cast<int>(event.button.y));
                            return LayoutAction::HANDLED;
                        }
                        setFocus(FocusRegion::Sidebar);
                        bool hit = fileTree_.selectPixelForContextMenu(static_cast<int>(event.button.y));
                        if (hit)
                            contextTarget_ = fileTree_.selectedIsDir() ? ContextTarget::FOLDER : ContextTarget::FILE;
                        else
                            contextTarget_ = ContextTarget::EMPTY;
                        openFileContextMenu(static_cast<int>(event.button.x), static_cast<int>(event.button.y));
                        return LayoutAction::HANDLED;
                    }
                }
            }

            // --- Mouse motion: resize drags and editor drag selection ---
            if (event.type == SDL_EVENT_MOUSE_MOTION)
            {
                int motionCol = static_cast<int>(event.motion.x) / cellW_;
                int motionRow = static_cast<int>(event.motion.y) / cellH_;

                // Track hover position for highlights
                hoverRow_ = motionRow;
                hoverCol_ = motionCol;

                // File Explorer context menu hover tracking
                if (fileContextMenu_.isOpen())
                {
                    bool overItem = fileContextMenu_.handleMotion(static_cast<int>(event.motion.x), static_cast<int>(event.motion.y));
                    setCursorShape(overItem ? CursorShape::Hand : CursorShape::Arrow);
                    return LayoutAction::HANDLED;
                }

                // Git popup menu hover tracking
                if (gitPanel_.isMenuOpen())
                {
                    bool overItem = gitPanel_.handleMenuMotion(static_cast<int>(event.motion.x), static_cast<int>(event.motion.y));
                    setCursorShape(overItem ? CursorShape::Hand : CursorShape::Arrow);
                    return LayoutAction::HANDLED;
                }

                // Find/Replace dialog hover tracking
                if (findReplaceActive_)
                {
                    int mx = static_cast<int>(event.motion.x);
                    int my = static_cast<int>(event.motion.y);
                    findHoverPxX_ = mx;
                    findHoverPxY_ = my;
                    if (!findCardRect_.empty() && findCardRect_.contains(mx, my))
                    {
                        return LayoutAction::HANDLED;
                    }
                }

                // Drag-and-drop (tabs or explorer files)
                if (drag_.active)
                {
                    int mxPx = static_cast<int>(event.motion.x);
                    int myPx = static_cast<int>(event.motion.y);
                    drag_.currentPxX = mxPx;
                    drag_.currentPxY = myPx;
                    if (std::abs(mxPx - drag_.startPxX) + std::abs(myPx - drag_.startPxY) >= 5)
                        drag_.dragging = true;

                    drag_.targetPane = -1;
                    drag_.dropZone = DropZone::NONE;
                    if (drag_.dragging)
                    {
                        for (int i = 0; i < (int)panes_.size(); i++)
                        {
                            const Rect &r = panes_[i].rect;
                            if (motionCol >= r.x && motionCol < r.x + r.w &&
                                motionRow >= r.y && motionRow < r.y + r.h)
                            {
                                drag_.targetPane = i;
                                int localRow = motionRow - r.y;
                                int localCol = motionCol - r.x;
                                if (localRow == 0)
                                    drag_.dropZone = DropZone::TAB_BAR;
                                else if (localCol < r.w / 4)
                                    drag_.dropZone = DropZone::LEFT;
                                else if (localCol >= (r.w * 3) / 4)
                                    drag_.dropZone = DropZone::RIGHT;
                                else if (r.h >= 4 && localRow < std::max(2, r.h / 4))
                                    drag_.dropZone = DropZone::TOP;
                                else if (localRow >= (r.h * 3) / 4)
                                    drag_.dropZone = DropZone::BOTTOM;
                                else
                                    drag_.dropZone = DropZone::CENTER;

                                if ((drag_.dropZone == DropZone::LEFT || drag_.dropZone == DropZone::RIGHT ||
                                     drag_.dropZone == DropZone::TOP || drag_.dropZone == DropZone::BOTTOM) &&
                                    !canSplitZone(i, drag_.dropZone))
                                {
                                    drag_.dropZone = DropZone::CENTER;
                                }
                                break;
                            }
                        }
                    }

                    if (drag_.dragging && drag_.targetPane >= 0 &&
                        drag_.targetPane < (int)panes_.size() &&
                        drag_.dropZone == DropZone::TAB_BAR)
                    {
                        int localPxX = drag_.currentPxX - panes_[drag_.targetPane].rect.x * cellW_;
                        int insertIdx = panes_[drag_.targetPane].widget->pixelInsertIndexAt(localPxX);
                        drag_.insertIdx = insertIdx;
                        int sourceIdxInTarget = (!drag_.fromFileTree && drag_.sourcePane == drag_.targetPane)
                                                    ? drag_.sourceTab
                                                    : -1;
                        for (int i = 0; i < (int)panes_.size(); i++)
                        {
                            if (i == drag_.targetPane)
                                panes_[i].widget->setTabDragPreview(sourceIdxInTarget, insertIdx, drag_.label, localPxX);
                            else
                                panes_[i].widget->clearTabDragPreview();
                        }
                    }
                    else
                    {
                        for (auto &pane : panes_)
                            pane.widget->clearTabDragPreview();
                    }

                    return LayoutAction::HANDLED;
                }

                // Update editor tab hover & proximity scrollbar visibility on all panes
                for (int i = 0; i < (int)panes_.size(); i++)
                {
                    const Rect &r = panes_[i].rect;
                    bool inside = (motionCol >= r.x && motionCol < r.x + r.w &&
                                   motionRow >= r.y && motionRow < r.y + r.h);
                    int localCol = motionCol - r.x;
                    int localRow = motionRow - r.y;
                    if (motionRow == r.y && inside)
                        panes_[i].widget->handlePixelTabMotion(event.motion.x - r.x * cellW_, event.motion.y - r.y * cellH_);
                    else
                        panes_[i].widget->handlePixelTabMotion(-1, -1);

                    bool vNear = inside && localCol >= r.w - 3;
                    bool hNear = inside && localRow >= r.h - 3;
                    panes_[i].widget->setScrollbarProximity(vNear, hNear);
                }

                // Update cursor shape (resize arrows -> scrollbar grab -> scrollbar hand -> I-beam -> arrow)
                {
                    int mx = static_cast<int>(event.motion.x);
                    int my = static_cast<int>(event.motion.y);
                    bool wantResizeEW = resizingSidebar_ || resizingDashboard_ || resizingSplitV_;
                    bool wantResizeNS = resizingBottom_ || resizingSplitH_;
                    if (!wantResizeEW && !wantResizeNS)
                    {
                        if (showSidebar_ && std::abs(mx - (sidebarWidth_ * cellW_ + cellW_ / 2)) <= 3)
                            wantResizeEW = true;
                        else if (showDashboard_ && std::abs(mx - (dashboardRect_.x * cellW_ - cellW_ / 2)) <= 3)
                            wantResizeEW = true;
                        else if (showBottomPanel_ &&
                                 std::abs(my - ((bottomRect_.y - 1) * cellH_ + cellH_ / 2)) <= 3 &&
                                 motionCol >= bottomRect_.x && motionCol < bottomRect_.x + bottomRect_.w)
                            wantResizeNS = true;
                        else
                        {
                            if (splitGrid_.size() == 2 && !splitGrid_[0].empty())
                            {
                                int hDivY = (panes_[splitGrid_[0][0]].rect.y + panes_[splitGrid_[0][0]].rect.h) * cellH_ + cellH_ / 2;
                                if (std::abs(my - hDivY) <= 3 && motionCol >= editorRect_.x && motionCol < editorRect_.x + editorRect_.w)
                                    wantResizeNS = true;
                            }
                            for (size_t r = 0; r < splitGrid_.size(); r++)
                            {
                                if (splitGrid_[r].size() == 2)
                                {
                                    const Rect &leftR = panes_[splitGrid_[r][0]].rect;
                                    int vDivX = (leftR.x + leftR.w) * cellW_ + cellW_ / 2;
                                    if (std::abs(mx - vDivX) <= 3 && motionRow >= leftR.y && motionRow < leftR.y + leftR.h)
                                        wantResizeEW = true;
                                }
                            }
                        }
                    }

                    bool wantIBeam = false;
                    bool wantHand = false;
                    bool wantGrab = activeEditor().isDraggingScrollbar() ||
                                    replPanel_.isDraggingPixelScrollbar() ||
                                    fileTree_.isDraggingScrollbar() ||
                                    dashboardPanel_.isDraggingScrollbar();
                    if (!wantResizeEW && !wantResizeNS && !wantGrab)
                    {
                        if (activeEditor().isNotebook() &&
                            activeEditor().activeNotebook()->handleMouseMove(
                                static_cast<int>(event.motion.x) + workspaceOriginX_,
                                static_cast<int>(event.motion.y) + workspaceOriginY_))
                        {
                            setCursorShape(CursorShape::IBeam);
                            return LayoutAction::HANDLED;
                        }
                        if (showSidebar_ && sidebarView_ == SidebarView::Explorer &&
                            motionCol < sidebarWidth_)
                        {
                            int winMx = mx + workspaceOriginX_;
                            int winMy = my + workspaceOriginY_;
                            if (fileTree_.isPointInEditInput(winMx, winMy) || fileTree_.isPointInSearchInput(winMx, winMy))
                                wantIBeam = true;
                            else if (fileTree_.isHoveringScrollbar(mx, my) || fileTree_.isPointInSearchInteractive(winMx, winMy))
                                wantHand = true;
                        }
                        else if (showDashboard_ &&
                                 motionCol >= dashboardRect_.x &&
                                 dashboardPanel_.isHoveringScrollbar(mx - dashboardRect_.x * cellW_, my))
                        {
                            wantHand = true;
                        }
                        else if (showBottomPanel_ && motionRow >= bottomRect_.y && motionRow < bottomRect_.y + bottomRect_.h &&
                                 motionCol >= bottomRect_.x && motionCol < bottomRect_.x + bottomRect_.w &&
                                 !replPanel_.usesPixelContent())
                        {
                            int termCur = replPanel_.terminalResizeCursor();
                            if (termCur == 1)
                                wantResizeEW = true;
                            else if (termCur == 2)
                                wantResizeNS = true;
                            else if (replPanel_.isHoveringTerminalScrollbar(mx - bottomRect_.x * cellW_, my - (bottomRect_.y + 1) * cellH_) ||
                                     replPanel_.isHoveringTerminalControls())
                                wantHand = true;
                        }
                        else if (showSidebar_ && sidebarView_ == SidebarView::Git &&
                                 motionCol >= 0 && motionCol < sidebarWidth_)
                        {
                            if (gitPanel_.isPointInCommitBox(event.motion.x, event.motion.y))
                                wantIBeam = true;
                            else if (gitPanel_.isPointInInteractiveControl(event.motion.x, event.motion.y))
                                wantHand = true;
                        }
                        else if (showBottomPanel_ && replPanel_.usesPixelContent() &&
                                 motionRow > bottomRect_.y && motionRow < bottomRect_.y + bottomRect_.h &&
                                 motionCol >= bottomRect_.x && motionCol < bottomRect_.x + bottomRect_.w &&
                                 replPanel_.isPointInStdinBox(event.motion.x - bottomRect_.x * cellW_,
                                                              event.motion.y - (bottomRect_.y + 1) * cellH_))
                        {
                            wantIBeam = true;
                        }
                        else
                        {
                            for (const auto &p : panes_)
                            {
                                const Rect &r = p.rect;
                                if (motionCol >= r.x && motionCol < r.x + r.w &&
                                    motionRow > r.y && motionRow < r.y + r.h)
                                {
                                    if (p.widget && p.widget->showBreadcrumbBar() && motionRow == r.y + 1)
                                    {
                                        if (p.widget->isHoveringBreadcrumb(mx + workspaceOriginX_, my + workspaceOriginY_))
                                            wantHand = true;
                                        break;
                                    }
                                    int bodyLocalX = mx - r.x * cellW_;
                                    int topRows = p.widget ? p.widget->topChromeRows() : 1;
                                    int bodyLocalY = my - (r.y + topRows) * cellH_;
                                    if (p.widget && p.widget->updatePixelScrollbarHover(bodyLocalX, bodyLocalY))
                                    {
                                        wantHand = true;
                                        break;
                                    }
                                    if (p.widget && p.widget->isNotebook())
                                    {
                                        auto dc = p.widget->activeNotebook()->desiredCursor(mx + workspaceOriginX_, my + workspaceOriginY_);
                                        if (dc == NotebookView::DesiredCursor::Hand)
                                            wantHand = true;
                                        else if (dc == NotebookView::DesiredCursor::IBeam)
                                            wantIBeam = true;
                                        break;
                                    }
                                    if (p.widget && p.widget->isMarkdownPreview())
                                    {
                                        if (p.widget->isHoveringMarkdownPreviewTarget(mx + workspaceOriginX_, my + workspaceOriginY_))
                                            wantHand = true;
                                        break;
                                    }
                                    int gutterW = (p.widget && p.widget->currentView()) ? p.widget->currentView()->gutterWidth() : 0;
                                    if (motionCol - r.x >= gutterW)
                                    {
                                        bool ctrl = (SDL_GetModState() & SDL_KMOD_CTRL) != 0;
                                        if (ctrl && p.widget && !p.widget->linkAtScreenPos(motionRow - r.y - topRows, motionCol - r.x).empty())
                                            wantHand = true;
                                        else
                                            wantIBeam = true;
                                    }
                                    break;
                                }
                            }
                        }
                    }
                    CursorShape target = CursorShape::Arrow;
                    if (wantResizeEW) target = CursorShape::ResizeEW;
                    else if (wantResizeNS) target = CursorShape::ResizeNS;
                    else if (wantGrab) target = CursorShape::Grab;
                    else if (wantHand) target = CursorShape::Hand;
                    else if (wantIBeam) target = CursorShape::IBeam;
                    setCursorShape(target);
                }

                // Update bottom panel hover (tab bar + content area)
                if (showBottomPanel_ && motionRow >= bottomRect_.y &&
                    motionRow < bottomRect_.y + bottomRect_.h &&
                    motionCol >= bottomRect_.x &&
                    motionCol < bottomRect_.x + bottomRect_.w)
                {
                    int localRow = motionRow - bottomRect_.y;
                    int localCol = motionCol - bottomRect_.x;
                    replPanel_.setHoverCol(localCol);
                    replPanel_.setHoverRow(localRow);
                    if (localRow == 0)
                    {
                        replPanel_.handlePixelTabMotion(event.motion.x - bottomRect_.x * cellW_, event.motion.y - bottomRect_.y * cellH_);
                        replPanel_.handlePixelContentMotion(-1, -1);
                        replPanel_.handlePixelTerminalMotion(-1, -1);
                    }
                    else
                    {
                        replPanel_.handlePixelTabMotion(-1, -1);
                        if (replPanel_.usesPixelContent())
                        {
                            replPanel_.handlePixelContentMotion(
                                event.motion.x - bottomRect_.x * cellW_,
                                event.motion.y - (bottomRect_.y + 1) * cellH_);
                            replPanel_.handlePixelTerminalMotion(-1, -1);
                        }
                        else
                        {
                            replPanel_.handlePixelTerminalMotion(
                                static_cast<int>(event.motion.x) - bottomRect_.x * cellW_,
                                static_cast<int>(event.motion.y) - (bottomRect_.y + 1) * cellH_);
                        }
                    }
                }
                else
                {
                    replPanel_.setHoverCol(-1);
                    replPanel_.setHoverRow(-1);
                    replPanel_.handlePixelTabMotion(-1, -1);
                    replPanel_.handlePixelContentMotion(-1, -1);
                    replPanel_.handlePixelTerminalMotion(-1, -1);
                }

                // Update sidebar hover
                if (showSidebar_ && motionCol >= 0 && motionCol < sidebarWidth_)
                {
                    if (sidebarView_ == SidebarView::Explorer)
                    {
                        int winMx = static_cast<int>(event.motion.x) + workspaceOriginX_;
                        int winMy = static_cast<int>(event.motion.y) + workspaceOriginY_;
                        if ((event.motion.state & SDL_BUTTON_LMASK) && fileTree_.isSearchDragging())
                            fileTree_.handleSearchMouseDrag(winMx);
                        else if ((event.motion.state & SDL_BUTTON_LMASK) && fileTree_.isEditDragging())
                            fileTree_.handleEditMouseDrag(winMx);
                        else
                            fileTree_.handlePixelMotion(winMx, winMy);
                        gitPanel_.handlePixelMotion(-1, -1);
                    }
                    else if (sidebarView_ == SidebarView::Git)
                    {
                        gitPanel_.handlePixelMotion(event.motion.x, event.motion.y);
                        fileTree_.handlePixelMotion(-1, -1);
                    }
                }
                else
                {
                    fileTree_.handlePixelMotion(-1, -1);
                    gitPanel_.handlePixelMotion(-1, -1);
                }

                // Update dashboard hover
                if (showDashboard_ && motionCol >= dashboardRect_.x &&
                    motionCol < dashboardRect_.x + dashboardRect_.w &&
                    motionRow >= dashboardRect_.y && motionRow < dashboardRect_.y + dashboardRect_.h)
                {
                    dashboardPanel_.handlePixelMotion(event.motion.x - dashboardRect_.x * cellW_, event.motion.y);
                }
                else
                {
                    dashboardPanel_.handlePixelMotion(-1, -1);
                }

                if (resizingSidebar_)
                {
                    int lo = 12;
                    int hi = std::max(lo, totalCols_ / 2);
                    sidebarWidth_ = std::clamp(motionCol, lo, hi);
                    recalcLayout();
                    return LayoutAction::HANDLED;
                }

                if (resizingBottom_)
                {
                    int newBottomHeight = totalRows_ - motionRow - 1;
                    int lo = 4;
                    int hi = std::max(lo, totalRows_ * 2 / 3);
                    bottomPanelHeight_ = std::clamp(newBottomHeight, lo, hi);
                    recalcLayout();
                    return LayoutAction::HANDLED;
                }

                if (resizingDashboard_)
                {
                    int newWidth = totalCols_ - motionCol;
                    int lo = 16;
                    int hi = std::max(lo, totalCols_ / 2);
                    dashboardWidth_ = std::clamp(newWidth, lo, hi);
                    recalcLayout();
                    return LayoutAction::HANDLED;
                }

                if (resizingSplitV_ || resizingSplitH_)
                {
                    if (resizingSplitV_ && editorRect_.w > 2)
                    {
                        float ratio = (float)(motionCol - editorRect_.x) / (float)(editorRect_.w - 1);
                        splitColRatio_ = std::clamp(ratio, 0.15f, 0.85f);
                    }
                    if (resizingSplitH_ && editorRect_.h > 2)
                    {
                        float ratio = (float)(motionRow - editorRect_.y) / (float)(editorRect_.h - 1);
                        splitRowRatio_ = std::clamp(ratio, 0.15f, 0.85f);
                    }
                    recalcSplitRects();
                    return LayoutAction::HANDLED;
                }

                // Active terminal divider / sidebar resize drag
                if ((event.motion.state & SDL_BUTTON_LMASK) && replPanel_.isResizingTerminal())
                {
                    int bodyLocalX = static_cast<int>(event.motion.x) - bottomRect_.x * cellW_;
                    int bodyLocalY = static_cast<int>(event.motion.y) - (bottomRect_.y + 1) * cellH_;
                    replPanel_.handlePixelTerminalMotion(bodyLocalX, bodyLocalY);
                    setCursorShape(replPanel_.terminalResizeCursor() == 2 ? CursorShape::ResizeNS : CursorShape::ResizeEW);
                    return LayoutAction::HANDLED;
                }

                // Active scrollbar drags (Explorer, Inspector, Editor, Bottom Panel)
                if ((event.motion.state & SDL_BUTTON_LMASK) && fileTree_.isDraggingScrollbar())
                {
                    setCursorShape(CursorShape::Grab);
                    fileTree_.handlePixelScrollbarDrag(static_cast<int>(event.motion.x), static_cast<int>(event.motion.y));
                    return LayoutAction::HANDLED;
                }
                if ((event.motion.state & SDL_BUTTON_LMASK) && dashboardPanel_.isDraggingScrollbar())
                {
                    setCursorShape(CursorShape::Grab);
                    dashboardPanel_.handlePixelScrollbarDrag(
                        static_cast<int>(event.motion.x) - dashboardRect_.x * cellW_,
                        static_cast<int>(event.motion.y));
                    return LayoutAction::HANDLED;
                }
                if ((event.motion.state & SDL_BUTTON_LMASK) && replPanel_.isDraggingPixelScrollbar())
                {
                    setCursorShape(CursorShape::Grab);
                    if (replPanel_.usesPixelContent())
                    {
                        replPanel_.handlePixelContentDrag(
                            event.motion.x - bottomRect_.x * cellW_,
                            event.motion.y - (bottomRect_.y + 1) * cellH_);
                    }
                    else
                    {
                        replPanel_.handlePixelTerminalScrollbarDrag(
                            static_cast<int>(event.motion.x) - bottomRect_.x * cellW_,
                            static_cast<int>(event.motion.y) - (bottomRect_.y + 1) * cellH_);
                    }
                    return LayoutAction::HANDLED;
                }

                // Drag selection or scrollbar in editor
                if ((event.motion.state & SDL_BUTTON_LMASK) && focus_ == FocusRegion::Editor && !drag_.active)
                {
                    const Rect &ar = activeEditorRect();
                    if (activeEditor().isDraggingScrollbar())
                    {
                        setCursorShape(CursorShape::Grab);
                        activeEditor().handlePixelScrollbarDrag(
                            static_cast<int>(event.motion.x) - ar.x * cellW_,
                            static_cast<int>(event.motion.y) - (ar.y + activeEditor().topChromeRows()) * cellH_);
                        return LayoutAction::HANDLED;
                    }
                    int editorRow = motionRow - ar.y;
                    int editorCol = motionCol - ar.x;
                    activeEditor().handleLocalDrag(editorRow, editorCol);
                    return LayoutAction::HANDLED;
                }

                // Drag scrollbar in bottom panel
                if ((event.motion.state & SDL_BUTTON_LMASK) && focus_ == FocusRegion::BottomPanel &&
                    showBottomPanel_ && motionRow >= bottomRect_.y)
                {
                    if (replPanel_.usesPixelContent() &&
                        replPanel_.handlePixelContentDrag(
                            event.motion.x - bottomRect_.x * cellW_,
                            event.motion.y - (bottomRect_.y + 1) * cellH_))
                    {
                        if (replPanel_.isDraggingPixelScrollbar())
                            setCursorShape(CursorShape::Grab);
                        return LayoutAction::HANDLED;
                    }
                    int localRow = motionRow - bottomRect_.y;
                    int localCol = motionCol - bottomRect_.x;
                    if (!replPanel_.usesPixelContent() && replPanel_.isDraggingTerminalSession())
                    {
                        setCursorShape(CursorShape::Grab);
                        return LayoutAction::HANDLED;
                    }
                    if (!replPanel_.usesPixelContent() && localCol < bottomRect_.w - 1)
                    {
                        replPanel_.handleTerminalMouseDrag(localRow, localCol);
                        return LayoutAction::HANDLED;
                    }
                    // Vertical scrollbar drag (rightmost column)
                    if (localCol == bottomRect_.w - 1 && localRow > 0)
                    {
                        replPanel_.handleScrollbarDrag(localRow);
                        return LayoutAction::HANDLED;
                    }
                    // Horizontal scrollbar drag (last row, not last column)
                    if (localRow == bottomRect_.h - 1 && localCol < bottomRect_.w - 1 && localRow > 0)
                    {
                        replPanel_.handleHScrollbarDrag(localCol);
                        return LayoutAction::HANDLED;
                    }
                }
            }

            // --- Mouse button up: end resize drags & execute drop ---
            if (event.type == SDL_EVENT_MOUSE_BUTTON_UP)
            {
                for (auto &pane : panes_)
                {
                    if (pane.widget)
                    {
                        pane.widget->clearScrollbarDrag();
                        if (pane.widget->isNotebook())
                            pane.widget->activeNotebook()->handleMouseUp(event.button.button);
                    }
                }
                resizingSidebar_ = false;
                resizingBottom_ = false;
                resizingDashboard_ = false;
                resizingSplitV_ = false;
                resizingSplitH_ = false;
                replPanel_.handlePixelContentRelease();
                replPanel_.handlePixelTerminalRelease();
                fileTree_.clearScrollbarDrag();
                fileTree_.clearEditDrag();
                fileTree_.clearSearchDrag();
                dashboardPanel_.clearScrollbarDrag();

                if (drag_.active)
                {
                    if (drag_.dragging)
                    {
                        executeDrop();
                    }
                    else if (drag_.fromFileTree && !drag_.filePath.empty())
                    {
                        activeEditor().openFile(drag_.filePath);
                        // Keep focus in Sidebar so file tree keyboard shortcuts work after clicking a file
                        syncActivePaneContext();
                    }
                    for (auto &pane : panes_)
                    {
                        if (pane.widget)
                            pane.widget->clearTabDragPreview();
                    }
                    drag_ = DragState{};
                    return LayoutAction::HANDLED;
                }
            }

            if (event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
            {
                for (auto &pane : panes_)
                {
                    if (pane.widget)
                        pane.widget->setScrollbarProximity(false, false);
                }
            }

            // --- Mouse wheel: route based on mouse position, not focus ---
            if (event.type == SDL_EVENT_MOUSE_WHEEL)
            {
                float fmx = 0.0f, fmy = 0.0f;
                SDL_GetMouseState(&fmx, &fmy);
                int mx = static_cast<int>(fmx) - workspaceOriginX_;
                int my = static_cast<int>(fmy) - workspaceOriginY_;
                int mouseCol = mx / cellW_;
                int mouseRow = my / cellH_;

                // Check which region the mouse is over
                if (showBottomPanel_ && mouseRow >= bottomRect_.y &&
                    mouseRow < bottomRect_.y + bottomRect_.h &&
                    mouseCol >= bottomRect_.x && mouseCol < bottomRect_.x + bottomRect_.w)
                {
                    int localRow = mouseRow - bottomRect_.y;

                    // On the tab title row, wheel scroll moves the tab strip horizontally.
                    if (localRow == 0)
                    {
                        bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
                        int tabDelta = static_cast<int>(event.wheel.x);
                        int wheelY = static_cast<int>(event.wheel.y);
                        if (tabDelta == 0 && shiftHeld && wheelY != 0)
                            tabDelta = wheelY;
                        if (tabDelta == 0 && wheelY != 0)
                            tabDelta = -wheelY; // vertical wheel fallback on tab bar

                        if (tabDelta != 0)
                        {
                            replPanel_.scrollTabBar(tabDelta * 3);
                            replPanel_.scrollPixelTabBar(tabDelta * 28);
                        }

                        return LayoutAction::HANDLED;
                    }

                    // Content body keeps existing vertical/horizontal scroll behavior.
                    bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
                    if (!shiftHeld && event.wheel.y != 0)
                        replPanel_.handleMouseWheel(static_cast<int>(event.wheel.y));

                    int hDelta = static_cast<int>(event.wheel.x);
                    if (hDelta == 0 && shiftHeld && event.wheel.y != 0)
                        hDelta = static_cast<int>(event.wheel.y);
                    if (hDelta != 0)
                        replPanel_.handleHScroll(hDelta * 3);

                    return LayoutAction::HANDLED;
                }
                else if (showDashboard_ &&
                         mouseCol >= dashboardRect_.x &&
                         mouseCol < dashboardRect_.x + dashboardRect_.w)
                {
                    dashboardPanel_.handlePixelWheel(static_cast<int>(event.wheel.y), 0, 0);
                    return LayoutAction::HANDLED;
                }
                else if (showSidebar_ && mouseCol < sidebarRect_.w &&
                         mouseRow >= sidebarRect_.y && mouseRow < sidebarRect_.y + sidebarRect_.h)
                {
                    int wy = static_cast<int>(event.wheel.y);
                    if (sidebarView_ == SidebarView::Git)
                        gitPanel_.handlePixelWheel(wy, 0, 0);
                    else
                        fileTree_.handlePixelWheel(wy, 0, 0);
                    return LayoutAction::HANDLED;
                }
                else
                {
                    bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
                    for (auto &pane : panes_)
                    {
                        const Rect &r = pane.rect;
                        if (mouseCol >= r.x && mouseCol < r.x + r.w &&
                            mouseRow >= r.y && mouseRow < r.y + r.h)
                        {
                            if (mouseRow == r.y)
                            {
                                return LayoutAction::HANDLED;
                            }
                            else
                            {
                                if (pane.widget->isNotebook())
                                {
                                    if (pane.widget->activeNotebook()->handleMouseWheel(event.wheel.y))
                                        return LayoutAction::HANDLED;
                                }
                                else if (pane.widget->isMarkdownPreview())
                                {
                                    if (event.wheel.y != 0)
                                        pane.widget->handleMarkdownPreviewWheel(event.wheel.y);
                                    return LayoutAction::HANDLED;
                                }
                                if (!shiftHeld && event.wheel.y != 0)
                                    pane.widget->handleLocalWheel(event.wheel.y);
                                int hDelta = event.wheel.x != 0 ? event.wheel.x : (shiftHeld ? event.wheel.y : 0);
                                if (hDelta != 0)
                                    pane.widget->handleLocalHScroll(hDelta * 3);
                            }
                            return LayoutAction::HANDLED;
                        }
                    }
                    return LayoutAction::HANDLED;
                }
            }

            // Route to focused region
            //
            // SPECIAL CASE: When a child process is running and waiting for stdin,
            // route keyboard events to the bottom panel's stdin input handler
            // regardless of which region has focus. This lets users type input
            // even when the editor has focus.
            if (replPanel_.isWaitingForInput())
            {
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    if (replPanel_.handleKeyDown(event))
                        return LayoutAction::HANDLED;
                }
                if (event.type == SDL_EVENT_TEXT_INPUT)
                {
                    std::string text = event.text.text;
                    replPanel_.handleTextInput(text);
                    return LayoutAction::HANDLED;
                }
            }

            switch (focus_)
            {
            case FocusRegion::Sidebar:
                if (sidebarView_ == SidebarView::Git)
                {
                    if (event.type == SDL_EVENT_KEY_DOWN)
                    {
                        if (gitPanel_.handleKeyDown(event))
                            return LayoutAction::HANDLED;
                    }
                    if (event.type == SDL_EVENT_TEXT_INPUT)
                    {
                        if (gitPanel_.isEditingCommit())
                        {
                            for (char ch : std::string(event.text.text))
                                gitPanel_.handleChar(ch);
                        }
                        return LayoutAction::HANDLED;
                    }
                    break;
                }
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    if (fileTree_.isSearchOpen() && fileTree_.handleSearchKey(event))
                        return LayoutAction::HANDLED;
                    // If file tree is in inline edit mode, route keys there first
                    if (fileTree_.isEditing())
                    {
                        auto key = event.key.key;
                        if (key == SDLK_RETURN || key == SDLK_KP_ENTER)
                        {
                            auto mode = fileTree_.editMode();
                            std::string oldPath = fileTree_.selectedFilePath();
                            std::string result = fileTree_.commitEdit();
                            if (!result.empty())
                            {
                                if (mode == FileTreePanel::EditMode::RENAME)
                                {
                                    // If the renamed file was open, close old tab and reopen
                                    activeEditor().closeTabByPath(oldPath);
                                    if (!std::filesystem::is_directory(result))
                                    {
                                        activeEditor().openFile(result);
                                        syncActivePaneContext();
                                    }
                                }
                                else if (mode == FileTreePanel::EditMode::NEW_FILE)
                                {
                                    activeEditor().openFile(result);
                                    syncActivePaneContext();
                                }
                                // NEW_FOLDER: just refresh, no tab to open
                            }
                            return LayoutAction::HANDLED;
                        }
                        if (fileTree_.handleEditKey(event))
                            return LayoutAction::HANDLED;
                    }
                    // Focused File Explorer shortcuts (when not inline-editing)
                    if (!fileTree_.isEditing())
                    {
                        const auto &k = event.key;
                        bool ctrl = (k.mod & SDL_KMOD_CTRL) != 0;
                        bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
                        bool alt = (k.mod & SDL_KMOD_ALT) != 0;

                        if (ctrl && !shift && !alt && k.key == SDLK_C)
                        {
                            fileTree_.copySelected();
                            activeEditor().setStatusMessage("Copied " + std::to_string(fileTree_.selectedFilePaths().size()) + " item(s)");
                            return LayoutAction::HANDLED;
                        }
                        if (ctrl && !shift && !alt && k.key == SDLK_X)
                        {
                            fileTree_.cutSelected();
                            activeEditor().setStatusMessage("Cut " + std::to_string(fileTree_.selectedFilePaths().size()) + " item(s)");
                            return LayoutAction::HANDLED;
                        }
                        if (ctrl && !shift && !alt && k.key == SDLK_V)
                        {
                            std::string status;
                            if (fileTree_.pasteIntoTarget(status) > 0)
                            {
                                activeEditor().setStatusMessage(status);
                                gitPanel_.refreshAsync();
                            }
                            return LayoutAction::HANDLED;
                        }
                        if (!ctrl && !shift && !alt && k.key == SDLK_F2)
                        {
                            fileTree_.startRename();
                            return LayoutAction::HANDLED;
                        }
                        if (!ctrl && !shift && !alt && k.key == SDLK_DELETE)
                        {
                            requestDeletePaths(fileTree_.selectedFilePaths());
                            return LayoutAction::HANDLED;
                        }
                        if (ctrl && !shift && !alt && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER))
                        {
                            openFileToTheSide(fileTree_.selectedFilePath());
                            return LayoutAction::HANDLED;
                        }
                        if (ctrl && alt && !shift && k.key == SDLK_R)
                        {
                            openContainingFolder(fileTree_.selectedFilePath());
                            return LayoutAction::HANDLED;
                        }
                        if (ctrl && alt && !shift && k.key == SDLK_C)
                        {
                            copyPathToClipboard(fileTree_.selectedFilePath(), false);
                            return LayoutAction::HANDLED;
                        }
                        if (ctrl && shift && alt && k.key == SDLK_C)
                        {
                            copyPathToClipboard(fileTree_.selectedFilePath(), true);
                            return LayoutAction::HANDLED;
                        }
                    }
                    if (fileTree_.handleKeyDown(event))
                        return LayoutAction::HANDLED;
                }
                if (event.type == SDL_EVENT_TEXT_INPUT)
                {
                    if (fileTree_.isSearchFocused())
                    {
                        std::string text = event.text.text;
                        fileTree_.handleSearchTextInput(text);
                        return LayoutAction::HANDLED;
                    }
                    if (fileTree_.isEditing())
                    {
                        std::string text = event.text.text;
                        fileTree_.handleEditTextInput(text);
                        return LayoutAction::HANDLED;
                    }
                }
                break;

            case FocusRegion::Editor:
            {
                if (activeEditor().isNotebook())
                {
                    if (event.type == SDL_EVENT_KEY_DOWN &&
                        activeEditor().activeNotebook()->handleKeyDown(event.key.key, event.key.mod))
                        return LayoutAction::HANDLED;
                    if (event.type == SDL_EVENT_TEXT_INPUT &&
                        activeEditor().activeNotebook()->handleTextInput(event.text.text))
                        return LayoutAction::HANDLED;
                }
                uint64_t verBefore = activeEditor().activeBufferVersion();
                auto action = activeEditor().handleEvent(event);
                // Handle close tab internally
                if (action == EditorAction::CLOSE_TAB)
                {
                    activeEditor().closeTab();
                    if (activeEditor().tabCount() == 0 && panes_.size() > 1)
                        collapseEmptyPane(activePane_);
                    else
                        syncActivePaneContext();
                    return LayoutAction::HANDLED;
                }
                // Notify only when the buffer version actually changed (for live linting + autosave)
                if (activeEditor().activeBufferVersion() != verBefore)
                    notifyBufferChanged();
                return mapEditorAction(action);
            }

            case FocusRegion::BottomPanel:
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    if (!replPanel_.usesPixelContent() &&
                        replPanel_.hasTerminalSelection() &&
                        KeymapManager::instance().matches(KeyAction::Copy, event.key))
                    {
                        return LayoutAction::COPY;
                    }
                    if (replPanel_.handleKeyDown(event))
                        return LayoutAction::HANDLED;
                }
                if (event.type == SDL_EVENT_TEXT_INPUT)
                {
                    std::string text = event.text.text;
                    replPanel_.handleTextInput(text);
                    return LayoutAction::HANDLED;
                }
                break;

            case FocusRegion::Dashboard:
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    if (dashboardPanel_.handleKeyDown(event))
                        return LayoutAction::HANDLED;
                }
                break;
            }

            return LayoutAction::NONE;
        }

        // ── Rendering ───────────────────────────────────────────────

        struct ScreenOutput
        {
            std::vector<std::vector<Cell>> cells;
            int cursorRow = -1;
            int cursorCol = -1;
        };

        const ScreenOutput &render()
        {
            auto &out = frameCache_;
            bool sizeChanged = false;
            if ((int)out.cells.size() != totalRows_)
            {
                out.cells.resize(totalRows_);
                sizeChanged = true;
            }

            for (auto &row : out.cells)
            {
                if ((int)row.size() != totalCols_)
                {
                    row.resize(totalCols_);
                    sizeChanged = true;
                }
            }

            Cell clearCell;
            clearCell.ch = U' ';
            const auto &activeT = ThemeRegistry::instance().active();
            const Color bgColor = activeT.surfaces.editorBg.withAlpha(255);
            const Color borderColor = activeT.surfaces.borderSubtle;
            clearCell.fg = activeT.text.primary;
            clearCell.bg = bgColor;
            clearCell.bold = false;
            clearCell.italic = false;
            clearCell.underline = false;
            clearCell.dirty = true;

            bool overlayActive = showGotoLine_ || findReplaceActive_ || acPopup_.isVisible() || drag_.dragging;
            if (sizeChanged || needsFullClear_ || (wasOverlayActive_ && !overlayActive))
            {
                for (auto &row : out.cells)
                    std::fill(row.begin(), row.end(), clearCell);
                needsFullClear_ = false;
            }
            wasOverlayActive_ = overlayActive;

            out.cursorRow = -1;
            out.cursorCol = -1;

            // ── Sidebar ──────────────────────────────────────────────
            if (showSidebar_)
            {
                for (int r = sidebarRect_.y; r < sidebarRect_.y + sidebarRect_.h && r < totalRows_; ++r)
                {
                    for (int c = sidebarRect_.x; c < sidebarRect_.x + sidebarRect_.w && c < totalCols_; ++c)
                    {
                        out.cells[r][c] = clearCell;
                    }
                }

                // Clear 1-cell border column (drawn as 1px pixel hairline in renderPixelChrome)
                for (int r = 0; r < totalRows_; r++)
                {
                    int borderCol = sidebarWidth_;
                    if (borderCol < totalCols_)
                    {
                        out.cells[r][borderCol].ch = U' ';
                        out.cells[r][borderCol].fg = borderColor;
                        out.cells[r][borderCol].bg = bgColor;
                        out.cells[r][borderCol].dirty = true;
                    }
                }
            }

            // ── Editor panes & split dividers ────────────────────────
            for (int i = 0; i < (int)panes_.size(); i++)
            {
                const Rect &r = panes_[i].rect;
                if (r.w <= 0 || r.h <= 0)
                    continue;
                int edCurRow = -1;
                int edCurCol = -1;
                panes_[i].widget->renderInto(out.cells, r.x, r.y, edCurRow, edCurCol);
                if (i == activePane_ && edCurRow >= 0 && focus_ == FocusRegion::Editor)
                {
                    out.cursorRow = r.y + edCurRow;
                    out.cursorCol = r.x + edCurCol;
                }
            }

            // Clear 1-cell split dividers (drawn as 1px pixel hairlines in renderPixelChrome)
            if (splitGrid_.size() == 2 && !splitGrid_[0].empty())
            {
                int hDivRow = panes_[splitGrid_[0][0]].rect.y + panes_[splitGrid_[0][0]].rect.h;
                if (hDivRow >= 0 && hDivRow < totalRows_)
                {
                    for (int c = editorRect_.x; c < editorRect_.x + editorRect_.w && c < totalCols_; c++)
                    {
                        out.cells[hDivRow][c].ch = U' ';
                        out.cells[hDivRow][c].fg = borderColor;
                        out.cells[hDivRow][c].bg = bgColor;
                        out.cells[hDivRow][c].dirty = true;
                    }
                }
            }
            for (size_t r = 0; r < splitGrid_.size(); r++)
            {
                if (splitGrid_[r].size() == 2)
                {
                    const Rect &leftR = panes_[splitGrid_[r][0]].rect;
                    int vDivCol = leftR.x + leftR.w;
                    if (vDivCol >= 0 && vDivCol < totalCols_)
                    {
                        for (int row = leftR.y; row < leftR.y + leftR.h && row < totalRows_; row++)
                        {
                            out.cells[row][vDivCol].ch = U' ';
                            out.cells[row][vDivCol].fg = borderColor;
                            out.cells[row][vDivCol].bg = bgColor;
                            out.cells[row][vDivCol].dirty = true;
                        }
                        if (splitGrid_.size() == 2 && !splitGrid_[0].empty())
                        {
                            int hDivRow = panes_[splitGrid_[0][0]].rect.y + panes_[splitGrid_[0][0]].rect.h;
                            if (hDivRow >= 0 && hDivRow < totalRows_)
                            {
                                out.cells[hDivRow][vDivCol].ch = U' ';
                                out.cells[hDivRow][vDivCol].fg = borderColor;
                                out.cells[hDivRow][vDivCol].bg = bgColor;
                                out.cells[hDivRow][vDivCol].dirty = true;
                            }
                        }
                    }
                }
            }

            // ── Bottom panel ─────────────────────────────────────────
            if (showBottomPanel_)
            {
                // Clear 1-cell horizontal border (drawn as 1px hairline in renderPixelChrome)
                int borderRow = bottomRect_.y - 1;
                if (borderRow >= 0 && borderRow < totalRows_)
                {
                    for (int c = bottomRect_.x; c < bottomRect_.x + bottomRect_.w && c < totalCols_; c++)
                    {
                        out.cells[borderRow][c].ch = U' ';
                        out.cells[borderRow][c].fg = borderColor;
                        out.cells[borderRow][c].bg = bgColor;
                        out.cells[borderRow][c].dirty = true;
                    }
                }

                // Render REPL panel content
                replPanel_.setRect(bottomRect_);
                auto panelCells = replPanel_.render();
                blitPanel(out.cells, panelCells, bottomRect_);
            }

            // ── Dashboard panel (right side) ─────────────────────────
            if (showDashboard_)
            {
                // Clear 1-cell vertical border (drawn as 1px hairline in renderPixelChrome)
                int borderCol = dashboardRect_.x - 1;
                if (borderCol >= 0 && borderCol < totalCols_)
                {
                    for (int r = 0; r < totalRows_; r++)
                    {
                        out.cells[r][borderCol].ch = U' ';
                        out.cells[r][borderCol].fg = borderColor;
                        out.cells[r][borderCol].bg = bgColor;
                        out.cells[r][borderCol].dirty = true;
                    }
                }

                dashboardPanel_.setRect(dashboardRect_);
                for (int r = dashboardRect_.y; r < dashboardRect_.y + dashboardRect_.h && r < totalRows_; ++r)
                {
                    for (int c = dashboardRect_.x; c < dashboardRect_.x + dashboardRect_.w && c < totalCols_; ++c)
                    {
                        out.cells[r][c] = clearCell;
                    }
                }
            }

            // ── Goto-line dialog overlay ─────────────────────────────
            if (showGotoLine_)
            {
                renderGotoLineDialog(out.cells);
            }
            if (showRenameDialog_)
            {
                renderTopPromptBar(out.cells, "Rename to: ", renameInput_, renameCursor_);
            }

            // ── Autocomplete popup overlay ───────────────────────────
            if (acPopup_.isVisible())
            {
                auto popup = acPopup_.render();
                if (popup.h > 0 && popup.w > 0)
                {
                    Rect ar = activeEditorRect();
                    // Adjust popup position relative to active editor rect
                    int popX = ar.x + popup.x;
                    int popY = ar.y + popup.y;

                    // Ensure popup doesn't go off screen
                    if (popY + popup.h > totalRows_)
                        popY = ar.y + popup.y - popup.h - 1; // above cursor
                    if (popX + popup.w > totalCols_)
                        popX = totalCols_ - popup.w;
                    popX = std::max(0, popX);
                    popY = std::max(0, popY);

                    for (int r = 0; r < popup.h && popY + r < totalRows_; r++)
                    {
                        for (int c = 0; c < popup.w && popX + c < totalCols_; c++)
                        {
                            if (popY + r >= 0 && popX + c >= 0)
                                out.cells[popY + r][popX + c] = popup.cells[r][c];
                        }
                    }
                }
            }

            // (Drag-and-drop split preview is rendered in pixel space in renderPixelChrome)
            if (false && drag_.dragging && drag_.targetPane >= 0 &&
                drag_.targetPane < (int)panes_.size() &&
                drag_.dropZone != DropZone::NONE &&
                drag_.dropZone != DropZone::TAB_BAR)
            {
                const Rect &tr = panes_[drag_.targetPane].rect;
                Rect pr = tr;
                switch (drag_.dropZone)
                {
                case DropZone::LEFT:
                    pr = {tr.x, tr.y, std::max(1, tr.w / 2), tr.h};
                    break;
                case DropZone::RIGHT:
                    pr = {tr.x + tr.w / 2, tr.y, std::max(1, tr.w - tr.w / 2), tr.h};
                    break;
                case DropZone::TOP:
                    pr = {tr.x, tr.y, tr.w, std::max(1, tr.h / 2)};
                    break;
                case DropZone::BOTTOM:
                    pr = {tr.x, tr.y + tr.h / 2, tr.w, std::max(1, tr.h - tr.h / 2)};
                    break;
                case DropZone::CENTER:
                    pr = tr;
                    break;
                default:
                    break;
                }

                Color tintBg = {38, 78, 148};
                Color borderFg = {110, 180, 255};

                for (int r = pr.y; r < pr.y + pr.h && r < totalRows_; r++)
                {
                    if (r < 0) continue;
                    for (int c = pr.x; c < pr.x + pr.w && c < totalCols_; c++)
                    {
                        if (c < 0) continue;
                        auto &cell = out.cells[r][c];
                        cell.bg.r = (uint8_t)((cell.bg.r + tintBg.r) / 2);
                        cell.bg.g = (uint8_t)((cell.bg.g + tintBg.g) / 2);
                        cell.bg.b = (uint8_t)((cell.bg.b + tintBg.b) / 2);
                        cell.dirty = true;
                    }
                }

                if (pr.h >= 2 && pr.w >= 2)
                {
                    int x0 = pr.x, y0 = pr.y, x1 = pr.x + pr.w - 1, y1 = pr.y + pr.h - 1;
                    for (int c = x0; c <= x1 && c < totalCols_; c++)
                    {
                        if (c < 0) continue;
                        if (y0 >= 0 && y0 < totalRows_)
                        {
                            out.cells[y0][c].ch = (c == x0) ? U'┌' : (c == x1 ? U'┐' : U'─');
                            out.cells[y0][c].fg = borderFg;
                            out.cells[y0][c].dirty = true;
                        }
                        if (y1 >= 0 && y1 < totalRows_)
                        {
                            out.cells[y1][c].ch = (c == x0) ? U'└' : (c == x1 ? U'┘' : U'─');
                            out.cells[y1][c].fg = borderFg;
                            out.cells[y1][c].dirty = true;
                        }
                    }
                    for (int r = y0 + 1; r < y1 && r < totalRows_; r++)
                    {
                        if (r < 0) continue;
                        if (x0 >= 0 && x0 < totalCols_)
                        {
                            out.cells[r][x0].ch = U'│';
                            out.cells[r][x0].fg = borderFg;
                            out.cells[r][x0].dirty = true;
                        }
                        if (x1 >= 0 && x1 < totalCols_)
                        {
                            out.cells[r][x1].ch = U'│';
                            out.cells[r][x1].fg = borderFg;
                            out.cells[r][x1].dirty = true;
                        }
                    }
                }
            }

            return out;
        }

        void renderPixelChrome(UIRenderer &ui, const PixelRect &ws, const UITheme &theme) const
        {
            if (ws.empty() || cellW_ <= 0 || cellH_ <= 0)
                return;

            ui.pushClip(ws);
            const Color lineCol = theme.surfaces.borderSubtle;
            const int leftDivX = (showSidebar_ && sidebarRect_.w > 0)
                                     ? (ws.x + sidebarRect_.w * cellW_ + cellW_ / 2)
                                     : ws.x;
            const int rightDivX = (showDashboard_ && dashboardRect_.w > 0)
                                      ? (ws.x + dashboardRect_.x * cellW_ - cellW_ / 2)
                                      : (ws.x + ws.w);

            // 1. Sidebar pixel panel / header + right hairline
            if (showSidebar_ && sidebarRect_.w > 0)
            {
                const int sbPxW = std::max(0, leftDivX - ws.x);

                if (sidebarView_ == SidebarView::Explorer)
                    fileTree_.renderPixel(ui, {ws.x, ws.y, sbPxW, ws.h}, theme);
                else
                    gitPanel_.renderPixel(ui, {ws.x, ws.y, sbPxW, ws.h}, theme);
                ui.drawHairlineV(leftDivX, ws.y, ws.h, lineCol);
            }

            // 2. Native pixel editor tab bars & split pane hairlines
            for (const auto &pane : panes_)
            {
                if (pane.rect.w <= 0 || pane.rect.h <= 0)
                    continue;
                int px = (pane.rect.x <= editorRect_.x) ? leftDivX : (ws.x + pane.rect.x * cellW_);
                int rightEdge = (pane.rect.x + pane.rect.w >= editorRect_.x + editorRect_.w)
                                    ? rightDivX
                                    : (ws.x + (pane.rect.x + pane.rect.w) * cellW_);
                int py = ws.y + pane.rect.y * cellH_;
                int pw = std::max(0, rightEdge - px);
                if (pane.widget)
                    pane.widget->renderPixelTabBar(ui, {px, py, pw, cellH_}, theme);
                if (pane.widget && pane.widget->showBreadcrumbBar())
                {
                    float msx = -1.0f, msy = -1.0f;
                    SDL_GetMouseState(&msx, &msy);
                    pane.widget->renderPixelBreadcrumbBar(ui, {px, py + cellH_, pw, cellH_}, fileTree_.rootPath(), theme,
                                                          static_cast<int>(msx), static_cast<int>(msy));
                }
                if (pane.widget)
                {
                    int topPx = pane.widget->topChromeRows() * cellH_;
                    PixelRect bodyRect{px, py + topPx, pw, std::max(0, pane.rect.h * cellH_ - topPx)};
                    if (pane.widget->isNotebook())
                    {
                        float msx = -1.0f, msy = -1.0f;
                        SDL_GetMouseState(&msx, &msy);
                        pane.widget->activeNotebook()->render(ui, bodyRect, theme,
                                                              static_cast<int>(msx), static_cast<int>(msy));
                    }
                    else if (pane.widget->isMarkdownPreview())
                    {
                        float msx = -1.0f, msy = -1.0f;
                        SDL_GetMouseState(&msx, &msy);
                        pane.widget->renderMarkdownPreview(ui, bodyRect, theme,
                                                           static_cast<int>(msx), static_cast<int>(msy));
                    }
                    else
                        pane.widget->renderPixelScrollbars(ui, bodyRect, theme);
                }
            }

            if (splitGrid_.size() == 2 && !splitGrid_[0].empty())
            {
                int hDivRow = panes_[splitGrid_[0][0]].rect.y + panes_[splitGrid_[0][0]].rect.h;
                int divY = ws.y + hDivRow * cellH_ + cellH_ / 2;
                ui.drawHairlineH(leftDivX, divY, std::max(0, rightDivX - leftDivX), lineCol);
            }
            for (size_t r = 0; r < splitGrid_.size(); r++)
            {
                if (splitGrid_[r].size() == 2)
                {
                    const Rect &leftR = panes_[splitGrid_[r][0]].rect;
                    int divX = ws.x + (leftR.x + leftR.w) * cellW_ + cellW_ / 2;
                    ui.drawHairlineV(divX, ws.y + leftR.y * cellH_, leftR.h * cellH_, lineCol);
                }
            }

            // 3. Bottom Panel hairline + native pixel tab strip + pixel sub-tab content
            if (showBottomPanel_ && bottomRect_.w > 0 && bottomRect_.h > 0)
            {
                int bx = leftDivX;
                int by = ws.y + bottomRect_.y * cellH_;
                int bw = std::max(0, rightDivX - leftDivX);
                int bh = bottomRect_.h * cellH_;
                int divY = ws.y + (bottomRect_.y - 1) * cellH_ + cellH_ / 2;
                ui.drawHairlineH(bx, divY, bw, lineCol);
                replPanel_.renderPixelTabBar(ui, {bx, by, bw, cellH_}, theme);
                PixelRect bottomBody{bx, by + cellH_, bw, std::max(0, bh - cellH_)};
                if (replPanel_.usesPixelContent())
                    replPanel_.renderPixelContent(ui, bottomBody, theme);
                else
                    replPanel_.renderPixelTerminalChrome(ui, bottomBody, theme, cellW_, cellH_);
            }

            // 4. Dashboard / Inspector left hairline + native pixel panel
            if (showDashboard_ && dashboardRect_.w > 0)
            {
                int dbPxX = rightDivX;
                int dbPxW = std::max(0, (ws.x + ws.w) - rightDivX);

                dashboardPanel_.renderPixel(ui, {dbPxX, ws.y, dbPxW, ws.h}, theme);
                ui.drawHairlineV(rightDivX, ws.y, ws.h, lineCol);
            }

            // 4b. Fill any sub-cell remainder pixels on right/bottom edges of canvas
            {
                const int canvasRightX = ws.x + totalCols_ * cellW_;
                const int rightRemW = rightDivX - canvasRightX;
                if (rightRemW > 0)
                {
                    int edTopY = ws.y + editorRect_.y * cellH_ + cellH_;
                    int botTopY = (showBottomPanel_ && bottomRect_.w > 0) ? (ws.y + bottomRect_.y * cellH_) : (ws.y + ws.h);
                    if (botTopY > edTopY)
                        ui.fillSurface({canvasRightX, edTopY, rightRemW, botTopY - edTopY}, theme.surfaces.editorBg);
                    if (showBottomPanel_ && bottomRect_.w > 0 && ws.y + ws.h > botTopY + cellH_)
                        ui.fillSurface({canvasRightX, botTopY + cellH_, rightRemW, (ws.y + ws.h) - (botTopY + cellH_)}, theme.surfaces.terminalBg);
                }
                const int canvasBotY = ws.y + totalRows_ * cellH_;
                const int botRemH = (ws.y + ws.h) - canvasBotY;
                if (botRemH > 0 && rightDivX > leftDivX)
                {
                    Color botFill = (showBottomPanel_ && bottomRect_.w > 0) ? theme.surfaces.terminalBg : theme.surfaces.editorBg;
                    ui.fillSurface({leftDivX, canvasBotY, rightDivX - leftDivX, botRemH}, botFill);
                }
            }

            // 5. Pixel Find/Replace floating card (below tab bar)
            if (findReplaceActive_)
            {
                renderPixelFindReplace(ui, ws, theme);
            }

            // 6. Drag-and-drop split docking preview (pixel rounded overlay)
            if (drag_.dragging && drag_.targetPane >= 0 &&
                drag_.targetPane < (int)panes_.size() &&
                drag_.dropZone != DropZone::NONE &&
                drag_.dropZone != DropZone::TAB_BAR)
            {
                const Rect &tr = panes_[drag_.targetPane].rect;
                Rect pr = tr;
                switch (drag_.dropZone)
                {
                case DropZone::LEFT:   pr = {tr.x, tr.y, std::max(1, tr.w / 2), tr.h}; break;
                case DropZone::RIGHT:  pr = {tr.x + tr.w / 2, tr.y, std::max(1, tr.w - tr.w / 2), tr.h}; break;
                case DropZone::TOP:    pr = {tr.x, tr.y, tr.w, std::max(1, tr.h / 2)}; break;
                case DropZone::BOTTOM: pr = {tr.x, tr.y + tr.h / 2, tr.w, std::max(1, tr.h - tr.h / 2)}; break;
                case DropZone::CENTER: pr = tr; break;
                default: break;
                }
                PixelRect dropPx{ws.x + pr.x * cellW_ + 3, ws.y + pr.y * cellH_ + 3,
                                 std::max(12, pr.w * cellW_ - 6), std::max(12, pr.h * cellH_ - 6)};
                ui.fillRoundedRect(dropPx, 8.0f, theme.text.accent.withAlpha(38));
                ui.strokeRoundedRect(dropPx, 8.0f, theme.text.accent.withAlpha(180), 1.5f);
            }

            // 7. Git Panel floating popup menu (actions dropdown / context menu)
            if (showSidebar_ && sidebarView_ == SidebarView::Git && gitPanel_.isMenuOpen())
            {
                gitPanel_.renderPixelOverlay(ui, ws, theme);
            }

            // 8. File Explorer floating glassmorphic context menu
            if (fileContextMenu_.isOpen())
            {
                fileContextMenu_.render(ui, ws, theme, true);
            }

            // 9. Confirmation modal (Delete / Unsaved Close / Unsaved Exit)
            if (confirmModal_.isOpen())
            {
                confirmModal_.render(ui, ws, theme, true);
            }

            // 10. Task / Run With picker modal
            if (taskPicker_.isOpen())
            {
                taskPicker_.render(ui, ws, theme);
            }

            ui.popClip();
        }

        void executeFileCommand(const std::string &cmd)
        {
            executeFileCommandImpl(cmd);
        }

        // ── Accessors ───────────────────────────────────────────────

        EditorWidget &activeEditor()
        {
            if (activePane_ < 0 || activePane_ >= (int)panes_.size())
                activePane_ = 0;
            return *panes_[activePane_].widget;
        }
        const EditorWidget &activeEditor() const
        {
            int idx = (activePane_ >= 0 && activePane_ < (int)panes_.size()) ? activePane_ : 0;
            return *panes_[idx].widget;
        }
        Rect activeEditorRect() const
        {
            if (activePane_ >= 0 && activePane_ < (int)panes_.size())
                return panes_[activePane_].rect;
            return editorRect_;
        }
        EditorWidget &editor() { return activeEditor(); }
        const EditorWidget &editor() const { return activeEditor(); }
        void attachLanguageSystemsForActiveTab()
        {
            const TextBuffer *buf = activeEditor().activeBuffer();
            if (!buf || buf->filePath().empty())
                return;
            const std::string &path = buf->filePath();
            const LanguageConfig *lang = langRegistry_.detectByPath(path);
            if (!lang)
                return;

            bool hasTs = false;
            if (EditorView *view = activeEditor().activeViewMut())
            {
                if (!view->treeSitterDoc() || !view->treeSitterDoc()->isAttached())
                {
                    if (const TsLanguageHandle *tsLang = tsLoader_.getOrLoad(*lang))
                        view->attachTreeSitter(tsLang);
                }
                if (const TsDocument *tsDoc = view->treeSitterDoc(); tsDoc && tsDoc->isAttached())
                {
                    hasTs = true;
                    effects_.codeFolding.setRegionsFromRanges(*buf, tsDoc->queryFoldRanges());
                }
                else
                {
                    effects_.codeFolding.scanRegions(*buf);
                }
            }

            if (!lang->lsp.command.empty() && lspLastSyncedVersion_.find(path) == lspLastSyncedVersion_.end())
            {
                std::string resolvedExe = toolManager_.resolveTool(lang->lsp.command[0]);
                if (!resolvedExe.empty())
                {
                    LanguageConfig resolvedCfg = *lang;
                    resolvedCfg.lsp.command[0] = resolvedExe;
                    if (LspClient *client = lspManager_.clientForFile(resolvedCfg, path, fileTree_.rootPath()))
                    {
                        int docVer = ++lspDocVersions_[path];
                        lspLastSyncedVersion_[path] = buf->version();
                        lspObservedVersion_[path] = buf->version();
                        client->didOpen(LspClient::pathToFileUri(path), lang->id, docVer, buf->snapshot());
                        requestLspInlayHints(client, path, buf);
                    }
                }
                else if (lang->id != "xell" && !toolManager_.isDismissed(lang->id) &&
                         ToolManager::canInstall(*lang) && !toolManager_.isInstalling() && !confirmModal_.isOpen())
                {
                    LanguageConfig langCopy = *lang;
                    std::string exeName = lang->lsp.command[0];
                    bool needGrammar = !lang->treeSitter.grammar.empty() && !hasTs;
                    std::string scriptPath = resolveAssetPath("../scripts/build_ts_grammars.sh");
                    confirmModal_.open(
                        "Missing " + lang->name + " Tools",
                        lang->name + " tools (" + exeName + ") were not found on PATH.\nInstall into " +
                            toolManager_.toolsDir() + "?",
                        "Install", false,
                        [this, langCopy, exeName, scriptPath, needGrammar]()
                        {
                            if (toolManager_.startInstall(langCopy, exeName, scriptPath, needGrammar))
                                activeEditor().setStatusMessage("Installing " + langCopy.name + " tools (" + exeName + ")...");
                            else
                                activeEditor().setStatusMessage("No supported installer found for " + exeName);
                        },
                        "Close",
                        [this, langId = lang->id]()
                        {
                            toolManager_.setDismissed(langId, true);
                        });
                }
            }
        }

        void openLinkTarget(const std::string &target, const std::string &baseFilePath)
        {
            if (target.empty())
                return;
            if (target.rfind("http://", 0) == 0 || target.rfind("https://", 0) == 0 || target.rfind("mailto:", 0) == 0)
            {
                SDL_OpenURL(target.c_str());
                activeEditor().setStatusMessage("Opened link: " + target);
                return;
            }
            if (target[0] == '#')
            {
                // Jump to matching markdown heading in current buffer
                if (const TextBuffer *buf = activeEditor().activeBuffer())
                {
                    std::string slug = target.substr(1);
                    for (char &c : slug)
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    for (int r = 0; r < buf->lineCount(); ++r)
                    {
                        std::string ln = buf->getLine(r);
                        size_t h = 0;
                        while (h < ln.size() && ln[h] == '#')
                            ++h;
                        if (h == 0 || h >= ln.size())
                            continue;
                        std::string norm;
                        for (size_t i = h; i < ln.size(); ++i)
                        {
                            unsigned char ch = static_cast<unsigned char>(ln[i]);
                            if (std::isalnum(ch))
                                norm.push_back(static_cast<char>(std::tolower(ch)));
                            else if ((ch == ' ' || ch == '-' || ch == '_') && (norm.empty() || norm.back() != '-'))
                                norm.push_back('-');
                        }
                        while (!norm.empty() && norm.back() == '-')
                            norm.pop_back();
                        if (norm == slug)
                        {
                            activeEditor().goToLine(r);
                            return;
                        }
                    }
                }
                activeEditor().setStatusMessage("Heading not found: " + target);
                return;
            }

            std::string pathPart = target;
            if (pathPart.rfind("file://", 0) == 0)
                pathPart = pathPart.substr(7);

            int jumpLine = -1;
            if (auto hashPos = pathPart.find('#'); hashPos != std::string::npos)
            {
                std::string frag = pathPart.substr(hashPos + 1);
                pathPart = pathPart.substr(0, hashPos);
                if (!frag.empty() && (frag[0] == 'L' || frag[0] == 'l'))
                    frag = frag.substr(1);
                try { if (!frag.empty()) jumpLine = std::stoi(frag); } catch (...) {}
            }

            namespace fs = std::filesystem;
            std::error_code ec;
            fs::path p(pathPart);
            if (p.is_relative())
            {
                fs::path candidate;
                if (!baseFilePath.empty())
                {
                    candidate = fs::path(baseFilePath).parent_path() / p;
                    if (fs::exists(candidate, ec))
                        p = candidate;
                }
                if (!fs::exists(p, ec) && !fileTree_.rootPath().empty())
                {
                    candidate = fs::path(fileTree_.rootPath()) / p;
                    if (fs::exists(candidate, ec))
                        p = candidate;
                }
            }
            if (fs::exists(p, ec) && !fs::is_directory(p, ec))
            {
                openFile(fs::weakly_canonical(p, ec).string());
                if (jumpLine > 0)
                    activeEditor().goToLine(jumpLine - 1);
            }
            else
            {
                activeEditor().setStatusMessage("Link target not found: " + target);
            }
        }

        void openFile(const std::string &path)
        {
            activeEditor().openFile(path);
            syncActivePaneContext();
            if (!path.empty())
            {
                configManager_.addRecentFile(path);
                configManager_.save();
            }
        }
        int paneCount() const { return (int)panes_.size(); }
        int activePaneIndex() const { return activePane_; }
        const std::vector<std::vector<int>> &splitGrid() const { return splitGrid_; }
        Rect paneRect(int idx) const
        {
            if (idx >= 0 && idx < (int)panes_.size())
                return panes_[idx].rect;
            return {0, 0, 0, 0};
        }

        int splitPane(int targetPane, DropZone zone)
        {
            int dest = splitOrAttachPane(targetPane, zone);
            recalcLayout();
            return dest;
        }
        FileTreePanel &fileTree() { return fileTree_; }
        REPLPanel &replPanel() { return replPanel_; }
        GitPanel &gitPanel() { return gitPanel_; }
        GitEngine &gitEngine() { return gitEngine_; }
        VisualEffects &effects() { return effects_; }
        ConfigManager &configManager() { return configManager_; }
        const ThemeData &theme() const { return theme_; }

        // ── Clipboard interface (called by main loop) ───────────────

        std::string getClipboardText() const
        {
            if (focus_ == FocusRegion::BottomPanel && replPanel_.hasTerminalSelection())
                return replPanel_.getTerminalSelectedText();
            return activeEditor().getClipboardText();
        }
        void pasteText(const std::string &text) { activeEditor().pasteText(text); }
        void cut() { activeEditor().cut(); }

        // ── Bottom tab bar click handler ────────────────────────────

        void handleBottomTabClick(int localCol)
        {
            replPanel_.handleTabBarClick(localCol);
        }

        // ── Live linting (on buffer content via stdin) ──────────────

        void runLintOnBuffer()
        {
            if (activeEditor().activeTabIndex() < 0)
            {
                replPanel_.setDiagnosticLines({});
                dashboardPanel_.loadSymbols("", "");
                return;
            }

            // Only lint Xell files
            std::string filePath = activeEditor().getCurrentFilePath();
            if (!filePath.empty())
            {
                std::string ext = std::filesystem::path(filePath).extension().string();
                if (ext != ".xel" && ext != ".xell" && ext != ".nxel" &&
                    ext != ".xesy" && ext != ".xell_meta")
                {
                    replPanel_.setDiagnosticLines({});
                    dashboardPanel_.loadSymbols("", "");
                    return;
                }
            }

            // Get full buffer content from editor (unsaved, in-memory)
            std::string fullContent = activeEditor().getFullBufferText();
            if (fullContent.empty())
            {
                replPanel_.setDiagnosticLines({});
                dashboardPanel_.loadSymbols("", "");
                return;
            }

            // Skip if content hasn't changed since the last completed lint
            if (fullContent == lastLintedContent_)
                return;
            // If a lint is currently running, coalesce to the latest content.
            if (lintInFlight_)
            {
                pendingLintContent_ = fullContent;
                pendingLintFilePath_ = filePath;
                hasPendingLint_ = true;
                return;
            }

            startLintWorker(fullContent, filePath);
        }

        void notifyLspDidSave(const std::string &path)
        {
            if (path.empty())
                return;
            const LanguageConfig *lang = langRegistry_.detectByPath(path);
            if (!lang || lang->lsp.command.empty())
                return;
            if (LspClient *client = lspManager_.findClientForFile(*lang, path, fileTree_.rootPath()))
            {
                if (const TextBuffer *buf = activeEditor().activeBuffer())
                    client->didSave(LspClient::pathToFileUri(path), buf->snapshot());
            }
        }

        void notifyLspDidClose(const std::string &path)
        {
            if (path.empty())
                return;
            lspDocVersions_.erase(path);
            lspLastSyncedVersion_.erase(path);
            lspObservedVersion_.erase(path);
            lspPendingEditTime_.erase(path);
            const LanguageConfig *lang = langRegistry_.detectByPath(path);
            if (!lang || lang->lsp.command.empty())
                return;
            if (LspClient *client = lspManager_.findClientForFile(*lang, path, fileTree_.rootPath()))
                client->didClose(LspClient::pathToFileUri(path));
        }

        void requestLspInlayHints(LspClient *client, const std::string &path, const TextBuffer *buf)
        {
            if (!client || !buf)
                return;
            int endLine = std::max(0, buf->lineCount() - 1);
            client->requestInlayHints(
                LspClient::pathToFileUri(path), 0, endLine,
                [this, path](const std::vector<LspInlayHint> &hints)
                {
                    const TextBuffer *curBuf = activeEditor().activeBuffer();
                    if (!curBuf || curBuf->filePath() != path)
                        return;
                    std::unordered_map<int, std::string> byLine;
                    for (const auto &h : hints)
                    {
                        auto &s = byLine[h.position.line];
                        if (!s.empty())
                            s += " ";
                        s += h.label;
                    }
                    if (EditorView *view = activeEditor().activeViewMut())
                        view->setInlayHints(std::move(byLine));
                });
        }

        void openRenameDialog()
        {
            const TextBuffer *buf = activeEditor().activeBuffer();
            const EditorView *view = activeEditor().activeView();
            if (!buf || !view)
                return;
            BufferPos cur = view->cursor();
            const std::string &line = buf->getLine(cur.row);
            int s = cur.col;
            int e = cur.col;
            auto isId = [](char c) {
                return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
            };
            while (s > 0 && isId(line[s - 1])) s--;
            while (e < static_cast<int>(line.size()) && isId(line[e])) e++;
            renameInput_ = (e > s) ? line.substr(s, e - s) : "";
            renameCursor_ = static_cast<int>(renameInput_.size());
            showRenameDialog_ = true;
        }

        void requestLspRename(const std::string &newName)
        {
            const TextBuffer *buf = activeEditor().activeBuffer();
            const EditorView *view = activeEditor().activeView();
            if (!buf || !view || newName.empty())
                return;
            const LanguageConfig *lang = langRegistry_.detectByPath(buf->filePath());
            if (!lang || lang->lsp.command.empty())
                return;
            LspClient *client = lspManager_.findClientForFile(*lang, buf->filePath(), fileTree_.rootPath());
            if (!client)
                return;
            BufferPos cur = view->cursor();
            client->requestRename(
                LspClient::pathToFileUri(buf->filePath()), cur.row, cur.col, newName,
                [this](const LspWorkspaceEdits &edits)
                {
                    if (edits.empty())
                    {
                        activeEditor().setStatusMessage("No rename edits returned");
                        return;
                    }
                    applyLspWorkspaceEdits(edits);
                });
        }

        void applyLspWorkspaceEdits(const LspWorkspaceEdits &edits)
        {
            int totalEdits = 0;
            for (const auto &[uri, list] : edits)
            {
                std::string targetPath = LspClient::fileUriToPath(uri);
                if (targetPath.empty())
                    continue;
                openFile(targetPath);
                TextBuffer *buf = activeEditor().activeBufferMut();
                if (!buf || buf->filePath() != targetPath)
                    continue;

                // Apply in reverse order so earlier line/col positions stay valid
                std::vector<LspTextEdit> sorted = list;
                std::sort(sorted.begin(), sorted.end(), [](const LspTextEdit &a, const LspTextEdit &b) {
                    if (a.range.start.line != b.range.start.line)
                        return a.range.start.line > b.range.start.line;
                    return a.range.start.character > b.range.start.character;
                });
                for (const auto &ed : sorted)
                {
                    buf->replaceRange({ed.range.start.line, ed.range.start.character},
                                      {ed.range.end.line, ed.range.end.character},
                                      ed.newText);
                    totalEdits++;
                }
            }
            activeEditor().setStatusMessage("Renamed (" + std::to_string(totalEdits) + " edit(s))");
        }

        void requestLspGotoDefinition()
        {
            const TextBuffer *buf = activeEditor().activeBuffer();
            const EditorView *view = activeEditor().activeView();
            if (!buf || !view)
                return;
            const LanguageConfig *lang = langRegistry_.detectByPath(buf->filePath());
            if (!lang || lang->lsp.command.empty())
                return;
            LspClient *client = lspManager_.findClientForFile(*lang, buf->filePath(), fileTree_.rootPath());
            if (!client)
                return;
            BufferPos cur = view->cursor();
            client->requestDefinition(
                LspClient::pathToFileUri(buf->filePath()), cur.row, cur.col,
                [this](const std::vector<LspLocation> &locs)
                {
                    if (locs.empty())
                    {
                        activeEditor().setStatusMessage("No definition found");
                        return;
                    }
                    std::string targetPath = LspClient::fileUriToPath(locs[0].uri);
                    if (!targetPath.empty())
                    {
                        openFile(targetPath);
                        activeEditor().goToLine(locs[0].range.start.line);
                    }
                });
        }

        void requestLspHover()
        {
            const TextBuffer *buf = activeEditor().activeBuffer();
            const EditorView *view = activeEditor().activeView();
            if (!buf || !view)
                return;
            const LanguageConfig *lang = langRegistry_.detectByPath(buf->filePath());
            if (!lang || lang->lsp.command.empty())
                return;
            LspClient *client = lspManager_.findClientForFile(*lang, buf->filePath(), fileTree_.rootPath());
            if (!client)
                return;
            BufferPos cur = view->cursor();
            client->requestHover(
                LspClient::pathToFileUri(buf->filePath()), cur.row, cur.col,
                [this](const LspHoverResult &hover)
                {
                    if (!hover.valid)
                        return;
                    std::string singleLine = hover.contents;
                    for (char &c : singleLine)
                        if (c == '\n' || c == '\r') c = ' ';
                    if (singleLine.size() > 120)
                        singleLine.resize(117), singleLine += "...";
                    activeEditor().setStatusMessage(singleLine);
                });
        }

        void requestLspReferences()
        {
            const TextBuffer *buf = activeEditor().activeBuffer();
            const EditorView *view = activeEditor().activeView();
            if (!buf || !view)
                return;
            const LanguageConfig *lang = langRegistry_.detectByPath(buf->filePath());
            if (!lang || lang->lsp.command.empty())
                return;
            LspClient *client = lspManager_.findClientForFile(*lang, buf->filePath(), fileTree_.rootPath());
            if (!client)
                return;
            BufferPos cur = view->cursor();
            client->requestReferences(
                LspClient::pathToFileUri(buf->filePath()), cur.row, cur.col,
                [this](const std::vector<LspLocation> &locs)
                {
                    std::vector<std::string> lines;
                    for (const auto &l : locs)
                    {
                        lines.push_back(LspClient::fileUriToPath(l.uri) + ":" +
                                        std::to_string(l.range.start.line + 1) + ":" +
                                        std::to_string(l.range.start.character + 1));
                    }
                    replPanel_.setDiagnosticLines(lines);
                    activeEditor().setStatusMessage(std::to_string(locs.size()) + " reference(s) found");
                });
        }

        void formatActiveDocument()
        {
            const TextBuffer *buf = activeEditor().activeBuffer();
            if (!buf)
                return;
            const std::string &path = buf->filePath();
            const LanguageConfig *lang = langRegistry_.detectByPath(path);
            if (!lang || lang->formatter.command.empty())
            {
                activeEditor().setStatusMessage("No formatter configured for this file type");
                return;
            }
            if (formatter_.startFormat(*lang, path, buf->getText()))
                activeEditor().setStatusMessage("Formatting with " + lang->formatter.command[0] + "...");
        }

        void startLintWorker(const std::string &fullContent, const std::string &filePath)
        {
            lintInFlight_ = true;
            lintInFlightContent_ = fullContent;

            std::string xellBin = findXellBinary();
            lintFuture_ = std::async(std::launch::async, [xellBin, fullContent, filePath]()
                                     {
                int exitCode = 0;
                std::string symbolsJson;
                std::string diagnosticOutput;
                std::string cmd = "\"" + xellBin + "\" --check-symbols";
                if (!filePath.empty())
                {
                    auto dir = std::filesystem::path(filePath).parent_path().string();
                    if (!dir.empty())
                        cmd = "cd \"" + dir + "\" && " + cmd;
                }
                captureCommandSplitOutput(
                    cmd, fullContent, exitCode,
                    symbolsJson, diagnosticOutput);

                return LintWorkerResult{exitCode, std::move(symbolsJson), std::move(diagnosticOutput), filePath, fullContent}; });
        }

        bool pollLintWorker()
        {
            if (!lintInFlight_ || !lintFuture_.valid())
                return false;

            if (lintFuture_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
                return false;

            LintWorkerResult result = lintFuture_.get();
            lintInFlight_ = false;
            lastLintedContent_ = result.content;

            applyLintResult(result.exitCode, result.symbolsJson, result.diagnosticOutput, result.filePath);

            // If edits happened while lint was running, immediately launch latest request.
            if (hasPendingLint_)
            {
                hasPendingLint_ = false;
                if (!pendingLintContent_.empty() && pendingLintContent_ != lastLintedContent_)
                    startLintWorker(pendingLintContent_, pendingLintFilePath_);

                pendingLintContent_.clear();
                pendingLintFilePath_.clear();
            }
            return true;
        }

        void applyLintResult(int exitCode,
                             const std::string &symbolsJson,
                             const std::string &diagnosticOutput,
                             const std::string &filePath)
        {
            // Feed AST symbols to autocomplete DB
            if (!symbolsJson.empty())
            {
                acDB_.loadASTSymbols(symbolsJson);
                // Also feed to Variables tab for static symbol display
                replPanel_.loadStaticSymbols(symbolsJson, filePath);
                // Also feed to Dashboard panel for code structure view
                dashboardPanel_.loadSymbols(symbolsJson, filePath);
            }

            // Parse output into diagnostic lines
            std::vector<std::string> lines;
            if (!diagnosticOutput.empty())
            {
                std::string line;
                for (char c : diagnosticOutput)
                {
                    if (c == '\n')
                    {
                        if (!line.empty())
                            lines.push_back(line);
                        line.clear();
                    }
                    else
                    {
                        line += c;
                    }
                }
                if (!line.empty())
                    lines.push_back(line);
            }

            if (exitCode == 0 && lines.empty())
            {
                lines.push_back("No errors found ✓");
                hasErrors_ = false;
                errorCount_ = 0;
                warningCount_ = 0;
            }
            else
            {
                hasErrors_ = !lines.empty();
                int errs = 0, warns = 0;
                for (const auto &dl : lines)
                {
                    if (dl.find("warning") != std::string::npos || dl.find("Warning") != std::string::npos)
                        warns++;
                    else
                        errs++;
                }
                errorCount_ = errs;
                warningCount_ = warns;
            }

            replPanel_.setDiagnosticLines(lines);

            // Parse diagnostic line numbers for inline markers
            std::unordered_map<int, int> diagMap;
            for (auto &dl : lines)
            {
                int lineNum = -1;
                int severity = 0;

                size_t firstColon = dl.find(':');
                if (firstColon != std::string::npos && firstColon + 1 < dl.size())
                {
                    size_t secondColon = dl.find(':', firstColon + 1);
                    if (secondColon != std::string::npos)
                    {
                        std::string numStr = dl.substr(firstColon + 1, secondColon - firstColon - 1);
                        try
                        {
                            lineNum = std::stoi(numStr) - 1;
                        }
                        catch (...)
                        {
                        }
                    }
                }
                if (lineNum < 0)
                {
                    size_t pos = dl.find("Line ");
                    if (pos == std::string::npos)
                        pos = dl.find("line ");
                    if (pos != std::string::npos)
                    {
                        size_t start = pos + 5;
                        std::string numStr;
                        while (start < dl.size() && isdigit(dl[start]))
                            numStr += dl[start++];
                        if (!numStr.empty())
                        {
                            try
                            {
                                lineNum = std::stoi(numStr) - 1;
                            }
                            catch (...)
                            {
                            }
                        }
                    }
                }

                if (lineNum >= 0)
                {
                    if (dl.find("warning") != std::string::npos || dl.find("WARNING") != std::string::npos)
                        severity = 1;
                    diagMap[lineNum] = severity;
                }
            }

            if (!diagMap.empty())
            {
                activeEditor().setEditorDiagnostics(diagMap);
                auto [dx, dy] = editorLineToPixel(diagMap.begin()->first, 0);
                emitExtensionEvent({IdeExtensionEvent::Type::DiagnosticRaised, dx, dy, false});
            }
            else
                activeEditor().clearEditorDiagnostics();
        }

        // ── Dynamic linting (on save) ────────────────────────────────

        void runLintOnCurrentFile()
        {
            if (activeEditor().activeTabIndex() < 0)
                return;

            auto info = activeEditor().getStatusInfo();
            std::string filePath;
            // Get the active file path from editor tabs
            if (activeEditor().activeTabIndex() >= 0 && activeEditor().activeTabIndex() < activeEditor().tabCount())
            {
                // We need access to the file path — let's use getCurrentFilePath
                filePath = activeEditor().getCurrentFilePath();
            }

            if (filePath.empty() || !std::filesystem::exists(filePath))
                return;

            // Only lint .xel files
            std::string ext = std::filesystem::path(filePath).extension().string();
            if (ext != ".xel" && ext != ".xell" && ext != ".nxel" &&
                ext != ".xesy" && ext != ".xell_meta")
                return;

            // Use the shared findXellBinary from repl_panel.hpp
            std::string xellBin = findXellBinary();

            // Run xell --check <file> and capture output
            std::string cmd = xellBin + " --check \"" + filePath + "\"";
            int exitCode = 0;
            std::string output = captureCommand(cmd, exitCode);

            // Parse output into diagnostic lines
            std::vector<std::string> lines;
            if (!output.empty())
            {
                std::string line;
                for (char c : output)
                {
                    if (c == '\n')
                    {
                        if (!line.empty())
                            lines.push_back(line);
                        line.clear();
                    }
                    else
                    {
                        line += c;
                    }
                }
                if (!line.empty())
                    lines.push_back(line);
            }

            if (exitCode == 0 && lines.empty())
            {
                lines.push_back("No errors found ✓");
            }

            replPanel_.setDiagnosticLines(lines);

            // Parse diagnostic line numbers for inline markers
            // Format: "filename:line:col: error: message" or "Line N: ..."
            std::unordered_map<int, int> diagMap; // line (0-based) → severity
            for (auto &dl : lines)
            {
                // Try pattern: "filename:LINE:COL: error/warning: msg"
                // or "Line LINE: ..."
                int lineNum = -1;
                int severity = 0; // 0=error, 1=warning

                // Pattern 1: "something:N:N: error:"
                size_t firstColon = dl.find(':');
                if (firstColon != std::string::npos && firstColon + 1 < dl.size())
                {
                    size_t secondColon = dl.find(':', firstColon + 1);
                    if (secondColon != std::string::npos)
                    {
                        std::string numStr = dl.substr(firstColon + 1, secondColon - firstColon - 1);
                        try
                        {
                            lineNum = std::stoi(numStr) - 1; // convert to 0-based
                        }
                        catch (...)
                        {
                        }
                    }
                }

                // Pattern 2: "Line N:" or "line N:"
                if (lineNum < 0)
                {
                    size_t pos = dl.find("Line ");
                    if (pos == std::string::npos)
                        pos = dl.find("line ");
                    if (pos != std::string::npos)
                    {
                        size_t start = pos + 5;
                        std::string numStr;
                        while (start < dl.size() && isdigit(dl[start]))
                            numStr += dl[start++];
                        if (!numStr.empty())
                        {
                            try
                            {
                                lineNum = std::stoi(numStr) - 1;
                            }
                            catch (...)
                            {
                            }
                        }
                    }
                }

                if (lineNum >= 0)
                {
                    if (dl.find("warning") != std::string::npos)
                        severity = 1;
                    diagMap[lineNum] = severity;
                }
            }

            if (!diagMap.empty())
            {
                activeEditor().setEditorDiagnostics(diagMap);
                auto [dx, dy] = editorLineToPixel(diagMap.begin()->first, 0);
                emitExtensionEvent({IdeExtensionEvent::Type::DiagnosticRaised, dx, dy, false});
            }
            else
                activeEditor().clearEditorDiagnostics();

            // Auto-show DIAGNOSTICS tab if there are errors
            if (exitCode != 0 && !lines.empty())
            {
                replPanel_.setActiveTab(BottomTab::DIAGNOSTICS);
                if (!showBottomPanel_)
                    toggleBottomPanel();
                activeEditor().setStatusMessage("⚠ " + std::to_string(lines.size()) + " diagnostic(s)");
            }
            else
            {
                activeEditor().setStatusMessage("✓ No lint errors");
            }
        }

    private:
        const ThemeData &theme_;
        std::vector<std::vector<int>> splitGrid_; // max 2 rows, max 2 cols per row (<= 4 panes)
        std::vector<EditorPane> panes_;
        int activePane_ = 0;
        float splitRowRatio_ = 0.5f;
        float splitColRatio_ = 0.5f;
        bool resizingSplitV_ = false;
        bool resizingSplitH_ = false;
        DragState drag_;
        FileTreePanel fileTree_;
        REPLPanel replPanel_;
        DashboardPanel dashboardPanel_;
        GitPanel gitPanel_;
        GitEngine gitEngine_;
        VisualEffects effects_;
        ConfigManager configManager_;

        int totalCols_ = 80;
        int totalRows_ = 24;
        int cellW_ = 8;  // pixel width of one cell
        int cellH_ = 16; // pixel height of one cell
        int workspaceOriginX_ = 0;
        int workspaceOriginY_ = 0;
        enum class CursorShape
        {
            Arrow,
            IBeam,
            Hand,
            Grab,
            ResizeEW,
            ResizeNS
        };
        SDL_Cursor *ibeamCursor_ = nullptr;
        SDL_Cursor *arrowCursor_ = nullptr;
        SDL_Cursor *handCursor_ = nullptr;
        SDL_Cursor *grabCursor_ = nullptr;
        SDL_Cursor *resizeEWCursor_ = nullptr;
        SDL_Cursor *resizeNSCursor_ = nullptr;
        CursorShape cursorShape_ = CursorShape::Arrow;

        void setCursorShape(CursorShape shape)
        {
            if (shape == cursorShape_)
                return;
            if (!arrowCursor_)
                arrowCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
            if (!ibeamCursor_)
                ibeamCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
            if (!handCursor_)
                handCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
            if (!grabCursor_)
                grabCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_MOVE);
            if (!resizeEWCursor_)
                resizeEWCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
            if (!resizeNSCursor_)
                resizeNSCursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);

            SDL_Cursor *target = arrowCursor_;
            if (shape == CursorShape::IBeam)
                target = ibeamCursor_;
            else if (shape == CursorShape::Hand)
                target = handCursor_;
            else if (shape == CursorShape::Grab)
                target = grabCursor_;
            else if (shape == CursorShape::ResizeEW)
                target = resizeEWCursor_;
            else if (shape == CursorShape::ResizeNS)
                target = resizeNSCursor_;
            if (target)
                SDL_SetCursor(target);
            cursorShape_ = shape;
        }

        public:
        void tickNotebooks()
        {
            for (auto &pane : panes_)
            {
                if (pane.widget)
                    pane.widget->tickAllNotebooks();
            }
        }

        bool anyNotebookAnimating() const
        {
            for (const auto &pane : panes_)
            {
                if (pane.widget && pane.widget->anyNotebookAnimating())
                    return true;
            }
            return false;
        }
        private:

        FocusRegion focus_ = FocusRegion::Editor;
        SidebarView sidebarView_ = SidebarView::Explorer;

        bool showSidebar_ = true;
        bool showBottomPanel_ = true;
        bool showDashboard_ = true;
        int sidebarWidth_ = 28;
        int bottomPanelHeight_ = 10;
        int dashboardWidth_ = 24;

        // Computed rects
        Rect sidebarRect_ = {0, 0, 28, 24};
        Rect editorRect_ = {29, 0, 51, 24};
        Rect bottomRect_ = {29, 14, 51, 10};
        Rect dashboardRect_ = {0, 0, 0, 0};

        // Resize drag state
        bool resizingSidebar_ = false;
        bool resizingBottom_ = false;
        bool resizingDashboard_ = false;

        // Goto-line dialog state
        bool showGotoLine_ = false;
        std::string gotoLineInput_;
        int gotoLineCursor_ = 0;

        // Rename-symbol dialog state
        bool showRenameDialog_ = false;
        std::string renameInput_;
        int renameCursor_ = 0;

        // Find/Replace dialog state
        struct FindMatch
        {
            int row = 0;
            int col = 0;
            int len = 0;
        };
        bool findReplaceActive_ = false;
        bool findReplaceMode_ = false;           // false = find only, true = find + replace
        bool findReplaceEditingReplace_ = false; // which field is active
        bool findCaseSensitive_ = false;
        bool findUseRegex_ = false;
        std::string findInput_;
        std::string replaceInput_;
        int findCursor_ = 0;
        int replaceCursor_ = 0;
        Uint64 findCaretResetMs_ = 0;
        std::vector<FindMatch> findMatches_;
        int currentMatch_ = -1;

        // Pixel-rendered Find/Replace hitboxes (workspace-relative)
        mutable PixelRect findCardRect_{};
        mutable PixelRect findInputRect_{};
        mutable PixelRect replaceInputRect_{};
        mutable PixelRect findCaseBtnRect_{};
        mutable PixelRect findRegexBtnRect_{};
        mutable PixelRect findPrevBtnRect_{};
        mutable PixelRect findNextBtnRect_{};
        mutable PixelRect findCloseBtnRect_{};
        mutable PixelRect replaceBtnRect_{};
        mutable PixelRect replaceAllBtnRect_{};
        mutable int findHoverPxX_ = -1;
        mutable int findHoverPxY_ = -1;

        // Dialog button positions for mouse interaction (set during render)
        mutable int findPrevBtnCol_ = -1;
        mutable int findNextBtnCol_ = -1;
        mutable int findCloseBtnCol_ = -1;
        mutable int findDialogRow_ = -1;
        mutable int findDialogStartCol_ = -1;
        mutable int findDialogWidth_ = 0;
        mutable int findInputStartCol_ = -1;
        mutable int replaceDialogRow_ = -1;
        mutable int replaceBtnCol_ = -1;
        mutable int replaceAllBtnCol_ = -1;
        mutable int replaceInputStartCol_ = -1;

        // Hover tracking for find/replace dialog buttons
        mutable int findHoverRow_ = -1;
        mutable int findHoverCol_ = -1;

        // Live linting state
        using Clock = std::chrono::steady_clock;
        Clock::time_point lastEditTime_ = Clock::now();
        Clock::time_point lastAutoSaveTime_ = Clock::now();
        Clock::time_point lastAnimTime_ = Clock::now();
        bool hasAnimTime_ = false;
        bool lintDirty_ = false;
        bool hasErrors_ = false;
        bool autoSavePending_ = false;
        std::string lastLintedContent_; // to avoid re-linting same content
        static constexpr int LINT_DELAY_MS = 500;
        static constexpr int AUTOSAVE_DELAY_MS = 2000;

        struct LintWorkerResult
        {
            int exitCode = 0;
            std::string symbolsJson;
            std::string diagnosticOutput;
            std::string filePath;
            std::string content;
        };

        bool lintInFlight_ = false;
        std::future<LintWorkerResult> lintFuture_;
        std::string lintInFlightContent_;
        bool hasPendingLint_ = false;
        std::string pendingLintContent_;
        std::string pendingLintFilePath_;

        // Trace / lifecycle cache (lazy: populated after Ctrl+R run)
        std::string lastTracedFile_;
        std::string traceJsonCache_; // raw JSON from --trace-vars

        // ── Debug session state ──────────────────────────────────────
        LanguageRegistry langRegistry_;
        CodeFormatter formatter_;
        TsGrammarLoader tsLoader_;
        LspManager lspManager_;
        ToolManager toolManager_;
        std::unordered_map<std::string, int> lspDocVersions_;
        std::unordered_map<std::string, uint64_t> lspLastSyncedVersion_;
        std::unordered_map<std::string, uint64_t> lspObservedVersion_;
        std::unordered_map<std::string, Clock::time_point> lspPendingEditTime_;
        bool awaitingCtrlKChord_ = false;
        Clock::time_point ctrlKTime_ = Clock::now();
        DebugClient debugClient_;
        DapClient dapClient_;
        bool usingDap_ = false;
        DebugState debugState_;
        std::string debugSocketPath_;
        pid_t debugChildPid_ = 0;
        bool debugLaunching_ = false; // waiting for socket connection

        // Glassmorphic File Explorer context menu & confirmation modal
        PixelPopupMenu fileContextMenu_;
        PixelConfirmModal confirmModal_;
        TaskPickerModal taskPicker_;
        WorkspaceConfigManager workspaceConfig_;
        SDL_Window *window_ = nullptr;
        bool autoSaveEnabled_ = true;
        bool pendingQuit_ = false;
        std::string compareTargetPath_;
        std::function<void(const std::string &)> onAddFileToChat_;
        ExtensionEventFn extEventFn_;
        mutable PixelRect lastWorkspacePx_{};
        std::string extObservedPath_;
        uint64_t extObservedVer_ = 0;
        bool wasDebugPaused_ = false;
        bool wasExecuting_ = false;

        void emitExtensionEvent(const IdeExtensionEvent &ev) const
        {
            if (extEventFn_)
                extEventFn_(ev);
        }

        std::pair<float, float> editorLineToPixel(int bufferRow, int bufferCol) const
        {
            const Rect paneRect = (activePane_ >= 0 && activePane_ < static_cast<int>(panes_.size()))
                                      ? panes_[activePane_].rect
                                      : editorRect_;
            int scrollRow = 0;
            int scrollCol = 0;
            int gutterW = 0;
            if (const EditorView *v = activeEditor().activeView())
            {
                scrollRow = v->scrollTopLine();
                scrollCol = v->scrollLeftCol();
                gutterW = v->gutterWidth();
            }
            int visRow = std::max(0, bufferRow - scrollRow);
            int visCol = std::max(0, bufferCol - scrollCol);
            int screenRow = paneRect.y + 1 + visRow;
            int screenCol = paneRect.x + gutterW + visCol;
            return {
                static_cast<float>(lastWorkspacePx_.x + screenCol * std::max(1, cellW_)),
                static_cast<float>(lastWorkspacePx_.y + screenRow * std::max(1, cellH_))};
        }

        std::pair<float, float> activeCaretPixel() const
        {
            if (const EditorView *v = activeEditor().activeView())
                return editorLineToPixel(v->cursor().row, v->cursor().col);
            return {
                static_cast<float>(lastWorkspacePx_.x + lastWorkspacePx_.w / 2),
                static_cast<float>(lastWorkspacePx_.y + lastWorkspacePx_.h / 2)};
        }

        enum class DialogKind
        {
            OPEN_FILE,
            OPEN_FOLDER,
            SAVE_AS
        };
        struct DialogResult
        {
            DialogKind kind;
            std::string path;
        };
        std::mutex dialogMutex_;
        std::vector<DialogResult> pendingDialogResults_;
        std::string pendingDialogError_;

        // Mouse hover state (cell coordinates)
        int hoverRow_ = -1;
        int hoverCol_ = -1;

        // ── Autocomplete state ──────────────────────────────────────
        CompletionDB acDB_;
        AutocompletePopup acPopup_;
        SnippetEngine snippetEngine_;
        ActiveSnippet activeSnippet_; // currently expanding snippet
        std::string acPrefix_;        // current word being typed
        std::string acModuleName_;    // module name for -> member access (empty = normal mode)
        Clock::time_point acLastKeyTime_ = Clock::now();
        bool acPendingShow_ = false;               // debounce: show popup after delay
        bool acManualTrigger_ = false;             // Ctrl+Space forced popup
        static constexpr int AC_DEBOUNCE_MS = 200; // auto-show delay
        static constexpr int AC_MIN_PREFIX = 1;    // min chars for auto-show

        // Side-by-side live Git diff state
        bool diffSessionActive_ = false;
        int diffLeftPane_ = -1;
        int diffRightPane_ = -1;
        std::vector<std::string> diffHeadLines_;
        int diffLastLeftScroll_ = -1;
        int diffLastRightScroll_ = -1;
        uint64_t diffLastBufferVer_ = 0;

        void openSideBySideGitDiff(const std::string &relPath)
        {
            if (relPath.empty() || panes_.empty())
                return;
            std::string fullPath = gitEngine_.workDir().empty()
                                       ? relPath
                                       : (gitEngine_.workDir() + "/" + relPath);

            // Ensure a 2-column horizontal split in row 0
            if (splitGrid_[0].size() < 2)
                splitPane(0, DropZone::RIGHT);
            recalcLayout();

            if (splitGrid_[0].size() < 2)
                return;

            diffLeftPane_ = splitGrid_[0][0];
            diffRightPane_ = splitGrid_[0][1];

            std::string headContent = gitEngine_.getHeadFileContent(fullPath);
            diffHeadLines_ = splitLinesForDiff(headContent);

            std::string fname = std::filesystem::path(fullPath).filename().string();
            panes_[diffLeftPane_].widget->openInMemoryReadOnlyTab("HEAD: " + fname, fullPath, headContent);
            panes_[diffRightPane_].widget->openFile(fullPath);

            activePane_ = diffRightPane_;
            setFocus(FocusRegion::Editor);
            syncActivePaneContext();

            auto *lView = panes_[diffLeftPane_].widget->currentView();
            auto *rView = panes_[diffRightPane_].widget->currentView();
            auto *rBuf = panes_[diffRightPane_].widget->activeBuffer();
            if (lView && rView && rBuf)
            {
                auto res = computeLiveDiff(diffHeadLines_, rBuf->lines());
                lView->setDiffMarkers(std::move(res.oldMarkers));
                rView->setDiffMarkers(std::move(res.newMarkers));
                lView->setScrollTopLine(0);
                rView->setScrollTopLine(0);
                diffLastLeftScroll_ = 0;
                diffLastRightScroll_ = 0;
                diffLastBufferVer_ = rBuf->version();
                diffSessionActive_ = true;
            }
        }

        void openSideBySideFileDiff(const std::string &pathA, const std::string &pathB)
        {
            if (pathA.empty() || pathB.empty() || panes_.empty())
                return;
            if (splitGrid_[0].size() < 2)
                splitOrAttachPane(0, DropZone::RIGHT);
            if (splitGrid_[0].size() < 2)
                return;

            diffLeftPane_ = splitGrid_[0][0];
            diffRightPane_ = splitGrid_[0][1];

            std::string contentA;
            {
                std::ifstream in(pathA, std::ios::binary);
                if (in)
                    contentA.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            }
            diffHeadLines_ = splitLinesForDiff(contentA);

            std::string nameA = std::filesystem::path(pathA).filename().string();
            panes_[diffLeftPane_].widget->openInMemoryReadOnlyTab("Compare: " + nameA, pathA, contentA);
            panes_[diffRightPane_].widget->openFile(pathB);

            activePane_ = diffRightPane_;
            setFocus(FocusRegion::Editor);
            syncActivePaneContext();

            auto *lView = panes_[diffLeftPane_].widget->currentView();
            auto *rView = panes_[diffRightPane_].widget->currentView();
            auto *rBuf = panes_[diffRightPane_].widget->activeBuffer();
            if (lView && rView && rBuf)
            {
                auto res = computeLiveDiff(diffHeadLines_, rBuf->lines());
                lView->setDiffMarkers(std::move(res.oldMarkers));
                rView->setDiffMarkers(std::move(res.newMarkers));
                lView->setScrollTopLine(0);
                rView->setScrollTopLine(0);
                diffLastLeftScroll_ = 0;
                diffLastRightScroll_ = 0;
                diffLastBufferVer_ = rBuf->version();
                diffSessionActive_ = true;
            }
        }


        int errorCount_ = 0;
        int warningCount_ = 0;

        // Retained full-frame buffer to avoid per-frame reallocations.
        ScreenOutput frameCache_;
        bool needsFullClear_ = true;
        bool wasOverlayActive_ = false;

        // ── Asset path resolution (mirrors theme_loader / font resolution) ──

        static std::string resolveAssetPath(const std::string &filename)
        {
            namespace fs = std::filesystem;
            std::vector<std::string> candidates;

            // 1. Relative to executable: <exe_dir>/assets/<filename>
            const char *base = SDL_GetBasePath();
            if (base)
            {
                candidates.push_back(std::string(base) + "assets/" + filename);
                candidates.push_back(std::string(base) + "../share/xell-terminal/" + filename);
            }

            // 2. Relative to CWD
            candidates.push_back("assets/" + filename);

            // 3. Home directory (local install)
            const char *home = std::getenv("HOME");
            if (home)
            {
                candidates.push_back(std::string(home) + "/.local/share/xell-terminal/" + filename);
                candidates.push_back(std::string(home) + "/.config/xell/" + filename);
            }

            // 4. Common system install prefixes
            candidates.push_back("/usr/local/share/xell-terminal/" + filename);
            candidates.push_back("/usr/share/xell-terminal/" + filename);

            for (auto &path : candidates)
            {
                if (fs::exists(path))
                {
                    std::cerr << "[autocomplete] resolved " << filename << " -> " << path << "\n";
                    return path;
                }
            }

            // Fallback — return CWD relative path
            std::cerr << "[autocomplete] WARNING: could not find " << filename << "\n";
            return "assets/" + filename;
        }

        // ── File Explorer glassmorphic context menu ─────────────────

        enum class ContextTarget
        {
            FILE,
            FOLDER,
            EMPTY
        };
        mutable ContextTarget contextTarget_ = ContextTarget::EMPTY;

        void openFileContextMenu(int px, int py)
        {
            std::vector<PopupMenuItem> items;
            std::string selPath = fileTree_.selectedFilePath();
            bool isFile = (contextTarget_ == ContextTarget::FILE);
            bool isFolder = (contextTarget_ == ContextTarget::FOLDER);

            // Creation & Opening
            items.push_back({"ctx_new_file", "New File...", "", true});
            items.push_back({"ctx_new_folder", "New Folder...", "", true});
            if (isFile)
                items.push_back({"ctx_open_side", "Open to the Side", "Ctrl+Enter", true});
            if (isFile || isFolder || !fileTree_.rootPath().empty())
                items.push_back({"ctx_open_terminal", "Open in Integrated Terminal", "", true});
            if (isFile || isFolder)
                items.push_back({"ctx_open_containing", "Open Containing Folder", "Ctrl+Alt+R", true});

            // Clipboard & Paths
            items.push_back({"sep1", "", "", false, true});
            if (isFile || isFolder)
            {
                items.push_back({"ctx_cut", "Cut", "Ctrl+X", true});
                items.push_back({"ctx_copy", "Copy", "Ctrl+C", true});
            }
            items.push_back({"ctx_paste", "Paste", "Ctrl+V", fileTree_.hasClipboard()});
            if (isFile || isFolder)
            {
                items.push_back({"ctx_copy_path", "Copy Path", "Ctrl+Alt+C", true});
                items.push_back({"ctx_copy_rel_path", "Copy Relative Path", "Ctrl+Shift+Alt+C", true});
            }

            // Git & AI Integration
            if (isFile)
            {
                items.push_back({"sep2", "", "", false, true});
                items.push_back({"ctx_select_compare", "Select for Compare", "", true});
                if (!compareTargetPath_.empty() && compareTargetPath_ != selPath)
                {
                    std::string cmpName = std::filesystem::path(compareTargetPath_).filename().string();
                    items.push_back({"ctx_compare_selected", "Compare with '" + cmpName + "'", "", true});
                }
                items.push_back({"ctx_add_to_chat", "Add File to Chat", "", true});
            }

            // Modification
            if (isFile || isFolder)
            {
                items.push_back({"sep3", "", "", false, true});
                items.push_back({"ctx_rename", "Rename...", "F2", true});
                items.push_back({"ctx_delete", "Delete", "Del", true, false, true});
            }

            items.push_back({"sep4", "", "", false, true});
            items.push_back({"ctx_toggle_hidden",
                             fileTree_.showHiddenFiles() ? "Hide Hidden Files" : "Show Hidden Files",
                             "", true});

            fileContextMenu_.open(px, py, std::move(items));
        }

        void executeContextMenuAction(const std::string &action)
        {
            std::string path = fileTree_.selectedFilePath();
            namespace fs = std::filesystem;

            if (action == "ctx_new_file")
                handleNewFile(true);
            else if (action == "ctx_new_folder")
                handleNewFolder();
            else if (action == "ctx_open_side")
                openFileToTheSide(path);
            else if (action == "ctx_open_terminal")
            {
                std::string dir = path.empty() ? fileTree_.rootPath()
                                               : (fs::is_directory(path) ? path : fs::path(path).parent_path().string());
                openInIntegratedTerminal(dir);
            }
            else if (action == "ctx_open_containing")
                openContainingFolder(path);
            else if (action == "ctx_cut")
            {
                fileTree_.cutSelected();
                activeEditor().setStatusMessage("Cut " + std::to_string(fileTree_.selectedFilePaths().size()) + " item(s)");
            }
            else if (action == "ctx_copy")
            {
                fileTree_.copySelected();
                activeEditor().setStatusMessage("Copied " + std::to_string(fileTree_.selectedFilePaths().size()) + " item(s)");
            }
            else if (action == "ctx_paste")
            {
                std::string status;
                if (fileTree_.pasteIntoTarget(status) > 0)
                {
                    activeEditor().setStatusMessage(status);
                    gitPanel_.refreshAsync();
                }
            }
            else if (action == "ctx_copy_path")
                copyPathToClipboard(path, false);
            else if (action == "ctx_copy_rel_path")
                copyPathToClipboard(path, true);
            else if (action == "ctx_select_compare")
            {
                compareTargetPath_ = path;
                activeEditor().setStatusMessage("Selected for compare: " + fs::path(path).filename().string());
            }
            else if (action == "ctx_compare_selected")
            {
                if (!compareTargetPath_.empty() && !path.empty())
                    openSideBySideFileDiff(compareTargetPath_, path);
            }
            else if (action == "ctx_add_to_chat")
            {
                if (!path.empty() && onAddFileToChat_)
                    onAddFileToChat_(path);
            }
            else if (action == "ctx_rename")
            {
                fileTree_.startRename();
                setFocus(FocusRegion::Sidebar);
            }
            else if (action == "ctx_delete")
            {
                requestDeletePaths(fileTree_.selectedFilePaths());
            }
            else if (action == "ctx_toggle_hidden")
            {
                fileTree_.toggleShowHiddenFiles();
                activeEditor().setStatusMessage(fileTree_.showHiddenFiles()
                                                    ? "Explorer: showing hidden files"
                                                    : "Explorer: hiding hidden files");
            }
        }

        void recalcLayout()
        {
            needsFullClear_ = true;
            int contentStartCol = 0;
            int contentWidth = std::max(1, totalCols_);

            if (showSidebar_)
            {
                int sbW = std::max(0, std::min(sidebarWidth_, totalCols_ - 2));
                sidebarRect_ = {0, 0, sbW, std::max(0, totalRows_)};
                fileTree_.setRect(sidebarRect_);
                gitPanel_.setRect(sidebarRect_);
                contentStartCol = sbW + 1; // +1 for border
                contentWidth = std::max(1, totalCols_ - contentStartCol);
            }

            // Right-side dashboard panel
            if (showDashboard_)
            {
                int dbW = std::max(0, std::min(dashboardWidth_, std::max(14, contentWidth - 18)));
                dashboardRect_ = {contentStartCol + contentWidth - dbW, 0, dbW, std::max(0, totalRows_)};
                dashboardPanel_.setRect(dashboardRect_);
                contentWidth = std::max(1, contentWidth - (dbW + 1)); // +1 for border
            }

            int editorHeight = std::max(1, totalRows_);
            if (showBottomPanel_)
            {
                int bpHeight = std::max(0, std::min(bottomPanelHeight_, totalRows_ / 2));
                editorHeight = std::max(1, totalRows_ - bpHeight - 1); // -1 for border
                bottomRect_ = {contentStartCol, editorHeight + 1, contentWidth, bpHeight};
            }

            editorRect_ = {contentStartCol, 0, contentWidth, editorHeight};
            recalcSplitRects();
        }

        void recalcSplitRects()
        {
            if (panes_.empty() || splitGrid_.empty())
                return;

            int numRows = (int)splitGrid_.size();
            int rowY[2] = {editorRect_.y, editorRect_.y};
            int rowH[2] = {std::max(1, editorRect_.h), 0};

            if (numRows == 2)
            {
                int availH = std::max(2, editorRect_.h - 1);
                int minH = std::min(3, availH / 2);
                int topH = std::clamp((int)(availH * splitRowRatio_), minH, std::max(minH, availH - minH));
                int botH = std::max(1, editorRect_.h - 1 - topH);
                rowY[0] = editorRect_.y;
                rowH[0] = topH;
                rowY[1] = editorRect_.y + topH + 1;
                rowH[1] = botH;
            }

            for (int r = 0; r < numRows && r < 2; r++)
            {
                int numCols = (int)splitGrid_[r].size();
                if (numCols == 1)
                {
                    int id = splitGrid_[r][0];
                    if (id >= 0 && id < (int)panes_.size())
                    {
                        panes_[id].rect = {editorRect_.x, rowY[r], std::max(1, editorRect_.w), rowH[r]};
                        panes_[id].widget->resize(panes_[id].rect.w, panes_[id].rect.h);
                    }
                }
                else if (numCols == 2)
                {
                    int availW = std::max(2, editorRect_.w - 1);
                    int minW = std::min(6, availW / 2);
                    int leftW = std::clamp((int)(availW * splitColRatio_), minW, std::max(minW, availW - minW));
                    int rightW = std::max(1, editorRect_.w - 1 - leftW);
                    int id0 = splitGrid_[r][0];
                    int id1 = splitGrid_[r][1];
                    if (id0 >= 0 && id0 < (int)panes_.size())
                    {
                        panes_[id0].rect = {editorRect_.x, rowY[r], leftW, rowH[r]};
                        panes_[id0].widget->resize(leftW, rowH[r]);
                    }
                    if (id1 >= 0 && id1 < (int)panes_.size())
                    {
                        panes_[id1].rect = {editorRect_.x + leftW + 1, rowY[r], rightW, rowH[r]};
                        panes_[id1].widget->resize(rightW, rowH[r]);
                    }
                }
            }
        }

        void syncActivePaneContext()
        {
            for (int i = 0; i < (int)panes_.size(); i++)
            {
                if (panes_[i].widget)
                    panes_[i].widget->setFocusedPane(i == activePane_);
            }
            lastLintedContent_.clear();
            if (activeEditor().activeTabIndex() >= 0)
            {
                lintDirty_ = true;
                lastEditTime_ = Clock::now() - std::chrono::milliseconds(LINT_DELAY_MS);
                attachLanguageSystemsForActiveTab();
            }
            else
            {
                replPanel_.setDiagnosticLines({});
                dashboardPanel_.loadSymbols("", "");
            }
        }

        void collapseEmptyPane(int paneIdx)
        {
            if (paneIdx < 0 || paneIdx >= (int)panes_.size() || panes_.size() <= 1)
                return;

            for (size_t r = 0; r < splitGrid_.size(); r++)
            {
                auto &row = splitGrid_[r];
                for (auto it = row.begin(); it != row.end(); ++it)
                {
                    if (*it == paneIdx)
                    {
                        row.erase(it);
                        break;
                    }
                }
                if (row.empty())
                {
                    splitGrid_.erase(splitGrid_.begin() + (ptrdiff_t)r);
                    break;
                }
            }

            panes_.erase(panes_.begin() + paneIdx);
            for (auto &row : splitGrid_)
            {
                for (int &id : row)
                {
                    if (id > paneIdx)
                        id--;
                }
            }

            if (activePane_ == paneIdx)
                activePane_ = std::min(paneIdx, (int)panes_.size() - 1);
            else if (activePane_ > paneIdx)
                activePane_--;

            recalcLayout();
            syncActivePaneContext();
        }

        bool canSplitZone(int targetPane, DropZone zone) const
        {
            if (targetPane < 0 || targetPane >= (int)panes_.size())
                return false;
            if (!drag_.fromFileTree && drag_.sourcePane == targetPane &&
                panes_[targetPane].widget->tabCount() <= 1)
                return false;
            if (panes_.size() >= 4)
                return false;

            int tr = -1;
            for (int r = 0; r < (int)splitGrid_.size(); r++)
            {
                for (int c = 0; c < (int)splitGrid_[r].size(); c++)
                {
                    if (splitGrid_[r][c] == targetPane)
                    {
                        tr = r;
                        break;
                    }
                }
                if (tr >= 0)
                    break;
            }
            if (tr < 0)
                return false;

            if (zone == DropZone::LEFT || zone == DropZone::RIGHT)
                return splitGrid_[tr].size() < 2;
            if (zone == DropZone::TOP || zone == DropZone::BOTTOM)
                return splitGrid_.size() < 2;
            return false;
        }

        int splitOrAttachPane(int targetPane, DropZone zone)
        {
            if (targetPane < 0 || targetPane >= (int)panes_.size())
                return activePane_;

            int tr = -1, tc = -1;
            for (int r = 0; r < (int)splitGrid_.size(); r++)
            {
                for (int c = 0; c < (int)splitGrid_[r].size(); c++)
                {
                    if (splitGrid_[r][c] == targetPane)
                    {
                        tr = r;
                        tc = c;
                        break;
                    }
                }
                if (tr >= 0)
                    break;
            }
            if (tr < 0)
                return targetPane;

            if (zone == DropZone::LEFT || zone == DropZone::RIGHT)
            {
                if (splitGrid_[tr].size() < 2 && panes_.size() < 4)
                {
                    int newId = (int)panes_.size();
                    panes_.push_back(EditorPane{std::make_unique<EditorWidget>(theme_), {0, 0, 0, 0}});
                    int insertCol = (zone == DropZone::LEFT) ? tc : (tc + 1);
                    splitGrid_[tr].insert(splitGrid_[tr].begin() + insertCol, newId);
                    return newId;
                }
                return targetPane;
            }

            if (zone == DropZone::TOP || zone == DropZone::BOTTOM)
            {
                if (splitGrid_.size() < 2 && panes_.size() < 4)
                {
                    int newId = (int)panes_.size();
                    panes_.push_back(EditorPane{std::make_unique<EditorWidget>(theme_), {0, 0, 0, 0}});
                    int insertRow = (zone == DropZone::TOP) ? tr : (tr + 1);
                    splitGrid_.insert(splitGrid_.begin() + insertRow, std::vector<int>{newId});
                    return newId;
                }
                return targetPane;
            }

            return targetPane;
        }

        void executeDrop()
        {
            if (!drag_.active || !drag_.dragging ||
                drag_.targetPane < 0 || drag_.targetPane >= (int)panes_.size() ||
                drag_.dropZone == DropZone::NONE)
                return;

            if (!drag_.fromFileTree)
            {
                if (drag_.sourcePane < 0 || drag_.sourcePane >= (int)panes_.size())
                    return;

                if (drag_.sourcePane == drag_.targetPane)
                {
                    if (drag_.dropZone == DropZone::TAB_BAR)
                    {
                        int localPxX = drag_.currentPxX - panes_[drag_.targetPane].rect.x * cellW_;
                        int insertIdx = panes_[drag_.targetPane].widget->pixelInsertIndexAt(localPxX);
                        int targetTab = (drag_.sourceTab < insertIdx) ? (insertIdx - 1) : insertIdx;
                        targetTab = std::clamp(targetTab, 0, std::max(0, panes_[drag_.targetPane].widget->tabCount() - 1));
                        if (targetTab != drag_.sourceTab)
                            panes_[drag_.sourcePane].widget->moveTab(drag_.sourceTab, targetTab);
                        activePane_ = drag_.sourcePane;
                        syncActivePaneContext();
                        return;
                    }
                    if (drag_.dropZone == DropZone::CENTER)
                    {
                        activePane_ = drag_.sourcePane;
                        syncActivePaneContext();
                        return;
                    }
                    if (panes_[drag_.sourcePane].widget->tabCount() <= 1)
                        return;
                }

                int crossPaneInsertIdx = -1;
                if (drag_.dropZone == DropZone::TAB_BAR)
                {
                    int localPxX = drag_.currentPxX - panes_[drag_.targetPane].rect.x * cellW_;
                    crossPaneInsertIdx = panes_[drag_.targetPane].widget->pixelInsertIndexAt(localPxX);
                }

                EditorTab movedTab = panes_[drag_.sourcePane].widget->detachTab(drag_.sourceTab);
                if (!movedTab.buffer)
                    return;

                int destPane = drag_.targetPane;
                if (drag_.dropZone == DropZone::LEFT || drag_.dropZone == DropZone::RIGHT ||
                    drag_.dropZone == DropZone::TOP || drag_.dropZone == DropZone::BOTTOM)
                {
                    destPane = splitOrAttachPane(drag_.targetPane, drag_.dropZone);
                }

                panes_[destPane].widget->attachTab(std::move(movedTab));
                if (crossPaneInsertIdx >= 0)
                {
                    int newIdx = panes_[destPane].widget->tabCount() - 1;
                    int targetIdx = std::clamp(crossPaneInsertIdx, 0, newIdx);
                    if (targetIdx != newIdx)
                        panes_[destPane].widget->moveTab(newIdx, targetIdx);
                }
                activePane_ = destPane;
                setFocus(FocusRegion::Editor);

                if (panes_[drag_.sourcePane].widget->tabCount() == 0 && panes_.size() > 1)
                    collapseEmptyPane(drag_.sourcePane);
                else
                {
                    recalcLayout();
                    syncActivePaneContext();
                }
            }
            else if (!drag_.filePath.empty())
            {
                int destPane = drag_.targetPane;
                if (drag_.dropZone == DropZone::LEFT || drag_.dropZone == DropZone::RIGHT ||
                    drag_.dropZone == DropZone::TOP || drag_.dropZone == DropZone::BOTTOM)
                {
                    destPane = splitOrAttachPane(drag_.targetPane, drag_.dropZone);
                }
                panes_[destPane].widget->openFile(drag_.filePath);
                if (panes_[destPane].widget->tabCount() == 0 && panes_.size() > 1)
                {
                    collapseEmptyPane(destPane);
                }
                else
                {
                    activePane_ = destPane;
                    setFocus(FocusRegion::Editor);
                    recalcLayout();
                    syncActivePaneContext();
                }
            }
        }

        // ── Autocomplete helper methods ─────────────────────────────

        // Extract the word being typed at the cursor position
        void updateAcPrefix()
        {
            const auto *buf = activeEditor().activeBuffer();
            if (!buf)
            {
                acPrefix_.clear();
                return;
            }

            auto info = activeEditor().getStatusInfo();
            int row = info.cursorRow - 1; // getStatusInfo returns 1-based
            int col = info.cursorCol - 1;
            if (row < 0 || row >= buf->lineCount())
            {
                acPrefix_.clear();
                return;
            }

            const std::string &line = buf->getLine(row);
            if (col < 0 || col > (int)line.size())
                col = (int)line.size();

            // Walk backwards to find start of identifier
            int start = col;
            while (start > 0 && (std::isalnum(static_cast<unsigned char>(line[start - 1])) || line[start - 1] == '_'))
                start--;

            // Include leading @ for decorator completions (@debug, @breakpoint, etc.)
            if (start > 0 && line[start - 1] == '@')
                start--;

            acPrefix_ = line.substr(start, col - start);

            // If we're not on an identifier/decorator token, try operator token prefix.
            // This enables completions for symbols like $, ->, ==, etc.
            if (acPrefix_.empty())
            {
                int opStart = col;
                while (opStart > 0 && acDB_.isOperatorChar(line[opStart - 1]))
                    opStart--;
                if (opStart < col)
                    acPrefix_ = line.substr(opStart, col - opStart);
            }

            // Check for -> member access pattern
            acModuleName_.clear();
            if (start >= 2 && line[start - 1] == '>' && line[start - 2] == '-')
            {
                int arrowPos = start - 2; // position of '-' in '->'

                // Determine what precedes the -> operator
                // Walk back from '-' to identify the expression type
                int mEnd = arrowPos;

                // Skip whitespace before ->
                int p = mEnd - 1;
                while (p >= 0 && line[p] == ' ')
                    p--;

                if (p >= 0 && line[p] == '"')
                {
                    // String literal: "hello"->  → __string__
                    acModuleName_ = "__string__";
                }
                else if (p >= 0 && line[p] == ']')
                {
                    // List literal: [1,2]->  → __list__
                    acModuleName_ = "__list__";
                }
                else if (p >= 0 && line[p] == '}')
                {
                    // Map literal: {a: 1}->  → __map__
                    acModuleName_ = "__map__";
                }
                else if (p >= 0 && line[p] == ')')
                {
                    // Function call result: fn()->  → unknown type, use fallback
                    acModuleName_ = "__any__";
                }
                else if (p >= 0 && (std::isalnum(static_cast<unsigned char>(line[p])) || line[p] == '_'))
                {
                    // Identifier: module-> or variable->
                    int mStart = p;
                    while (mStart > 0 && (std::isalnum(static_cast<unsigned char>(line[mStart - 1])) || line[mStart - 1] == '_'))
                        mStart--;
                    std::string name = line.substr(mStart, p - mStart + 1);

                    if (acDB_.hasModuleMembers(name))
                    {
                        // Known module/class/struct — use exact members
                        acModuleName_ = name;
                    }
                    else
                    {
                        // Unknown variable — use fallback (all common methods)
                        acModuleName_ = "__any__";
                    }
                }
            }
        }

        void showAutocomplete()
        {
            if (acPrefix_.empty() && !acManualTrigger_ && acModuleName_.empty())
                return;

            // AST symbols are loaded during lint (--check-symbols).
            // As fallback, regex-scan the buffer if no AST symbols available yet.
            if (const auto *buf = activeEditor().activeBuffer())
            {
                acDB_.applyDialect(buf->lines(), buf->filePath());
                if (acDB_.userSymbolCount() == 0)
                    acDB_.scanBuffer(buf->lines());
            }

            // Get cursor screen position from editor
            int curRow = 0, curCol = 0;
            if (!activeEditor().cursorScreenPos(curRow, curCol))
            {
                acPopup_.hide();
                acManualTrigger_ = false;
                return;
            }
            Rect ar = activeEditorRect();
            int screenRow = ar.y + curRow;
            int screenCol = ar.x + curCol;

            // Show with current prefix (or empty for manual trigger)
            std::string prefix = acManualTrigger_ && acPrefix_.empty() ? "" : acPrefix_;

            // If in -> member access mode, show only module/type members
            if (!acModuleName_.empty() && acDB_.hasModuleMembers(acModuleName_))
            {
                std::vector<CompletionItem> members;
                if (acModuleName_ == "__any__")
                    members = acDB_.matchAnyMembers(prefix);
                else
                    members = acDB_.matchModuleMembers(acModuleName_, prefix);

                if (!members.empty())
                    acPopup_.showItems(screenRow, screenCol - (int)acPrefix_.size(), acPrefix_, members);
                else
                    acPopup_.hide();
            }
            else
            {
                const TextBuffer *buf = activeEditor().activeBuffer();
                const LanguageConfig *lang = buf ? langRegistry_.detectByPath(buf->filePath()) : nullptr;
                const bool isNonXell = (lang && lang->id != "xell");

                if (!isNonXell)
                    acPopup_.show(screenRow, screenCol - (int)acPrefix_.size(), acPrefix_, acDB_);

                // If active file has an LSP server, request semantic completions
                if (isNonXell && !lang->lsp.command.empty())
                {
                    if (LspClient *client = lspManager_.findClientForFile(*lang, buf->filePath(), fileTree_.rootPath()))
                    {
                        if (const EditorView *view = activeEditor().activeView())
                        {
                            BufferPos cur = view->cursor();
                            std::string capturedPrefix = prefix;
                            client->requestCompletion(
                                LspClient::pathToFileUri(buf->filePath()), cur.row, cur.col,
                                [this, screenRow, screenCol, capturedPrefix](const std::vector<LspCompletionItem> &items)
                                {
                                    if (items.empty())
                                        return;
                                    std::vector<CompletionItem> converted;
                                    converted.reserve(items.size());
                                    for (const auto &it : items)
                                    {
                                        CompletionItem ci;
                                        ci.label = it.label;
                                        ci.detail = it.detail;
                                        ci.insertText = it.insertText;
                                        if (it.kind == 2 || it.kind == 3 || it.kind == 4)
                                            ci.kind = CompletionKind::Function;
                                        else if (it.kind == 7 || it.kind == 8 || it.kind == 22)
                                            ci.kind = CompletionKind::Class;
                                        else if (it.kind == 14)
                                            ci.kind = CompletionKind::Keyword;
                                        else if (it.kind == 15 || it.isSnippet)
                                            ci.kind = CompletionKind::Snippet;
                                        else
                                            ci.kind = CompletionKind::Variable;
                                        converted.push_back(std::move(ci));
                                    }
                                    acPopup_.showItems(screenRow, screenCol - (int)capturedPrefix.size(),
                                                       capturedPrefix, converted);
                                });
                        }
                    }
                }
            }

            acManualTrigger_ = false;
            updateGhostText();
        }

        void dismissAutocomplete()
        {
            acPopup_.hide();
            acPrefix_.clear();
            acModuleName_.clear();
            acPendingShow_ = false;
            acManualTrigger_ = false;
            activeEditor().clearGhostText();
        }

        void acceptCompletion()
        {
            const CompletionItem *item = acPopup_.accept();
            if (!item)
            {
                dismissAutocomplete();
                return;
            }

            // Store fields before hiding popup
            std::string label = item->label;
            std::string insertText = item->insertText;
            CompletionKind kind = item->kind;

            acPopup_.hide();
            activeEditor().clearGhostText();

            // Delete the prefix we've already typed, then insert the completion
            if (!acPrefix_.empty())
            {
                auto *buf = activeEditor().activeBufferMut();
                if (buf)
                {
                    auto info = activeEditor().getStatusInfo();
                    int row = info.cursorRow - 1;
                    int col = info.cursorCol - 1;
                    int prefixLen = (int)acPrefix_.size();

                    BufferPos from = {row, col - prefixLen};
                    BufferPos to = {row, col};
                    buf->deleteRange(from, to);
                    activeEditor().setCursorPosition(row, col - prefixLen);
                }
            }

            // If it's a snippet, expand it
            if (kind == CompletionKind::Snippet)
            {
                const SnippetDef *def = snippetEngine_.findByPrefix(label);
                if (def)
                {
                    expandSnippet(*def);
                    acPrefix_.clear();
                    return;
                }
            }

            // If the item has insertText with snippet placeholders, expand as snippet
            if (!insertText.empty() && insertText.find("${") != std::string::npos)
            {
                SnippetDef tempDef;
                tempDef.prefix = label;
                tempDef.description = label;
                tempDef.bodyLines = {insertText};
                expandSnippet(tempDef);
                acPrefix_.clear();
                return;
            }

            // Regular completion — insert insertText if available, else label
            activeEditor().insertTextAtCursor(insertText.empty() ? label : insertText);
            acPrefix_.clear();
        }

        void expandSnippet(const SnippetDef &def)
        {
            auto info = activeEditor().getStatusInfo();
            int row = info.cursorRow - 1;
            int col = info.cursorCol - 1;

            activeSnippet_ = snippetEngine_.expand(def, row, col);

            // Insert the full snippet text
            std::string text = SnippetEngine::buildInsertText(activeSnippet_);
            activeEditor().insertTextAtCursor(text);

            // Navigate to first tab stop
            if (!activeSnippet_.tabStops.empty())
            {
                const TabStop &ts = activeSnippet_.tabStops[0];
                int absRow = row + ts.line;
                int absCol = ts.col;
                activeEditor().setCursorPosition(absRow, absCol);
                activeEditor().setActiveTabStop(absRow, absCol, ts.length);

                // Select the placeholder text
                if (ts.length > 0)
                {
                    activeEditor().setSelection(absRow, absCol, absRow, absCol + ts.length);
                }
            }
        }

        void snippetNextStop()
        {
            if (!activeSnippet_.active)
                return;

            if (!activeSnippet_.nextStop())
            {
                commitSnippet();
                return;
            }

            const TabStop *ts = activeSnippet_.current();
            if (ts)
            {
                int absRow = activeSnippet_.startLine + ts->line;
                int absCol = ts->col;
                activeEditor().setCursorPosition(absRow, absCol);
                activeEditor().setActiveTabStop(absRow, absCol, ts->length);
                if (ts->length > 0)
                    activeEditor().setSelection(absRow, absCol, absRow, absCol + ts->length);
            }
        }

        void snippetPrevStop()
        {
            if (!activeSnippet_.active)
                return;

            if (!activeSnippet_.prevStop())
                return;

            const TabStop *ts = activeSnippet_.current();
            if (ts)
            {
                int absRow = activeSnippet_.startLine + ts->line;
                int absCol = ts->col;
                activeEditor().setCursorPosition(absRow, absCol);
                activeEditor().setActiveTabStop(absRow, absCol, ts->length);
                if (ts->length > 0)
                    activeEditor().setSelection(absRow, absCol, absRow, absCol + ts->length);
            }
        }

        void commitSnippet()
        {
            activeSnippet_.active = false;
            activeEditor().clearActiveTabStop();
            activeEditor().clearSelection();
        }

        void updateGhostText()
        {
            const CompletionItem *item = acPopup_.accept();
            if (!item || acPrefix_.empty())
            {
                activeEditor().clearGhostText();
                return;
            }

            // Show the remaining portion of the top completion as ghost text
            std::string label = item->label;
            if (label.size() > acPrefix_.size() &&
                label.substr(0, acPrefix_.size()) == acPrefix_)
            {
                std::string ghost = label.substr(acPrefix_.size());
                auto info = activeEditor().getStatusInfo();
                int row = info.cursorRow - 1;
                int col = info.cursorCol - 1;
                activeEditor().setGhostText(ghost, row, col);
            }
            else
            {
                activeEditor().clearGhostText();
            }
        }

        void acceptGhostText()
        {
            // Insert the ghost text at cursor position
            if (!activeEditor().hasGhostText())
                return;

            std::string ghost = activeEditor().getGhostText();
            activeEditor().clearGhostText();
            activeEditor().insertTextAtCursor(ghost);
            acPrefix_.clear();
        }

        LayoutAction mapEditorAction(EditorAction action)
        {
            switch (action)
            {
            case EditorAction::HANDLED:
                return LayoutAction::HANDLED;
            case EditorAction::SAVE:
            {
                // Run save then lint
                activeEditor().save();
                {
                    auto [cx, cy] = activeCaretPixel();
                    emitExtensionEvent({IdeExtensionEvent::Type::FileSaved, cx, cy, true});
                }
                runLintOnCurrentFile();
                gitPanel_.refreshAsync();
                return LayoutAction::HANDLED; // save is handled internally now
            }
            case EditorAction::SAVE_AS:
                return LayoutAction::SAVE_AS;
            case EditorAction::OPEN_FILE:
                return LayoutAction::OPEN_FILE;
            case EditorAction::NEW_FILE:
                return LayoutAction::NEW_FILE;
            case EditorAction::FIND:
                showFindReplace(false);
                return LayoutAction::HANDLED;
            case EditorAction::FIND_REPLACE:
                showFindReplace(true);
                return LayoutAction::HANDLED;
            case EditorAction::GOTO_LINE:
                showGotoLine_ = true;
                gotoLineInput_.clear();
                gotoLineCursor_ = 0;
                return LayoutAction::HANDLED;
            case EditorAction::COPY:
                return LayoutAction::COPY;
            case EditorAction::CUT:
                return LayoutAction::CUT;
            case EditorAction::PASTE:
                return LayoutAction::PASTE;
            case EditorAction::QUIT_EDITOR:
                return LayoutAction::QUIT;
            case EditorAction::TOGGLE_TERMINAL:
                return LayoutAction::TOGGLE_BOTTOM;
            default:
                return LayoutAction::NONE;
            }
        }

        void blitPanel(std::vector<std::vector<Cell>> &screen,
                       const std::vector<std::vector<Cell>> &panel,
                       const Rect &rect) const
        {
            for (int r = 0; r < (int)panel.size() && rect.y + r < totalRows_; r++)
            {
                for (int c = 0; c < (int)panel[r].size() && rect.x + c < totalCols_; c++)
                {
                    if (rect.y + r >= 0 && rect.x + c >= 0)
                    {
                        auto &dst = screen[rect.y + r][rect.x + c];
                        const auto &src = panel[r][c];
                        if (!dst.visual_equals(src) || dst.dirty != src.dirty)
                            dst = src;
                    }
                }
            }
        }

        // ── Unified File & Workspace Commands (DRY) ─────────────────

        void handleNewFile(bool forceExplorerPrompt = false)
        {
            if (forceExplorerPrompt || focus_ == FocusRegion::Sidebar)
            {
                if (!showSidebar_)
                    toggleSidebar();
                sidebarView_ = SidebarView::Explorer;
                fileTree_.startNewFile();
                setFocus(FocusRegion::Sidebar);
                return;
            }
            activeEditor().newUntitledTab();
            setFocus(FocusRegion::Editor);
            syncActivePaneContext();
        }

        void handleNewFolder()
        {
            if (!showSidebar_)
                toggleSidebar();
            sidebarView_ = SidebarView::Explorer;
            fileTree_.startNewFolder();
            setFocus(FocusRegion::Sidebar);
        }

        static void SDLCALL onNativeDialogComplete(void *userdata, const char *const *filelist, int /*filter*/)
        {
            auto *ctx = static_cast<std::pair<LayoutManager *, DialogKind> *>(userdata);
            if (ctx)
            {
                std::lock_guard<std::mutex> lock(ctx->first->dialogMutex_);
                if (filelist && filelist[0] && filelist[0][0] != '\0')
                {
                    ctx->first->pendingDialogResults_.push_back({ctx->second, std::string(filelist[0])});
                }
                else if (!filelist)
                {
                    const char *err = SDL_GetError();
                    if (err && err[0] != '\0')
                        ctx->first->pendingDialogError_ = err;
                }
                SDL_Event ev{};
                ev.type = SDL_EVENT_USER;
                SDL_PushEvent(&ev);
            }
            delete ctx;
        }

        bool pollDialogResults()
        {
            std::vector<DialogResult> local;
            std::string errMsg;
            {
                std::lock_guard<std::mutex> lock(dialogMutex_);
                local.swap(pendingDialogResults_);
                errMsg = std::move(pendingDialogError_);
                pendingDialogError_.clear();
            }
            if (!errMsg.empty())
                activeEditor().setStatusMessage("Dialog error: " + errMsg);
            if (local.empty())
                return !errMsg.empty();

            for (const auto &res : local)
            {
                if (res.kind == DialogKind::OPEN_FILE)
                {
                    openFile(res.path);
                    setFocus(FocusRegion::Editor);
                }
                else if (res.kind == DialogKind::OPEN_FOLDER)
                {
                    if (!showSidebar_)
                        toggleSidebar();
                    sidebarView_ = SidebarView::Explorer;
                    setProjectRoot(res.path);
                }
                else if (res.kind == DialogKind::SAVE_AS)
                {
                    if (activeEditor().saveAs(res.path))
                    {
                        configManager_.addRecentFile(res.path);
                        configManager_.save();
                        runLintOnCurrentFile();
                        gitPanel_.refreshAsync();
                        fileTree_.refresh();
                        syncActivePaneContext();
                    }
                }
            }
            return true;
        }

        void handleOpenFileDialog()
        {
            std::string defLoc = fileTree_.rootPath();
            if (!defLoc.empty() && defLoc.back() != '/' && defLoc.back() != '\\')
                defLoc += '/';
            auto *ctx = new std::pair<LayoutManager *, DialogKind>(this, DialogKind::OPEN_FILE);
            SDL_ShowOpenFileDialog(onNativeDialogComplete, ctx, window_, nullptr, 0,
                                   defLoc.empty() ? nullptr : defLoc.c_str(), false);
        }

        void handleOpenFolderDialog()
        {
            std::string defLoc = fileTree_.rootPath();
            if (!defLoc.empty() && defLoc.back() != '/' && defLoc.back() != '\\')
                defLoc += '/';
            auto *ctx = new std::pair<LayoutManager *, DialogKind>(this, DialogKind::OPEN_FOLDER);
            SDL_ShowOpenFolderDialog(onNativeDialogComplete, ctx, window_,
                                     defLoc.empty() ? nullptr : defLoc.c_str(), false);
        }

        void handleSave()
        {
            if (activeEditor().activeTabIndex() < 0)
                return;
            if (activeEditor().getCurrentFilePath().empty())
            {
                handleSaveAsDialog();
                return;
            }
            if (activeEditor().save())
            {
                const std::string savedPath = activeEditor().getCurrentFilePath();
                if (workspaceConfig_.reloadIfConfigFile(savedPath))
                {
                    if (TextBuffer *buf = activeEditor().activeBufferMut())
                        buf->setTabSize(workspaceConfig_.tabSize(buf->tabSize()));
                    activeEditor().setStatusMessage("Reloaded .xell-ide configuration");
                }
                notifyLspDidSave(savedPath);
                if (const LanguageConfig *lang = langRegistry_.detectByPath(savedPath))
                {
                    if (lang->formatter.formatOnSave && !lang->formatter.command.empty())
                        formatActiveDocument();
                }
                runLintOnCurrentFile();
                gitPanel_.refreshAsync();
            }
        }

        void handleSaveAsDialog()
        {
            if (activeEditor().activeTabIndex() < 0)
                return;
            std::string cur = activeEditor().getCurrentFilePath();
            const char *defaultLoc = !cur.empty() ? cur.c_str()
                                                  : (fileTree_.rootPath().empty() ? nullptr : fileTree_.rootPath().c_str());
            auto *ctx = new std::pair<LayoutManager *, DialogKind>(this, DialogKind::SAVE_AS);
            SDL_ShowSaveFileDialog(onNativeDialogComplete, ctx, window_, nullptr, 0, defaultLoc);
        }

        void handleSaveAll()
        {
            int saved = 0;
            for (auto &p : panes_)
            {
                if (p.widget)
                    saved += p.widget->saveAll();
            }
            if (saved > 0)
            {
                runLintOnCurrentFile();
                gitPanel_.refreshAsync();
                activeEditor().setStatusMessage("Saved all (" + std::to_string(saved) + " file(s))");
            }
            else
            {
                activeEditor().setStatusMessage("No modified files to save");
            }
        }

        void toggleAutoSave()
        {
            autoSaveEnabled_ = !autoSaveEnabled_;
            configManager_.config().autoSave = autoSaveEnabled_;
            configManager_.save();
            activeEditor().setStatusMessage(autoSaveEnabled_ ? "Auto Save: Enabled" : "Auto Save: Disabled");
        }

        void handleRevertFile()
        {
            if (activeEditor().revertCurrentTab())
            {
                runLintOnCurrentFile();
                gitPanel_.refreshAsync();
            }
        }

        void closeActiveTabNow()
        {
            notifyLspDidClose(activeEditor().getCurrentFilePath());
            activeEditor().closeTab();
            if (activeEditor().tabCount() == 0 && panes_.size() > 1)
                collapseEmptyPane(activePane_);
            else
                syncActivePaneContext();
        }

        void handleCloseTab()
        {
            if (activeEditor().activeTabIndex() < 0)
                return;
            if (activeEditor().isActiveTabDirty())
            {
                std::string fname = activeEditor().getCurrentFilePath().empty()
                                        ? "Untitled"
                                        : std::filesystem::path(activeEditor().getCurrentFilePath()).filename().string();
                confirmModal_.open("Unsaved Changes",
                                   "Discard unsaved changes in '" + fname + "'?",
                                   "Discard", true,
                                   [this]() { closeActiveTabNow(); });
                return;
            }
            closeActiveTabNow();
        }

        void closeWorkspace()
        {
            lspManager_.shutdownAll();
            lspDocVersions_.clear();
            lspLastSyncedVersion_.clear();
            lspObservedVersion_.clear();
            lspPendingEditTime_.clear();
            fileTree_.clearRoot();
            gitEngine_.setWorkDir("");
            activeEditor().setStatusMessage("Closed workspace folder");
        }

        bool requestExit()
        {
            bool anyDirty = false;
            for (const auto &p : panes_)
            {
                if (p.widget && p.widget->hasAnyDirtyTab())
                {
                    anyDirty = true;
                    break;
                }
            }
            if (anyDirty)
            {
                confirmModal_.open("Exit Xell IDE",
                                   "You have unsaved changes. Exit anyway?",
                                   "Exit", true,
                                   [this]() { pendingQuit_ = true; });
                return false;
            }
            return true;
        }

        void openFileToTheSide(const std::string &path)
        {
            if (path.empty() || std::filesystem::is_directory(path) || panes_.empty())
                return;
            if (splitGrid_[0].size() < 2)
                splitOrAttachPane(0, DropZone::RIGHT);
            if (splitGrid_[0].size() >= 2)
            {
                int sidePane = splitGrid_[0][1];
                panes_[sidePane].widget->openFile(path);
                activePane_ = sidePane;
                setFocus(FocusRegion::Editor);
                syncActivePaneContext();
                configManager_.addRecentFile(path);
                configManager_.save();
            }
        }

        void openInIntegratedTerminal(const std::string &dirPath)
        {
            if (!showBottomPanel_)
                toggleBottomPanel();
            replPanel_.openTerminalAtDirectory(dirPath);
            setFocus(FocusRegion::BottomPanel);
        }

        void openContainingFolder(const std::string &path)
        {
            if (path.empty())
                return;
            std::string dir = std::filesystem::is_directory(path)
                                  ? path
                                  : std::filesystem::path(path).parent_path().string();
            if (dir.empty())
                return;
            std::string cmd;
#ifdef _WIN32
            cmd = "explorer \"" + dir + "\"";
#elif defined(__APPLE__)
            cmd = "open -R \"" + path + "\" &";
#else
            cmd = "xdg-open \"" + dir + "\" >/dev/null 2>&1 &";
#endif
            int sysRc = std::system(cmd.c_str());
            (void)sysRc;
        }

        void copyPathToClipboard(const std::string &path, bool relative)
        {
            if (path.empty())
                return;
            std::string out = path;
            if (relative)
            {
                std::string root = fileTree_.rootPath();
                if (!root.empty() && path.size() > root.size() && path.substr(0, root.size()) == root)
                    out = path.substr(root.size() + 1);
            }
            SDL_SetClipboardText(out.c_str());
            activeEditor().setStatusMessage("Copied: " + out);
        }

        void requestDeletePaths(const std::vector<std::string> &paths)
        {
            if (paths.empty())
                return;
            std::string msg = (paths.size() == 1)
                                  ? ("Delete '" + std::filesystem::path(paths[0]).filename().string() + "' from disk?")
                                  : ("Delete " + std::to_string(paths.size()) + " selected items from disk?");
            confirmModal_.open("Confirm Delete", msg, "Delete", true,
                               [this, paths]()
                               {
                                   for (const auto &p : paths)
                                   {
                                       for (auto &pane : panes_)
                                       {
                                           if (pane.widget)
                                               pane.widget->closeTabByPath(p);
                                       }
                                       std::error_code ec;
                                       std::filesystem::remove_all(p, ec);
                                   }
                                   fileTree_.refresh();
                                   gitPanel_.refreshAsync();
                                   syncActivePaneContext();
                               });
        }

        void executeFileCommandImpl(const std::string &cmd)
        {
            if (cmd == "new_file")
                handleNewFile(false);
            else if (cmd == "new_folder")
                handleNewFolder();
            else if (cmd == "open_file")
                handleOpenFileDialog();
            else if (cmd == "open_folder")
                handleOpenFolderDialog();
            else if (cmd.rfind("recent:", 0) == 0)
            {
                std::string p = cmd.substr(7);
                if (std::filesystem::is_directory(p))
                {
                    if (!showSidebar_)
                        toggleSidebar();
                    sidebarView_ = SidebarView::Explorer;
                    setProjectRoot(p);
                }
                else if (std::filesystem::exists(p))
                {
                    openFile(p);
                    setFocus(FocusRegion::Editor);
                }
            }
            else if (cmd == "save")
                handleSave();
            else if (cmd == "save_as")
                handleSaveAsDialog();
            else if (cmd == "save_all")
                handleSaveAll();
            else if (cmd == "auto_save")
                toggleAutoSave();
            else if (cmd == "revert_file")
                handleRevertFile();
            else if (cmd == "close_editor")
                handleCloseTab();
            else if (cmd == "close_folder")
                closeWorkspace();
            else if (cmd == "format_document")
                formatActiveDocument();
            else if (cmd == "goto_definition")
                requestLspGotoDefinition();
            else if (cmd == "hover_info")
                requestLspHover();
            else if (cmd == "find_references")
                requestLspReferences();
            else if (cmd == "recheck_tools")
            {
                toolManager_.clearDismissed();
                attachLanguageSystemsForActiveTab();
            }
            else if (cmd == "exit")
            {
                if (requestExit())
                    pendingQuit_ = true;
            }
        }

        // ── REPL integration helpers ─────────────────────────────────

        void handleRunSelection()
        {
            if (activeEditor().activeTabIndex() < 0)
                return;

            // If there's a selection, run selected text; otherwise run from top to cursor line
            std::string code;
            if (activeEditor().hasSelection())
            {
                code = activeEditor().getSelectedText();
            }
            else
            {
                code = activeEditor().getTextToCursorLine();
            }

            if (code.empty())
                return;

            // Show bottom panel if hidden
            if (!showBottomPanel_)
            {
                showBottomPanel_ = true;
                recalcLayout();
            }

            // Send to REPL — show results in OUTPUT tab
            replPanel_.setActiveTab(BottomTab::OUTPUT);
            // Pass the editor file's directory so module imports resolve correctly
            std::string sourceDir;
            std::string filePath = activeEditor().getCurrentFilePath();
            if (!filePath.empty())
                sourceDir = std::filesystem::path(filePath).parent_path().string();
            replPanel_.runCode(code, sourceDir);
        }

        // ── Debug Run (Ctrl+Shift+D) — run selection/cursor with full lifecycle + debug ──
        void handleDebugRun()
        {
            if (activeEditor().activeTabIndex() < 0)
                return;

            // Same logic as Ctrl+Enter: selection → run selected, else line 1 to cursor
            std::string code;
            if (activeEditor().hasSelection())
            {
                code = activeEditor().getSelectedText();
            }
            else
            {
                code = activeEditor().getTextToCursorLine();
            }

            if (code.empty())
                return;

            // Show bottom panel if hidden
            if (!showBottomPanel_)
            {
                showBottomPanel_ = true;
                recalcLayout();
            }

            // Switch to LIFECYCLE tab so user sees debug output
            replPanel_.setActiveTab(BottomTab::LIFECYCLE);

            // Get the editor file's directory so module imports resolve correctly
            std::string sourceDir;
            std::string filePath = activeEditor().getCurrentFilePath();
            if (!filePath.empty())
                sourceDir = std::filesystem::path(filePath).parent_path().string();

            // Run the code for output
            replPanel_.runCode(code, sourceDir);

            // Write code to a temp file for trace collection
            std::string tmpDir = "/tmp/xell";
            std::filesystem::create_directories(tmpDir);
            std::string tmpFile = tmpDir + "/xell_debug_run.xel";
            {
                FILE *f = fopen(tmpFile.c_str(), "w");
                if (f)
                {
                    fprintf(f, "%s\n", code.c_str());
                    fclose(f);

                    // Collect trace (lifecycle events) from the temp file
                    lastTracedFile_ = tmpFile;
                    collectTraceForFile(tmpFile, sourceDir);
                }
            }
        }

        void executeWorkspaceTask(const WorkspaceTask &task, const std::string &activeFilePath = "")
        {
            if (!showBottomPanel_)
            {
                showBottomPanel_ = true;
                recalcLayout();
            }
            std::string cmd = workspaceConfig_.expandVariables(task.command, activeFilePath);
            std::string cwd = task.cwd.empty()
                                  ? workspaceConfig_.workspaceRoot()
                                  : workspaceConfig_.expandVariables(task.cwd, activeFilePath);
            replPanel_.runShellCommand(task.label, cmd, cwd);
            activeEditor().setStatusMessage("Running task: " + task.label);
        }

        void handleRunBuildTask()
        {
            std::string fullPath = activeEditor().getCurrentFilePath();
            if (const WorkspaceTask *bt = workspaceConfig_.defaultBuildTask())
            {
                executeWorkspaceTask(*bt, fullPath);
                return;
            }
            handleRunWith();
        }

        void handleRunWith()
        {
            std::string fullPath = activeEditor().getCurrentFilePath();
            std::vector<TaskPickerItem> items;

            for (const auto &t : workspaceConfig_.tasks())
            {
                WorkspaceTask copy = t;
                std::string expanded = workspaceConfig_.expandVariables(t.command, fullPath);
                items.push_back({t.label, expanded, t.group.empty() ? "task" : t.group,
                                 [this, copy, fullPath]() { executeWorkspaceTask(copy, fullPath); }});
            }

            if (!fullPath.empty())
            {
                const LanguageConfig *lang = langRegistry_.detectByPath(fullPath);
                if (!lang || lang->id == "xell")
                {
                    items.push_back({"Run in Xell REPL", fullPath, "xell",
                                     [this, fullPath]() {
                                         if (!showBottomPanel_) { showBottomPanel_ = true; recalcLayout(); }
                                         replPanel_.runFile(fullPath);
                                     }});
                }
                else if (!lang->run.command.empty())
                {
                    std::string cmd = workspaceConfig_.expandVariables(lang->run.command, fullPath);
                    std::string cwd = std::filesystem::path(fullPath).parent_path().string();
                    std::string lbl = "Running " + lang->name + ": " + std::filesystem::path(fullPath).filename().string();
                    items.push_back({"Run with " + lang->name, cmd, lang->id,
                                     [this, lbl, cmd, cwd]() {
                                         if (!showBottomPanel_) { showBottomPanel_ = true; recalcLayout(); }
                                         replPanel_.runShellCommand(lbl, cmd, cwd);
                                     }});
                }
            }

            items.push_back({"Configure Workspace (.xell-ide/)",
                             "Generate starter settings.json, tasks.json, launch.json",
                             "setup",
                             [this]() { configureWorkspace(); }});

            taskPicker_.open("Run With / Tasks...", std::move(items));
        }

        void handleRunFile()
        {
            if (activeEditor().activeTabIndex() < 0)
                return;

            std::string fullPath = activeEditor().getCurrentFilePath();
            if (fullPath.empty())
            {
                activeEditor().setStatusMessage("Save file first to run");
                return;
            }

            // 1. Check .xell-ide/tasks.json default "run" task
            if (const WorkspaceTask *rt = workspaceConfig_.defaultRunTask())
            {
                executeWorkspaceTask(*rt, fullPath);
                return;
            }

            // Show bottom panel
            if (!showBottomPanel_)
            {
                showBottomPanel_ = true;
                recalcLayout();
            }

            // 2. Route by language
            const LanguageConfig *lang = langRegistry_.detectByPath(fullPath);
            if (!lang || lang->id == "xell")
            {
                replPanel_.runFile(fullPath);
                return;
            }
            if (!lang->run.command.empty())
            {
                std::string cmd = workspaceConfig_.expandVariables(lang->run.command, fullPath);
                std::string cwd = std::filesystem::path(fullPath).parent_path().string();
                std::string fname = std::filesystem::path(fullPath).filename().string();
                replPanel_.runShellCommand("Running " + lang->name + ": " + fname, cmd, cwd);
                activeEditor().setStatusMessage("Running " + lang->name + ": " + fname);
                return;
            }

            activeEditor().setStatusMessage("No runner configured for " + lang->name + " — use Ctrl+Alt+R to configure .xell-ide/");
        }

        // Collect trace data lazily after file execution
        void collectTraceForFile(const std::string &filePath, const std::string &sourceDir = "")
        {
            std::string xellBin = findXellBinary();
            int exitCode = 0;
            std::string cmd = xellBin + " --trace-vars \"" + filePath + "\"";
            if (!sourceDir.empty())
                cmd += " --source-dir \"" + sourceDir + "\"";
            traceJsonCache_ = captureCommand(cmd, exitCode);
        }

        // Lifecycle lookup: given a variable name, extract lifecycle events from trace cache
        std::vector<std::string> lifecycleLookup(const std::string &varName) const
        {
            std::vector<std::string> result;
            if (traceJsonCache_.empty() || traceJsonCache_[0] != '[')
                return result;

            // Simple scan of the JSON trace array for entries matching this variable
            // Each entry: {"event":"VAR_BORN","line":5,"name":"x","type":"int","value":"10",...}
            size_t pos = 0;
            while (pos < traceJsonCache_.size())
            {
                pos = traceJsonCache_.find('{', pos);
                if (pos == std::string::npos)
                    break;
                size_t objEnd = traceJsonCache_.find('}', pos);
                if (objEnd == std::string::npos)
                    break;
                std::string obj = traceJsonCache_.substr(pos, objEnd - pos + 1);
                pos = objEnd + 1;

                // Quick check: does this entry's "name" match?
                size_t nameKey = obj.find("\"name\":\"");
                if (nameKey == std::string::npos)
                    continue;
                size_t nameStart = nameKey + 8;
                size_t nameEnd = obj.find('"', nameStart);
                if (nameEnd == std::string::npos)
                    continue;
                std::string entryName = obj.substr(nameStart, nameEnd - nameStart);
                if (entryName != varName)
                    continue;

                // Extract event, line, type, value, byWhom
                auto extractField = [&](const std::string &key) -> std::string
                {
                    std::string search = "\"" + key + "\":\"";
                    size_t k = obj.find(search);
                    if (k == std::string::npos)
                        return "";
                    size_t vs = k + search.size();
                    size_t ve = obj.find('"', vs);
                    if (ve == std::string::npos)
                        return "";
                    return obj.substr(vs, ve - vs);
                };
                auto extractInt = [&](const std::string &key) -> std::string
                {
                    std::string search = "\"" + key + "\":";
                    size_t k = obj.find(search);
                    if (k == std::string::npos)
                        return "";
                    size_t vs = k + search.size();
                    size_t ve = vs;
                    while (ve < obj.size() && (isdigit(obj[ve]) || obj[ve] == '-'))
                        ve++;
                    return obj.substr(vs, ve - vs);
                };

                std::string event = extractField("event");
                std::string line = extractInt("line");
                std::string type = extractField("type");
                std::string value = extractField("value");
                std::string byWhom = extractField("byWhom");

                // Format: "  5   BORN      str   \"hello\"   direct assignment"
                // Pad fields for alignment
                std::string lineStr = line;
                while (lineStr.size() < 5)
                    lineStr = " " + lineStr;

                std::string eventStr = event;
                // Shorten event names
                if (eventStr == "VAR_BORN")
                    eventStr = "BORN";
                if (eventStr == "VAR_CHANGED")
                    eventStr = "CHANGED";
                if (eventStr == "VAR_DIED")
                    eventStr = "DIED";
                while (eventStr.size() < 9)
                    eventStr += " ";

                std::string typeStr = type;
                while (typeStr.size() < 8)
                    typeStr += " ";

                std::string valStr = value;
                if (valStr.size() > 16)
                    valStr = valStr.substr(0, 13) + "...";
                while (valStr.size() < 16)
                    valStr += " ";

                result.push_back(lineStr + "  " + eventStr + typeStr + valStr + byWhom);
            }
            return result;
        }

        // ── Debug session management ─────────────────────────────────

        void handleDebugLaunch()
        {
            if (debugState_.active)
            {
                activeEditor().setStatusMessage("Debug session already active. F12 to stop.");
                return;
            }

            std::string filePath = activeEditor().getCurrentFilePath();
            if (filePath.empty())
            {
                activeEditor().setStatusMessage("Save file first to debug");
                return;
            }

            // Show bottom panel
            if (!showBottomPanel_)
            {
                showBottomPanel_ = true;
                recalcLayout();
            }

            // Clear previous state
            replPanel_.clearTimeline();
            replPanel_.clearCallStack();
            activeEditor().clearDebugLine();

            // Route via .xell-ide/launch.json if a matching configuration exists
            const LanguageConfig *detectedLang = langRegistry_.detectByPath(filePath);
            std::string langId = detectedLang ? detectedLang->id : "";
            if (const LaunchConfig *lcfg = workspaceConfig_.defaultLaunchConfig(langId))
            {
                if (!lcfg->preLaunchTask.empty())
                {
                    if (const WorkspaceTask *preTask = workspaceConfig_.findTaskByLabel(lcfg->preLaunchTask))
                    {
                        std::string preCmd = workspaceConfig_.expandVariables(preTask->command, filePath);
                        int preExit = 0;
                        captureCommand(preCmd, preExit);
                        if (preExit != 0)
                        {
                            activeEditor().setStatusMessage("❌ preLaunchTask failed: " + lcfg->preLaunchTask);
                            return;
                        }
                    }
                }
                std::string resolvedProg = workspaceConfig_.expandVariables(lcfg->program, filePath);
                if (!resolvedProg.empty())
                    filePath = resolvedProg;
            }

            // Route non-Xell languages with configured DAP adapter to DapClient
            if (const LanguageConfig *lang = detectedLang)
            {
                if (lang->id != "xell" && !lang->dap.adapter.empty())
                {
                    std::vector<int> bps1;
                    if (auto bps = activeEditor().breakpoints())
                    {
                        for (const auto &[line, type] : *bps)
                            bps1.push_back(line + 1);
                    }
                    std::string cwd = std::filesystem::path(filePath).parent_path().string();

                    dapClient_.setStoppedHandler([this](const DapStoppedState &st) {
                        debugState_.active = true;
                        debugState_.paused = true;
                        debugState_.currentLine = st.line;
                        if (st.line > 0)
                        {
                            if (!st.filePath.empty() &&
                                (!activeEditor().activeBuffer() || activeEditor().activeBuffer()->filePath() != st.filePath))
                            {
                                openFile(st.filePath);
                            }
                            activeEditor().setDebugLine(st.line - 1);
                            activeEditor().goToLine(st.line - 1);
                        }
                        std::vector<std::string> frames;
                        for (const auto &f : st.frames)
                            frames.push_back(f.name + ":" + std::to_string(f.line));
                        replPanel_.setCallStack(frames);

                        std::vector<VarEntry> vars;
                        for (const auto &v : st.variables)
                        {
                            VarEntry ve;
                            ve.name = v.name;
                            ve.type = v.type;
                            ve.value = v.value;
                            ve.scope = v.scope;
                            ve.kind = "variable";
                            vars.push_back(std::move(ve));
                        }
                        replPanel_.setVariables(std::move(vars));
                        replPanel_.appendTimelineEvent("[" + st.reason + "] line " + std::to_string(st.line));
                        activeEditor().setStatusMessage("⏸ Paused (" + st.reason + ") at line " + std::to_string(st.line));
                    });
                    dapClient_.setOutputHandler([this](const std::string &cat, const std::string &txt) {
                        if (!txt.empty())
                            replPanel_.appendTimelineEvent("[" + cat + "] " + txt);
                    });
                    dapClient_.setTerminatedHandler([this]() {
                        replPanel_.appendTimelineEvent("[session] DAP debug session ended");
                        endDebugSession();
                        activeEditor().setStatusMessage("✓ Debug session finished");
                    });

                    if (dapClient_.start(*lang, filePath, cwd, filePath, bps1))
                    {
                        usingDap_ = true;
                        debugState_.active = true;
                        debugState_.paused = false;
                        replPanel_.setActiveTab(BottomTab::TIMELINE);
                        replPanel_.appendTimelineEvent("[dap] Started " + lang->dap.adapter[0] + " for " + filePath);
                        activeEditor().setStatusMessage("🐛 DAP session started — F5:Continue F10:StepOver F11:StepIn/Out F12:Stop");
                    }
                    else
                    {
                        activeEditor().setStatusMessage("❌ Failed to start DAP adapter: " + lang->dap.adapter[0]);
                    }
                    return;
                }
            }

            std::string xellBin = findXellBinary();
            std::string sourceDir = std::filesystem::path(filePath).parent_path().string();

            // Launch xell --debug directly with fork/exec.
            // We capture stderr via a pipe to read the XELL_DEBUG_SOCKET: line.
            int stderrPipe[2];
            if (pipe(stderrPipe) != 0)
            {
                activeEditor().setStatusMessage("❌ Failed to create pipe for debug launch");
                return;
            }

            pid_t pid = fork();
            if (pid < 0)
            {
                close(stderrPipe[0]);
                close(stderrPipe[1]);
                activeEditor().setStatusMessage("❌ Failed to fork for debug launch");
                return;
            }

            if (pid == 0)
            {
                // Child process — run xell --debug <file>
                setsid();             // new process group
                close(stderrPipe[0]); // close read end

                // Redirect stderr to the pipe so parent can read XELL_DEBUG_SOCKET:
                dup2(stderrPipe[1], STDERR_FILENO);
                close(stderrPipe[1]);

                // Redirect stdout to /dev/null (trace JSON goes to stdout, we don't need it now)
                int devnull = open("/dev/null", O_WRONLY);
                if (devnull >= 0)
                {
                    dup2(devnull, STDOUT_FILENO);
                    close(devnull);
                }

                // Build args
                if (sourceDir.empty())
                    execlp(xellBin.c_str(), xellBin.c_str(), "--debug", filePath.c_str(), nullptr);
                else
                    execlp(xellBin.c_str(), xellBin.c_str(), "--debug", filePath.c_str(),
                           "--source-dir", sourceDir.c_str(), nullptr);
                _exit(127);
            }

            // Parent process
            close(stderrPipe[1]); // close write end
            debugChildPid_ = pid;

            // Read stderr from the child (non-blocking with timeout).
            // The child should write XELL_DEBUG_SOCKET:<path> very quickly.
            debugSocketPath_.clear();
            {
                // Set the read end to non-blocking
                int flags = fcntl(stderrPipe[0], F_GETFL, 0);
                fcntl(stderrPipe[0], F_SETFL, flags | O_NONBLOCK);

                std::string stderrBuf;
                char buf[512];
                int elapsed = 0;
                const int intervalUs = 20000;  // 20ms
                const int timeoutUs = 3000000; // 3 seconds

                while (elapsed < timeoutUs)
                {
                    ssize_t n = read(stderrPipe[0], buf, sizeof(buf) - 1);
                    if (n > 0)
                    {
                        buf[n] = '\0';
                        stderrBuf.append(buf, n);

                        // Check if we have the socket path line
                        const std::string prefix = "XELL_DEBUG_SOCKET:";
                        auto pos = stderrBuf.find(prefix);
                        if (pos != std::string::npos)
                        {
                            auto lineEnd = stderrBuf.find('\n', pos);
                            if (lineEnd != std::string::npos)
                                debugSocketPath_ = stderrBuf.substr(pos + prefix.size(), lineEnd - pos - prefix.size());
                            else
                                debugSocketPath_ = stderrBuf.substr(pos + prefix.size());
                            // Trim whitespace
                            while (!debugSocketPath_.empty() && (debugSocketPath_.back() == '\n' || debugSocketPath_.back() == '\r' || debugSocketPath_.back() == ' '))
                                debugSocketPath_.pop_back();
                            break;
                        }
                    }
                    else if (n == 0)
                    {
                        break; // EOF — child closed stderr
                    }
                    // else n < 0 → EAGAIN, nothing to read yet

                    usleep(intervalUs);
                    elapsed += intervalUs;
                }

                close(stderrPipe[0]);
            }

            if (debugSocketPath_.empty())
            {
                activeEditor().setStatusMessage("❌ Failed to start debug session (no socket path)");
                // Kill the child if it's still running
                if (debugChildPid_ > 0)
                {
                    kill(debugChildPid_, SIGKILL);
                    waitpid(debugChildPid_, nullptr, 0);
                    debugChildPid_ = 0;
                }
                return;
            }

            // Connect to the debug socket
            if (!debugClient_.connect(debugSocketPath_, 5000))
            {
                activeEditor().setStatusMessage("❌ Failed to connect to debug socket");
                debugSocketPath_.clear();
                if (debugChildPid_ > 0)
                {
                    kill(debugChildPid_, SIGKILL);
                    waitpid(debugChildPid_, nullptr, 0);
                    debugChildPid_ = 0;
                }
                return;
            }

            debugState_.active = true;
            debugState_.paused = true; // starts paused on first statement

            // Send any existing breakpoints to the interpreter
            auto bps = activeEditor().breakpoints();
            if (bps)
            {
                for (auto &[line, type] : *bps)
                    debugClient_.sendAddBreakpoint(line + 1, type); // 1-based
            }

            // Switch to TIMELINE tab
            replPanel_.setActiveTab(BottomTab::TIMELINE);
            replPanel_.appendTimelineEvent("[session] Debug started: " + filePath);
            activeEditor().setStatusMessage("🐛 Debug session started — F5:Continue F10:StepOver F11:StepIn/Out F12:Stop");
        }

        void syncDapBreakpoints()
        {
            if (!usingDap_)
                return;
            const TextBuffer *buf = activeEditor().activeBuffer();
            if (!buf)
                return;
            std::vector<int> bps1;
            if (auto bps = activeEditor().breakpoints())
            {
                for (const auto &[line, type] : *bps)
                    bps1.push_back(line + 1);
            }
            dapClient_.setBreakpoints(buf->filePath(), bps1);
        }

        void endDebugSession()
        {
            if (usingDap_)
            {
                dapClient_.stop();
                usingDap_ = false;
            }
            debugClient_.disconnect();
            // Kill the debug child process if still running
            if (debugChildPid_ > 0)
            {
                kill(-debugChildPid_, SIGTERM); // kill process group
                kill(debugChildPid_, SIGTERM);
                usleep(50000); // 50ms grace
                kill(-debugChildPid_, SIGKILL);
                kill(debugChildPid_, SIGKILL);
                waitpid(debugChildPid_, nullptr, 0); // reap zombie
            }
            debugState_ = DebugState{};
            debugSocketPath_.clear();
            debugChildPid_ = 0;
            activeEditor().clearDebugLine();
        }

        bool pollDebugSession()
        {
            if (!debugState_.active)
                return false;

            if (usingDap_)
                return dapClient_.poll() > 0;

            bool changed = false;

            // Poll for messages from the interpreter (non-blocking)
            std::string msg = debugClient_.tryRecv();
            while (!msg.empty())
            {
                changed = true;
                DebugState newState = DebugClient::parseState(msg);

                if (!newState.active && !newState.paused)
                {
                    // Session finished
                    replPanel_.appendTimelineEvent("[session] Debug session ended");
                    endDebugSession();
                    activeEditor().setStatusMessage("✓ Debug session finished");
                    return true;
                }

                if (newState.paused)
                {
                    debugState_ = newState;
                    int line0 = newState.currentLine - 1; // 0-based for editor
                    activeEditor().setDebugLine(line0);
                    activeEditor().goToLine(line0);

                    // Update timeline
                    std::string event = "[line " + std::to_string(newState.currentLine) +
                                        "] paused (seq:" + std::to_string(newState.sequence) +
                                        " depth:" + std::to_string(newState.depth) + ")";
                    replPanel_.appendTimelineEvent(event);

                    // Update call stack from JSON
                    updateCallStackFromJSON(newState.stackJSON);

                    activeEditor().setStatusMessage("⏸ Paused at line " + std::to_string(newState.currentLine));
                }
                else
                {
                    debugState_ = newState;
                    activeEditor().clearDebugLine();
                }

                msg = debugClient_.tryRecv();
            }

            // Check if the connection dropped (and we didn't get a clean "finished")
            if (!debugClient_.isConnected() && debugState_.active)
            {
                // Check if child process is still alive
                if (debugChildPid_ > 0)
                {
                    int status = 0;
                    pid_t result = waitpid(debugChildPid_, &status, WNOHANG);
                    if (result > 0)
                    {
                        // Child exited — program finished (socket closed before we read "finished")
                        replPanel_.appendTimelineEvent("[session] Debug session ended (process exited)");
                        endDebugSession();
                        activeEditor().setStatusMessage("✓ Debug session finished");
                        return true;
                    }
                }
                replPanel_.appendTimelineEvent("[session] Connection lost");
                endDebugSession();
                activeEditor().setStatusMessage("⚠ Debug connection lost");
                return true;
            }

            return changed;
        }

        void updateCallStackFromJSON(const std::string &json)
        {
            // Parse a JSON array of strings: ["main:1","foo:5","bar:10"]
            std::vector<std::string> frames;
            if (json.size() < 2 || json[0] != '[')
            {
                replPanel_.setCallStack(frames);
                return;
            }

            size_t pos = 1;
            while (pos < json.size())
            {
                pos = json.find('"', pos);
                if (pos == std::string::npos)
                    break;
                pos++;
                size_t end = json.find('"', pos);
                if (end == std::string::npos)
                    break;
                frames.push_back(json.substr(pos, end - pos));
                pos = end + 1;
            }

            replPanel_.setCallStack(frames);
        }

        void handleInlineEval()
        {
            if (activeEditor().activeTabIndex() < 0)
                return;

            std::string code = activeEditor().getClipboardText();
            if (code.empty())
                return;

            // Strip trailing newline for single-line eval
            while (!code.empty() && (code.back() == '\n' || code.back() == '\r'))
                code.pop_back();

            std::string result = replPanel_.evalInline(code);
            if (!result.empty())
            {
                auto cursor = activeEditor().getStatusInfo();
                int row = cursor.cursorRow - 1;
                const auto *buf = activeEditor().activeBuffer();
                int col = (buf && row >= 0 && row < buf->lineCount()) ? (int)buf->getLine(row).size() : (cursor.cursorCol - 1);
                activeEditor().setGhostText("  # → " + result, row, col);
                activeEditor().setStatusMessage("= " + result);
            }
        }

        // ── Find / Replace methods ───────────────────────────────────

        void showFindReplace(bool replaceMode)
        {
            findReplaceActive_ = true;
            findReplaceMode_ = replaceMode;
            findReplaceEditingReplace_ = false;
            findInput_.clear();
            replaceInput_.clear();
            findCursor_ = 0;
            replaceCursor_ = 0;
            findCaretResetMs_ = SDL_GetTicks();
            findMatches_.clear();
            currentMatch_ = -1;

            // Pre-fill with selected text if any (single-line)
            if (activeEditor().hasSelection())
            {
                std::string sel = activeEditor().getSelectedText();
                if (!sel.empty() && sel.find('\n') == std::string::npos)
                {
                    findInput_ = sel;
                    findCursor_ = (int)findInput_.size();
                }
            }
            updateFindMatches();
        }

        void updateFindMatches()
        {
            findMatches_.clear();
            currentMatch_ = -1;
            if (findInput_.empty())
                return;

            const auto *buf = activeEditor().activeBuffer();
            if (!buf)
                return;

            if (findUseRegex_)
            {
                try
                {
                    auto flags = std::regex::ECMAScript;
                    if (!findCaseSensitive_)
                        flags |= std::regex::icase;
                    std::regex pattern(findInput_, flags);
                    for (int row = 0; row < buf->lineCount(); row++)
                    {
                        const std::string &line = buf->getLine(row);
                        auto begin = std::sregex_iterator(line.begin(), line.end(), pattern);
                        auto end = std::sregex_iterator();
                        for (auto it = begin; it != end; ++it)
                        {
                            int len = (int)it->length();
                            if (len <= 0)
                                continue;
                            findMatches_.push_back({row, (int)it->position(), len});
                        }
                    }
                }
                catch (const std::regex_error &)
                {
                    activeEditor().setStatusMessage("Invalid regex");
                    return;
                }
            }
            else
            {
                auto toLowerStr = [](std::string s)
                {
                    for (char &ch : s)
                        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    return s;
                };
                std::string needle = findCaseSensitive_ ? findInput_ : toLowerStr(findInput_);
                for (int row = 0; row < buf->lineCount(); row++)
                {
                    const std::string &rawLine = buf->getLine(row);
                    std::string hay = findCaseSensitive_ ? rawLine : toLowerStr(rawLine);
                    size_t pos = 0;
                    while ((pos = hay.find(needle, pos)) != std::string::npos)
                    {
                        findMatches_.push_back({row, (int)pos, (int)findInput_.size()});
                        pos += std::max<size_t>(1, needle.size());
                    }
                }
            }

            if (!findMatches_.empty())
            {
                currentMatch_ = 0;
                navigateToCurrentMatch();
            }

            activeEditor().setStatusMessage(std::to_string(findMatches_.size()) + " match(es)");
        }

        void navigateToCurrentMatch()
        {
            if (currentMatch_ < 0 || currentMatch_ >= (int)findMatches_.size())
                return;
            const auto &m = findMatches_[currentMatch_];
            activeEditor().setCursorPosition(m.row, m.col);
            activeEditor().setSelection(m.row, m.col, m.row, m.col + std::max(1, m.len));
        }

        void findNext()
        {
            if (findMatches_.empty())
                return;
            currentMatch_ = (currentMatch_ + 1) % (int)findMatches_.size();
            navigateToCurrentMatch();
            activeEditor().setStatusMessage("Match " + std::to_string(currentMatch_ + 1) +
                                     "/" + std::to_string(findMatches_.size()));
        }

        void findPrev()
        {
            if (findMatches_.empty())
                return;
            currentMatch_ = (currentMatch_ - 1 + (int)findMatches_.size()) % (int)findMatches_.size();
            navigateToCurrentMatch();
            activeEditor().setStatusMessage("Match " + std::to_string(currentMatch_ + 1) +
                                     "/" + std::to_string(findMatches_.size()));
        }

        void doReplace()
        {
            if (findMatches_.empty() || currentMatch_ < 0 || currentMatch_ >= (int)findMatches_.size())
                return;

            auto *buf = activeEditor().activeBufferMut();
            if (!buf)
                return;

            const auto m = findMatches_[currentMatch_];
            BufferPos from = {m.row, m.col};
            BufferPos to = {m.row, m.col + std::max(1, m.len)};
            buf->replaceRange(from, to, replaceInput_);

            // Refresh matches
            updateFindMatches();
            notifyBufferChanged();
        }

        void doReplaceAll()
        {
            if (findMatches_.empty())
                return;

            auto *buf = activeEditor().activeBufferMut();
            if (!buf)
                return;

            int replaced = 0;
            // Replace from bottom to top so positions don't shift
            for (int i = (int)findMatches_.size() - 1; i >= 0; i--)
            {
                const auto &m = findMatches_[i];
                BufferPos from = {m.row, m.col};
                BufferPos to = {m.row, m.col + std::max(1, m.len)};
                buf->replaceRange(from, to, replaceInput_);
                replaced++;
            }

            activeEditor().setStatusMessage("Replaced " + std::to_string(replaced) + " occurrences");
            updateFindMatches();
            notifyBufferChanged();
        }

        void renderPixelFindReplace(UIRenderer &ui, const PixelRect &ws, const UITheme &theme) const
        {
            const int editorPxX = ws.x + editorRect_.x * cellW_;
            const int editorPxW = std::max(120, editorRect_.w * cellW_);
            const int cardW = std::min(430, std::max(220, editorPxW - 24));
            const int cardX = editorPxX + editorPxW - cardW - 12;
            const int cardY = ws.y + (editorRect_.y + 1) * cellH_ + 6;
            const int rowH = 30;
            const int pad = 8;
            const int gap = 6;
            const int cardH = pad * 2 + rowH + (findReplaceMode_ ? (gap + rowH) : 0);

            PixelRect card{cardX, cardY, cardW, cardH};
            findCardRect_ = {card.x - ws.x, card.y - ws.y, card.w, card.h};

            ui.drawShadow(card, 8.0f, 6, 90);
            ui.fillRoundedRect(card, 8.0f, theme.surfaces.sidebarBg.withAlpha(248));
            ui.strokeRoundedRect(card, 8.0f, theme.surfaces.borderStrong, 1.0f);

            const int textH = ui.lineHeight(UIFontRole::UIRegular);
            const int smallH = ui.lineHeight(UIFontRole::UISmall);
            const bool caretOn = (((SDL_GetTicks() - findCaretResetMs_) / 530) % 2) == 0;

            auto toRel = [&](const PixelRect &r) -> PixelRect
            {
                return {r.x - ws.x, r.y - ws.y, r.w, r.h};
            };
            auto isHovered = [&](const PixelRect &relR) -> bool
            {
                return findHoverPxX_ >= 0 && findHoverPxY_ >= 0 && relR.contains(findHoverPxX_, findHoverPxY_);
            };

            // ── Row 1: Find input + match count + Aa + .* + Prev + Next + Close ──
            const int r1Y = card.y + pad;
            const int btnSize = 24;
            const int btnY = r1Y + (rowH - btnSize) / 2;

            int rx = card.x + card.w - pad;
            PixelRect closeR{rx - btnSize, btnY, btnSize, btnSize};
            rx -= btnSize + 3;
            PixelRect nextR{rx - btnSize, btnY, btnSize, btnSize};
            rx -= btnSize + 2;
            PixelRect prevR{rx - btnSize, btnY, btnSize, btnSize};
            rx -= btnSize + 4;
            PixelRect regexR{rx - 26, btnY, 26, btnSize};
            rx -= 26 + 3;
            PixelRect caseR{rx - 26, btnY, 26, btnSize};
            rx -= 26 + 6;

            std::string matchStr = findInput_.empty() ? "" : (findMatches_.empty() ? "0/0" : (std::to_string(currentMatch_ + 1) + "/" + std::to_string(findMatches_.size())));
            int matchW = matchStr.empty() ? 0 : (ui.measureText(matchStr, UIFontRole::UISmall).first + 6);
            int matchX = rx - matchW;
            if (matchW > 0)
                rx -= matchW + 4;

            PixelRect findBox{card.x + pad, r1Y, std::max(80, rx - (card.x + pad)), rowH};
            findInputRect_ = toRel(findBox);
            findCaseBtnRect_ = toRel(caseR);
            findRegexBtnRect_ = toRel(regexR);
            findPrevBtnRect_ = toRel(prevR);
            findNextBtnRect_ = toRel(nextR);
            findCloseBtnRect_ = toRel(closeR);

            // Draw Find input box
            ui.fillRoundedRect(findBox, 6.0f, theme.controls.inputBg);
            ui.strokeRoundedRect(findBox, 6.0f,
                                 !findReplaceEditingReplace_ ? theme.controls.inputFocusBorder : theme.controls.inputBorder, 1.0f);
            ui.pushClip({findBox.x + 6, findBox.y, std::max(1, findBox.w - 12), findBox.h});
            if (findInput_.empty())
            {
                ui.drawText(findBox.x + 8, findBox.y + (findBox.h - textH) / 2,
                            "Find...", UIFontRole::UIRegular, theme.text.muted, findBox.w - 16);
            }
            else
            {
                ui.drawText(findBox.x + 8, findBox.y + (findBox.h - textH) / 2,
                            findInput_, UIFontRole::UIRegular, theme.text.primary, findBox.w - 16);
            }
            if (!findReplaceEditingReplace_ && caretOn)
            {
                int clampedCur = std::clamp(findCursor_, 0, (int)findInput_.size());
                int caretX = findBox.x + 8 + ui.measureText(findInput_.substr(0, clampedCur), UIFontRole::UIRegular).first;
                ui.fillRect({caretX, findBox.y + 6, 2, std::max(4, findBox.h - 12)}, theme.editor.cursor);
            }
            ui.popClip();

            // Match counter
            if (!matchStr.empty())
            {
                Color mCol = findMatches_.empty() ? theme.status.error : theme.text.secondary;
                ui.drawText(matchX, r1Y + (rowH - smallH) / 2, matchStr, UIFontRole::UISmall, mCol);
            }

            // Toggle buttons: Aa, .*
            auto drawToggle = [&](const PixelRect &br, const PixelRect &relR, const char *lbl, bool active)
            {
                if (active)
                {
                    ui.fillRoundedRect(br, 5.0f, theme.controls.itemSelected);
                    ui.strokeRoundedRect(br, 5.0f, theme.text.accent.withAlpha(140), 1.0f);
                }
                else if (isHovered(relR))
                {
                    ui.fillRoundedRect(br, 5.0f, theme.controls.itemHover);
                }
                int lw = ui.measureText(lbl, UIFontRole::UISmall).first;
                ui.drawText(br.x + (br.w - lw) / 2, br.y + (br.h - smallH) / 2, lbl,
                            UIFontRole::UISmall, active ? theme.text.accent : theme.text.secondary);
            };
            drawToggle(caseR, findCaseBtnRect_, "Aa", findCaseSensitive_);
            drawToggle(regexR, findRegexBtnRect_, ".*", findUseRegex_);

            // Prev / Next / Close vector icon buttons
            if (isHovered(findPrevBtnRect_))
                ui.fillRoundedRect(prevR, 5.0f, theme.controls.itemHover);
            {
                float cx = prevR.x + prevR.w * 0.5f;
                float cy = prevR.y + prevR.h * 0.5f;
                Color col = isHovered(findPrevBtnRect_) ? theme.text.primary : theme.text.secondary;
                ui.drawLineThick(cx - 3.5f, cy + 2.0f, cx, cy - 2.0f, 1.4f, col);
                ui.drawLineThick(cx, cy - 2.0f, cx + 3.5f, cy + 2.0f, 1.4f, col);
            }
            if (isHovered(findNextBtnRect_))
                ui.fillRoundedRect(nextR, 5.0f, theme.controls.itemHover);
            {
                float cx = nextR.x + nextR.w * 0.5f;
                float cy = nextR.y + nextR.h * 0.5f;
                Color col = isHovered(findNextBtnRect_) ? theme.text.primary : theme.text.secondary;
                ui.drawLineThick(cx - 3.5f, cy - 2.0f, cx, cy + 2.0f, 1.4f, col);
                ui.drawLineThick(cx, cy + 2.0f, cx + 3.5f, cy - 2.0f, 1.4f, col);
            }
            if (isHovered(findCloseBtnRect_))
                ui.fillRoundedRect(closeR, 5.0f, theme.controls.itemHover);
            {
                float cx = closeR.x + closeR.w * 0.5f;
                float cy = closeR.y + closeR.h * 0.5f;
                Color col = isHovered(findCloseBtnRect_) ? theme.status.error : theme.text.secondary;
                ui.drawLineThick(cx - 3.5f, cy - 3.5f, cx + 3.5f, cy + 3.5f, 1.4f, col);
                ui.drawLineThick(cx + 3.5f, cy - 3.5f, cx - 3.5f, cy + 3.5f, 1.4f, col);
            }

            // ── Row 2: Replace input + Repl + All ──
            if (findReplaceMode_)
            {
                const int r2Y = r1Y + rowH + gap;
                const int rBtnY = r2Y + (rowH - btnSize) / 2;
                int rrx = card.x + card.w - pad;
                PixelRect allR{rrx - 36, rBtnY, 36, btnSize};
                rrx -= 36 + 4;
                PixelRect replR{rrx - 42, rBtnY, 42, btnSize};
                rrx -= 42 + 6;
                PixelRect replBox{card.x + pad, r2Y, std::max(80, rrx - (card.x + pad)), rowH};

                replaceInputRect_ = toRel(replBox);
                replaceBtnRect_ = toRel(replR);
                replaceAllBtnRect_ = toRel(allR);

                ui.fillRoundedRect(replBox, 6.0f, theme.controls.inputBg);
                ui.strokeRoundedRect(replBox, 6.0f,
                                     findReplaceEditingReplace_ ? theme.controls.inputFocusBorder : theme.controls.inputBorder, 1.0f);
                ui.pushClip({replBox.x + 6, replBox.y, std::max(1, replBox.w - 12), replBox.h});
                if (replaceInput_.empty())
                {
                    ui.drawText(replBox.x + 8, replBox.y + (replBox.h - textH) / 2,
                                "Replace...", UIFontRole::UIRegular, theme.text.muted, replBox.w - 16);
                }
                else
                {
                    ui.drawText(replBox.x + 8, replBox.y + (replBox.h - textH) / 2,
                                replaceInput_, UIFontRole::UIRegular, theme.text.primary, replBox.w - 16);
                }
                if (findReplaceEditingReplace_ && caretOn)
                {
                    int clampedCur = std::clamp(replaceCursor_, 0, (int)replaceInput_.size());
                    int caretX = replBox.x + 8 + ui.measureText(replaceInput_.substr(0, clampedCur), UIFontRole::UIRegular).first;
                    ui.fillRect({caretX, replBox.y + 6, 2, std::max(4, replBox.h - 12)}, theme.editor.cursor);
                }
                ui.popClip();

                auto drawActionBtn = [&](const PixelRect &br, const PixelRect &relR, const char *lbl)
                {
                    bool hov = isHovered(relR);
                    ui.fillRoundedRect(br, 5.0f, hov ? theme.controls.itemSelected : theme.controls.itemHover);
                    int lw = ui.measureText(lbl, UIFontRole::UISmall).first;
                    ui.drawText(br.x + (br.w - lw) / 2, br.y + (br.h - smallH) / 2, lbl,
                                UIFontRole::UISmall, hov ? theme.text.primary : theme.text.secondary);
                };
                drawActionBtn(replR, replaceBtnRect_, "Repl");
                drawActionBtn(allR, replaceAllBtnRect_, "All");
            }
            else
            {
                replaceInputRect_ = {};
                replaceBtnRect_ = {};
                replaceAllBtnRect_ = {};
            }
        }

        // ── Overlay dialog rendering ─────────────────────────────────

        void renderTopPromptBar(std::vector<std::vector<Cell>> &cells,
                                const std::string &label,
                                const std::string &input,
                                int cursorPos) const
        {
            int barRow = editorRect_.y;
            int barStartCol = editorRect_.x;
            int barWidth = std::min(48, editorRect_.w);
            if (barRow < 0 || barRow >= totalRows_)
                return;
            Color barBg = {60, 60, 60};
            Color barFg = {220, 220, 220};
            Color labelFg = {180, 180, 220};
            for (int c = barStartCol; c < barStartCol + barWidth && c < totalCols_; c++)
            {
                cells[barRow][c].bg = barBg;
                cells[barRow][c].ch = U' ';
                cells[barRow][c].dirty = true;
            }
            int col = barStartCol + 1;
            for (char ch : label)
            {
                if (col < barStartCol + barWidth && col < totalCols_)
                {
                    cells[barRow][col].ch = static_cast<char32_t>(ch);
                    cells[barRow][col].fg = labelFg;
                    cells[barRow][col].bg = barBg;
                    col++;
                }
            }
            for (int i = 0; i < static_cast<int>(input.size()) && col < barStartCol + barWidth && col < totalCols_; ++i)
            {
                cells[barRow][col].ch = static_cast<char32_t>(input[i]);
                cells[barRow][col].fg = barFg;
                cells[barRow][col].bg = (i == cursorPos) ? Color{100, 130, 180} : barBg;
                col++;
            }
        }

        void renderGotoLineDialog(std::vector<std::vector<Cell>> &cells) const
        {
            // Render at top of editor area as a small bar
            int barRow = editorRect_.y;
            int barStartCol = editorRect_.x;
            int barWidth = std::min(40, editorRect_.w);

            if (barRow < 0 || barRow >= totalRows_)
                return;

            Color barBg = {60, 60, 60};
            Color barFg = {220, 220, 220};
            Color labelFg = {180, 180, 220};

            // Fill background
            for (int c = barStartCol; c < barStartCol + barWidth && c < totalCols_; c++)
            {
                cells[barRow][c].bg = barBg;
                cells[barRow][c].ch = U' ';
                cells[barRow][c].dirty = true;
            }

            // Label: "Go to Line: "
            std::string label = " Go to Line: ";
            int col = barStartCol;
            for (char ch : label)
            {
                if (col < totalCols_)
                {
                    cells[barRow][col].ch = (char32_t)ch;
                    cells[barRow][col].fg = labelFg;
                    cells[barRow][col].bg = barBg;
                    cells[barRow][col].dirty = true;
                    col++;
                }
            }

            // Input text
            for (char ch : gotoLineInput_)
            {
                if (col < barStartCol + barWidth && col < totalCols_)
                {
                    cells[barRow][col].ch = (char32_t)ch;
                    cells[barRow][col].fg = barFg;
                    cells[barRow][col].bg = barBg;
                    cells[barRow][col].dirty = true;
                    col++;
                }
            }

            // Cursor indicator (block)
            if (col < barStartCol + barWidth && col < totalCols_)
            {
                cells[barRow][col].ch = U'█';
                cells[barRow][col].fg = barFg;
                cells[barRow][col].bg = barBg;
                cells[barRow][col].dirty = true;
            }
        }

    };

} // namespace xterm