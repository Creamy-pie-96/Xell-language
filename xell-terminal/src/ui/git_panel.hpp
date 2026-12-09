#pragma once

// =============================================================================
// git_panel.hpp — Git Integration for the Xell Terminal IDE
// =============================================================================
// Phase 5: Git gutter diff, inline diff, file explorer status, commit panel.
//
// Shells out to the git binary for all operations — no libgit2 dependency.
//
// Features:
//   5.1 — Gutter diff markers (green/red/blue bars)
//   5.2 — Inline diff view (Ctrl+D)
//   5.3 — Git status in file explorer (colored dots)
//   5.4 — Commit panel (stage, commit, push)
// =============================================================================

#include <string>
#include <vector>
#include <unordered_map>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include "../terminal/types.hpp"
#include "../theme/theme_loader.hpp"
#include "../renderer/ui_renderer.hpp"
#include "git_diff_engine.hpp"
#include "panel.hpp"

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#endif

namespace xterm
{

    // ─── File git status ─────────────────────────────────────────────────

    enum class GitFileStatus
    {
        CLEAN,
        MODIFIED,
        ADDED,
        DELETED,
        RENAMED,
        UNTRACKED,
        IGNORED,
        CONFLICT,
    };

    // ─── Git diff hunk ───────────────────────────────────────────────────

    struct DiffHunk
    {
        int oldStart = 0;
        int oldCount = 0;
        int newStart = 0;
        int newCount = 0;
        std::vector<std::pair<DiffLineStatus, std::string>> lines;
    };

    // ─── Git file entry ──────────────────────────────────────────────────

    struct GitFileEntry
    {
        std::string path;
        GitFileStatus status = GitFileStatus::CLEAN;
        bool staged = false;
    };

    // ─── Shell helper ────────────────────────────────────────────────────

    static inline std::string gitCapture(const std::string &cmd, const std::string &workDir = "")
    {
        // Use git -C for directory switching (portable, no shell cd)
        std::string fullCmd = cmd;
        if (!workDir.empty())
        {
            // If the command starts with "git ", insert -C <workDir>
            if (cmd.substr(0, 4) == "git ")
                fullCmd = "git -C \"" + workDir + "\" " + cmd.substr(4);
        }

#ifdef _WIN32
        fullCmd += " 2>NUL";
#else
        fullCmd += " 2>/dev/null";
#endif

        FILE *fp = popen(fullCmd.c_str(), "r");
        if (!fp)
            return "";

        std::string result;
        char buf[4096];
        while (fgets(buf, sizeof(buf), fp))
            result += buf;
        pclose(fp);

        while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
            result.pop_back();
        return result;
    }

    static inline int gitExec(const std::string &cmd, const std::string &workDir = "")
    {
        std::string fullCmd = cmd;
        if (!workDir.empty() && cmd.substr(0, 4) == "git ")
            fullCmd = "git -C \"" + workDir + "\" " + cmd.substr(4);
#ifdef _WIN32
        fullCmd += " >NUL 2>NUL";
#else
        fullCmd += " >/dev/null 2>/dev/null";
#endif
        FILE *fp = popen(fullCmd.c_str(), "r");
        if (!fp)
            return -1;
        char buf[256];
        while (fgets(buf, sizeof(buf), fp))
        {
        }
        return pclose(fp);
    }

    // =====================================================================
    // GitEngine — Core git operations
    // =====================================================================

    class GitEngine
    {
    public:
        void setWorkDir(const std::string &dir)
        {
            workDir_ = dir;
            detectGitRoot();
        }

        bool isGitRepo() const { return !gitRoot_.empty(); }
        const std::string &gitRoot() const { return gitRoot_; }

        // ── Branch info ─────────────────────────────────────────────

        std::string currentBranch()
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            return gitCapture("git rev-parse --abbrev-ref HEAD", cmdDir);
        }

        std::string shortHash()
        {
            return gitCapture("git rev-parse --short HEAD", workDir_);
        }

        // ── File status ─────────────────────────────────────────────

        std::vector<GitFileEntry> getStatus()
        {
            std::vector<GitFileEntry> files;
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            std::string output = gitCapture("git status --porcelain=v1", cmdDir);
            if (output.empty())
                return files;

            std::istringstream iss(output);
            std::string line;
            while (std::getline(iss, line))
            {
                if (line.size() < 4)
                    continue;

                GitFileEntry entry;
                char index = line[0];
                char worktree = line[1];
                entry.path = line.substr(3);

                // Determine status
                if (index == '?' || worktree == '?')
                    entry.status = GitFileStatus::UNTRACKED;
                else if (index == 'A' || worktree == 'A')
                    entry.status = GitFileStatus::ADDED;
                else if (index == 'D' || worktree == 'D')
                    entry.status = GitFileStatus::DELETED;
                else if (index == 'R' || worktree == 'R')
                    entry.status = GitFileStatus::RENAMED;
                else if (index == 'M' || worktree == 'M')
                    entry.status = GitFileStatus::MODIFIED;
                else if (index == 'U' || worktree == 'U')
                    entry.status = GitFileStatus::CONFLICT;

                // Staged if index shows the modification
                entry.staged = (index != ' ' && index != '?' && index != '!');

                files.push_back(entry);
            }

            return files;
        }

        // ── Get file status for a specific file ─────────────────────

        GitFileStatus getFileStatus(const std::string &filePath)
        {
            auto status = getStatus();
            for (auto &f : status)
            {
                if (filePath.find(f.path) != std::string::npos ||
                    f.path.find(std::filesystem::path(filePath).filename().string()) != std::string::npos)
                    return f.status;
            }
            return GitFileStatus::CLEAN;
        }

        // ── Gutter diff markers for a file ──────────────────────────

        std::unordered_map<int, DiffLineStatus> getGutterDiff(const std::string &filePath)
        {
            std::unordered_map<int, DiffLineStatus> markers;

            std::string relPath = makeRelative(filePath);
            if (relPath.empty())
                return markers;

            std::string output = gitCapture("git diff -U0 -- \"" + relPath + "\"", workDir_);
            if (output.empty())
                return markers;

            // Parse unified diff
            std::istringstream iss(output);
            std::string line;
            while (std::getline(iss, line))
            {
                if (line.substr(0, 3) != "@@ ")
                    continue;

                // Parse @@ -old,count +new,count @@
                int newStart = 0, newCount = 0;
                auto plusPos = line.find('+', 3);
                if (plusPos == std::string::npos)
                    continue;

                std::string newRange = line.substr(plusPos + 1);
                auto spacePos = newRange.find(' ');
                if (spacePos != std::string::npos)
                    newRange = newRange.substr(0, spacePos);

                auto commaPos = newRange.find(',');
                if (commaPos != std::string::npos)
                {
                    newStart = std::stoi(newRange.substr(0, commaPos));
                    newCount = std::stoi(newRange.substr(commaPos + 1));
                }
                else
                {
                    newStart = std::stoi(newRange);
                    newCount = 1;
                }

                // Parse old range for deletion detection
                auto minusPos = line.find('-', 3);
                int oldCount = 0;
                if (minusPos != std::string::npos && minusPos < plusPos)
                {
                    std::string oldRange = line.substr(minusPos + 1, plusPos - minusPos - 2);
                    auto oc = oldRange.find(',');
                    if (oc != std::string::npos)
                        oldCount = std::stoi(oldRange.substr(oc + 1));
                    else
                        oldCount = 1;
                }

                // Determine marker type
                if (newCount == 0 && oldCount > 0)
                {
                    // Pure deletion — mark the line after as deleted
                    markers[newStart] = DiffLineStatus::DELETED;
                }
                else if (oldCount == 0 && newCount > 0)
                {
                    // Pure addition
                    for (int i = 0; i < newCount; i++)
                        markers[newStart + i] = DiffLineStatus::ADDED;
                }
                else
                {
                    // Modification
                    for (int i = 0; i < newCount; i++)
                        markers[newStart + i] = DiffLineStatus::MODIFIED;
                }
            }

            return markers;
        }

        std::string getHeadFileContent(const std::string &filePath)
        {
            std::string relPath = makeRelative(filePath);
            if (relPath.empty())
                return "";
            return gitCapture("git show HEAD:\"" + relPath + "\" 2>/dev/null", workDir_);
        }
        const std::string &workDir() const { return workDir_; }

        // ── Full diff for inline view ────────────────────────────────

        std::vector<DiffHunk> getFileDiff(const std::string &filePath)
        {
            std::vector<DiffHunk> hunks;

            std::string relPath = makeRelative(filePath);
            if (relPath.empty())
                return hunks;

            std::string output = gitCapture("git diff -- \"" + relPath + "\"", workDir_);
            if (output.empty())
                return hunks;

            // Parse unified diff into hunks
            std::istringstream iss(output);
            std::string line;
            DiffHunk *currentHunk = nullptr;

            while (std::getline(iss, line))
            {
                if (line.substr(0, 3) == "@@ ")
                {
                    hunks.push_back({});
                    currentHunk = &hunks.back();

                    // Parse hunk header
                    auto plusPos = line.find('+', 3);
                    auto minusPos = line.find('-', 3);
                    if (minusPos != std::string::npos && plusPos != std::string::npos)
                    {
                        std::string oldRange = line.substr(minusPos + 1, plusPos - minusPos - 2);
                        std::string newRange = line.substr(plusPos + 1);
                        auto sp = newRange.find(' ');
                        if (sp != std::string::npos)
                            newRange = newRange.substr(0, sp);

                        auto oc = oldRange.find(',');
                        currentHunk->oldStart = std::stoi(oldRange.substr(0, oc != std::string::npos ? oc : oldRange.size()));
                        currentHunk->oldCount = (oc != std::string::npos) ? std::stoi(oldRange.substr(oc + 1)) : 1;

                        auto nc = newRange.find(',');
                        currentHunk->newStart = std::stoi(newRange.substr(0, nc != std::string::npos ? nc : newRange.size()));
                        currentHunk->newCount = (nc != std::string::npos) ? std::stoi(newRange.substr(nc + 1)) : 1;
                    }
                    continue;
                }

                if (!currentHunk)
                    continue;

                if (line.empty())
                {
                    currentHunk->lines.push_back({DiffLineStatus::UNCHANGED, ""});
                }
                else if (line[0] == '+')
                {
                    currentHunk->lines.push_back({DiffLineStatus::ADDED, line.substr(1)});
                }
                else if (line[0] == '-')
                {
                    currentHunk->lines.push_back({DiffLineStatus::DELETED, line.substr(1)});
                }
                else if (line[0] == ' ')
                {
                    currentHunk->lines.push_back({DiffLineStatus::UNCHANGED, line.substr(1)});
                }
            }

            return hunks;
        }

        // ── Staging operations ───────────────────────────────────────

        bool stageFile(const std::string &filePath)
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            std::string relPath = (!filePath.empty() && filePath[0] == '/')
                                      ? makeRelative(filePath)
                                      : filePath;
            return gitExec("git add -- \"" + relPath + "\"", cmdDir) == 0;
        }

        bool unstageFile(const std::string &filePath)
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            std::string relPath = (!filePath.empty() && filePath[0] == '/')
                                      ? makeRelative(filePath)
                                      : filePath;
            return gitExec("git reset HEAD -- \"" + relPath + "\"", cmdDir) == 0;
        }

        bool stageAll()
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            gitCapture("git add -A", cmdDir);
            return true;
        }

        // ── Commit ───────────────────────────────────────────────────

        bool commit(const std::string &message)
        {
            if (message.empty())
                return false;
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            // Escape message for shell (platform-aware)
            std::string escaped;
#ifdef _WIN32
            // Windows cmd.exe: escape double quotes and caret
            for (char c : message)
            {
                if (c == '"')
                    escaped += "\\\"";
                else if (c == '%')
                    escaped += "%%";
                else
                    escaped += c;
            }
#else
            // Unix: escape shell metacharacters inside double quotes
            for (char c : message)
            {
                if (c == '"' || c == '\\' || c == '$' || c == '`')
                    escaped += '\\';
                escaped += c;
            }
#endif
            std::string result = gitCapture("git commit -m \"" + escaped + "\"", cmdDir);
            return !result.empty();
        }

        // ── Push/Pull ────────────────────────────────────────────────

        std::string push()
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            return gitCapture("git push", cmdDir);
        }

        std::string pull()
        {
            return gitCapture("git pull", workDir_);
        }

        // ── Log ──────────────────────────────────────────────────────

        struct LogEntry
        {
            std::string hash;
            std::string author;
            std::string date;
            std::string message;
        };

        std::vector<LogEntry> getLog(int count = 20)
        {
            std::vector<LogEntry> entries;
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            std::string output = gitCapture(
                "git log --oneline --format=\"%h|%an|%ar|%s\" -" + std::to_string(count),
                cmdDir);

            std::istringstream iss(output);
            std::string line;
            while (std::getline(iss, line))
            {
                LogEntry entry;
                size_t p1 = line.find('|');
                size_t p2 = line.find('|', p1 + 1);
                size_t p3 = line.find('|', p2 + 1);

                if (p1 != std::string::npos && p2 != std::string::npos && p3 != std::string::npos)
                {
                    entry.hash = line.substr(0, p1);
                    entry.author = line.substr(p1 + 1, p2 - p1 - 1);
                    entry.date = line.substr(p2 + 1, p3 - p2 - 1);
                    entry.message = line.substr(p3 + 1);
                    entries.push_back(entry);
                }
            }

            return entries;
        }

    private:
        std::string workDir_;
        std::string gitRoot_;

        void detectGitRoot()
        {
            gitRoot_ = gitCapture("git rev-parse --show-toplevel", workDir_);
        }

        std::string makeRelative(const std::string &filePath)
        {
            if (gitRoot_.empty())
                return "";
            try
            {
                auto rel = std::filesystem::relative(filePath, gitRoot_);
                return rel.string();
            }
            catch (...)
            {
                return filePath;
            }
        }
    };

    // =====================================================================
    // GitGutter — Diff markers for the editor gutter
    // =====================================================================

    class GitGutter
    {
    public:
        explicit GitGutter(GitEngine &engine) : engine_(engine) {}

        void update(const std::string &filePath)
        {
            markers_ = engine_.getGutterDiff(filePath);
        }

        // Get gutter marker character and color for a line (1-based)
        struct GutterMark
        {
            char32_t ch = U' ';
            Color color = {128, 128, 128};
        };

        GutterMark getMarker(int lineNum) const
        {
            auto it = markers_.find(lineNum);
            if (it == markers_.end())
                return {};

            GutterMark mark;
            switch (it->second)
            {
            case DiffLineStatus::ADDED:
                mark.ch = U'▎';
                mark.color = {80, 200, 80}; // green
                break;
            case DiffLineStatus::DELETED:
                mark.ch = U'▸';
                mark.color = {255, 80, 80}; // red
                break;
            case DiffLineStatus::MODIFIED:
                mark.ch = U'▎';
                mark.color = {80, 150, 255}; // blue
                break;
            default:
                break;
            }
            return mark;
        }

        bool hasChanges() const { return !markers_.empty(); }

    private:
        GitEngine &engine_;
        std::unordered_map<int, DiffLineStatus> markers_;
    };

    // =====================================================================
    // GitPanel — Bottom panel for git operations
    // =====================================================================

    class GitPanel : public Panel
    {
    public:
        explicit GitPanel(const ThemeData &theme)
            : theme_(theme)
        {
            loadPanelColors();
        }

        PanelType type() const override { return PanelType::Git; }
        std::string title() const override { return "Git"; }

        void applyUITheme(const UITheme &t)
        {
            bgColor_ = t.surfaces.sidebarBg.withAlpha(255);
            fgColor_ = t.text.primary;
            selBgColor_ = t.controls.itemSelected.withAlpha(255);
            branchColor_ = t.text.accent;
            addedColor_ = t.status.gitAdded;
            modifiedColor_ = t.status.gitModified;
            deletedColor_ = t.status.gitDeleted;
            untrackedColor_ = t.text.muted;
        }

        void setOnOpenDiff(std::function<void(const std::string &)> cb)
        {
            onOpenDiff_ = std::move(cb);
        }

        void setEngine(GitEngine *engine) { engine_ = engine; }

        // ── Refresh status ──────────────────────────────────────────

        void refresh()
        {
            if (!engine_ || !engine_->isGitRepo())
                return;

            branch_ = engine_->currentBranch();
            files_ = engine_->getStatus();
            log_ = engine_->getLog(15);
            ensureVisible();
        }

        // ── Commit message editing ──────────────────────────────────

        bool isEditingCommit() const { return editingCommit_; }

        void handleChar(char ch)
        {
            if (skipNextTextInput_)
            {
                skipNextTextInput_ = false;
                return;
            }
            if (!editingCommit_)
                return;
            if (ch == '\n' || ch == '\r')
            {
                if (!commitMsg_.empty() && engine_)
                {
                    if (engine_->commit(commitMsg_))
                    {
                        commitMsg_.clear();
                        msgCursor_ = 0;
                        refresh();
                        statusMessage_ = "Committed!";
                    }
                    else
                    {
                        statusMessage_ = "Commit failed";
                    }
                    editingCommit_ = false;
                }
            }
            else if (ch == '\b' || ch == 127)
            {
                if (msgCursor_ > 0)
                {
                    int prev = msgCursor_ - 1;
                    while (prev > 0 && (static_cast<unsigned char>(commitMsg_[prev]) & 0xC0) == 0x80)
                        prev--;
                    commitMsg_.erase(prev, msgCursor_ - prev);
                    msgCursor_ = prev;
                }
            }
            else
            {
                commitMsg_.insert(msgCursor_, 1, ch);
                msgCursor_++;
            }
        }

        // ── Mouse ────────────────────────────────────────────────────

        bool handleMouseWheel(int delta) override
        {
            int maxScroll = std::max(0, (int)files_.size() - visibleFileRows());
            scrollTarget_ = std::clamp(scrollTarget_ - delta * 2.0f, 0.0f, (float)maxScroll);
            return true;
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
            int maxScroll = std::max(0, (int)files_.size() - visibleFileRows());
            scrollOffset_ = std::clamp((int)std::round(smoothScroll_), 0, maxScroll);
            return true;
        }

        bool hasActiveAnimation() const
        {
            return std::abs(scrollTarget_ - smoothScroll_) >= 0.05f;
        }

        bool handleMouseClick(int row, int col, bool shift) override
        {
            (void)shift;
            if (!engine_ || !engine_->isGitRepo())
                return false;

            if (row == 0)
            {
                refresh();
                statusMessage_ = "Refreshed";
                return true;
            }

            if (row == rect_.h - 2)
            {
                editingCommit_ = true;
                return true;
            }

            if (row >= 1 && row <= rect_.h - 3)
            {
                int idx = scrollOffset_ + (row - 1);
                if (idx >= 0 && idx < (int)files_.size())
                {
                    editingCommit_ = false;
                    if (col <= 4 || idx == selectedFile_)
                    {
                        std::string path = files_[idx].path;
                        bool wasStaged = files_[idx].staged;
                        if (wasStaged)
                            engine_->unstageFile(path);
                        else
                            engine_->stageFile(path);
                        refresh();
                        statusMessage_ = (wasStaged ? "Unstaged: " : "Staged: ") + path;
                    }
                    selectedFile_ = idx;
                    ensureVisible();
                    return true;
                }
            }

            return false;
        }

        // ── Keyboard ────────────────────────────────────────────────

        bool handleKeyDown(const SDL_Event &event) override
        {
            if (event.type != SDL_EVENT_KEY_DOWN)
                return false;

            const auto &key = event.key;
            bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;

            if (editingCommit_)
            {
                if (key.key == SDLK_ESCAPE ||
                    (ctrl && (key.key == SDLK_G || key.key == SDLK_LEFTBRACKET)))
                {
                    editingCommit_ = false;
                    statusMessage_ = "Exited commit input";
                    return true;
                }

                switch (key.key)
                {
                case SDLK_RETURN:
                case SDLK_KP_ENTER:
                    handleChar('\n');
                    return true;
                case SDLK_BACKSPACE:
                    handleChar('\b');
                    return true;
                default:
                    // Consume plain typing keys so they don't bubble out; SDL_EVENT_TEXT_INPUT will insert them.
                    return !ctrl && !(key.mod & SDL_KMOD_ALT);
                }
            }

            switch (key.key)
            {
            case SDLK_UP:
                if (selectedFile_ > 0)
                    selectedFile_--;
                ensureVisible();
                return true;

            case SDLK_DOWN:
                if (selectedFile_ < (int)files_.size() - 1)
                    selectedFile_++;
                ensureVisible();
                return true;

            case SDLK_SPACE:
            case SDLK_S:
                if (!ctrl)
                {
                    // Toggle stage/unstage
                    if (selectedFile_ >= 0 && selectedFile_ < (int)files_.size() && engine_)
                    {
                        std::string path = files_[selectedFile_].path;
                        bool wasStaged = files_[selectedFile_].staged;
                        if (wasStaged)
                            engine_->unstageFile(path);
                        else
                            engine_->stageFile(path);
                        refresh();
                        statusMessage_ = (wasStaged ? "Unstaged: " : "Staged: ") + path;
                    }
                    return true;
                }
                break;

            case SDLK_C:
                if (!ctrl && !(key.mod & SDL_KMOD_ALT))
                {
                    editingCommit_ = true;
                    skipNextTextInput_ = true;
                    statusMessage_ = "Commit mode (Esc / Ctrl+G to exit)";
                    return true;
                }
                break;

            case SDLK_R:
                if (!ctrl)
                {
                    refresh();
                    statusMessage_ = "Refreshed";
                    return true;
                }
                break;

            case SDLK_A:
                if (ctrl && engine_)
                {
                    engine_->stageAll();
                    refresh();
                    statusMessage_ = "Staged all";
                    return true;
                }
                break;

            case SDLK_P:
                if (engine_)
                {
                    statusMessage_ = engine_->push();
                    return true;
                }
                break;

            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (!commitMsg_.empty())
                    handleChar('\n');
                else
                    editingCommit_ = true;
                return true;

            case SDLK_BACKSPACE:
                if (!commitMsg_.empty())
                {
                    handleChar('\b');
                    return true;
                }
                break;

            default:
                break;
            }

            return false;
        }

        // ── Rendering ────────────────────────────────────────────────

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

            int hty = r.y + (hdrH - ui.lineHeight(UIFontRole::UISmall)) / 2;
            ui.drawText(r.x + 12, hty, "SOURCE CONTROL", UIFontRole::UISmall, theme.text.secondary, r.w - 20);
            ui.drawHairlineH(r.x, r.y + hdrH - 1, r.w, theme.surfaces.borderSubtle);

            if (!engine_ || !engine_->isGitRepo())
            {
                ui.drawText(r.x + 12, r.y + hdrH + 14, "Not a git repository", UIFontRole::UISmall, theme.text.muted, r.w - 24);
                ui.popClip();
                return;
            }

            // Branch summary row
            int subY = r.y + hdrH;
            float bcy = static_cast<float>(subY) + rowH * 0.5f;
            int lx = r.x + 12;
            ui.fillCircle(static_cast<float>(lx + 3), bcy - 3.5f, 1.8f, theme.text.accent);
            ui.fillCircle(static_cast<float>(lx + 3), bcy + 3.5f, 1.8f, theme.text.accent);
            ui.fillCircle(static_cast<float>(lx + 8), bcy - 1.0f, 1.8f, theme.text.accent);
            ui.drawLineThick(static_cast<float>(lx + 3), bcy - 2.0f, static_cast<float>(lx + 3), bcy + 2.0f, 1.2f, theme.text.accent);
            ui.drawLineThick(static_cast<float>(lx + 3), bcy + 1.5f, static_cast<float>(lx + 8), bcy - 0.5f, 1.2f, theme.text.accent);

            std::string bText = branch_ + "  (" + std::to_string(files_.size()) + " changes)";
            ui.drawText(lx + 16, subY + (rowH - ui.lineHeight(UIFontRole::UIRegular)) / 2,
                        bText, UIFontRole::UIRegular, theme.text.primary, r.w - 36);
            ui.drawHairlineH(r.x, subY + rowH - 1, r.w, theme.surfaces.borderSubtle);

            const int listY = subY + rowH;
            const int commitH = 44;
            PixelRect listArea{r.x, listY, r.w, std::max(0, r.y + r.h - listY - commitH)};
            ui.pushClip(listArea);

            int visRows = std::max(1, listArea.h / rowH + 1);
            int maxScroll = std::max(0, (int)files_.size() - std::max(1, listArea.h / rowH));
            int topIdx = std::clamp(scrollOffset_, 0, maxScroll);
            lastTopIdx_ = topIdx;
            const int textH = ui.lineHeight(UIFontRole::UIRegular);

            for (int row = 0; row < visRows; ++row)
            {
                int idx = topIdx + row;
                if (idx >= (int)files_.size())
                    break;
                const auto &f = files_[idx];
                int ry = listArea.y + row * rowH;
                if (ry >= listArea.y + listArea.h)
                    break;

                if (idx == selectedFile_)
                {
                    Color selTop = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.16f).withAlpha(215);
                    Color selBot = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.06f).withAlpha(190);
                    ui.fillRoundedRectGradient({listArea.x + 4, ry + 1, listArea.w - 8, rowH - 2}, 3.0f, selTop, selBot);
                    ui.fillRect({listArea.x + 4, ry + 4, 2, rowH - 8}, theme.text.accent.withAlpha(220));
                }
                else if (idx == pixelHoverIdx_)
                    ui.fillRoundedRect({listArea.x + 4, ry + 1, listArea.w - 8, rowH - 2}, 3.0f, theme.controls.itemHover);

                Color stCol = theme.text.secondary;
                const char *badge = "M";
                switch (f.status)
                {
                case GitFileStatus::MODIFIED: stCol = theme.status.gitModified; badge = "M"; break;
                case GitFileStatus::ADDED: stCol = theme.status.gitAdded; badge = "A"; break;
                case GitFileStatus::DELETED: stCol = theme.status.gitDeleted; badge = "D"; break;
                case GitFileStatus::RENAMED: stCol = theme.text.accent; badge = "R"; break;
                case GitFileStatus::UNTRACKED: stCol = theme.text.muted; badge = "U"; break;
                case GitFileStatus::CONFLICT: stCol = theme.status.error; badge = "!"; break;
                default: break;
                }

                ui.fillCircle(static_cast<float>(listArea.x + 15), static_cast<float>(ry + rowH / 2), 3.5f, stCol);
                ui.drawText(listArea.x + 25, ry + (rowH - textH) / 2, f.path, UIFontRole::UIRegular,
                            idx == selectedFile_ ? theme.text.primary : theme.text.secondary, listArea.w - 52);
                ui.drawText(listArea.x + listArea.w - 22, ry + (rowH - ui.lineHeight(UIFontRole::UISmall)) / 2,
                            badge, UIFontRole::UISmall, stCol);
            }
            int visCap = std::max(1, listArea.h / rowH);
            if ((int)files_.size() > visCap)
            {
                int maxScr = std::max(1, (int)files_.size() - visCap);
                float visRatio = static_cast<float>(visCap) / static_cast<float>(files_.size());
                float scrRatio = static_cast<float>(topIdx) / static_cast<float>(maxScr);
                ui.drawScrollbar({listArea.x + listArea.w - 8, listArea.y, 8, listArea.h}, visRatio, scrRatio, theme);
            }
            ui.popClip();

            // Commit input box at bottom
            PixelRect comp{r.x + 8, r.y + r.h - commitH + 6, r.w - 16, 30};
            ui.fillRoundedRect(comp, 6.0f, theme.controls.inputBg);
            ui.strokeRoundedRect(comp, 6.0f, editingCommit_ ? theme.controls.inputFocusBorder : theme.controls.inputBorder, 1.0f);
            std::string cText = commitMsg_.empty() ? "Commit message..." : commitMsg_;
            ui.drawText(comp.x + 8, comp.y + (comp.h - ui.lineHeight(UIFontRole::UIRegular)) / 2,
                        cText, UIFontRole::UIRegular,
                        commitMsg_.empty() ? theme.text.muted : theme.text.primary, comp.w - 16);

            if (editingCommit_ && (SDL_GetTicks() / 530) % 2 == 0)
            {
                std::string beforeCaret = commitMsg_.substr(0, std::min(commitMsg_.size(), static_cast<size_t>(std::max(0, msgCursor_))));
                int caretX = comp.x + 8 + ui.measureText(beforeCaret, UIFontRole::UIRegular).first;
                if (caretX < comp.x + comp.w - 6)
                    ui.fillRect({caretX, comp.y + 6, 2, std::max(4, comp.h - 12)}, theme.editor.cursor);
            }

            ui.popClip();
        }

        bool handlePixelClick(int px, int py, bool shift) override
        {
            const int hdrH = lastHdrH_;
            const int rowH = lastRowH_;
            const int listY = hdrH + rowH;
            if (py >= lastPixelHeight_ - 44)
            {
                editingCommit_ = true;
                return true;
            }
            if (py < listY)
                return false;
            editingCommit_ = false;
            int idx = lastTopIdx_ + (py - listY) / rowH;
            if (idx >= 0 && idx < (int)files_.size())
            {
                (void)shift;
                std::string path = files_[idx].path;
                selectedFile_ = idx;
                ensureVisible();
                if (engine_ && px <= 26)
                {
                    bool wasStaged = files_[idx].staged;
                    if (wasStaged)
                        engine_->unstageFile(path);
                    else
                        engine_->stageFile(path);
                    refresh();
                    statusMessage_ = (wasStaged ? "Unstaged: " : "Staged: ") + path;
                }
                else if (onOpenDiff_)
                {
                    onOpenDiff_(path);
                }
                return true;
            }
            return false;
        }

        bool isPointInCommitBox(int /*localX*/, int localY) const
        {
            return localY >= lastPixelHeight_ - 44 && localY < lastPixelHeight_;
        }

        void handlePixelMotion(int /*px*/, int py)
        {
            const int listY = lastHdrH_ + lastRowH_;
            if (py < listY || py >= lastPixelHeight_ - 44)
            {
                pixelHoverIdx_ = -1;
                return;
            }
            pixelHoverIdx_ = lastTopIdx_ + (py - listY) / lastRowH_;
        }

        bool handlePixelWheel(int delta, int /*px*/, int /*py*/) override
        {
            int maxScroll = std::max(0, (int)files_.size() - std::max(1, (lastPixelHeight_ - 100) / lastRowH_));
            scrollOffset_ = std::clamp(std::min(scrollOffset_, maxScroll) - delta, 0, maxScroll);
            lastTopIdx_ = scrollOffset_;
            return true;
        }

        std::vector<std::vector<Cell>> render() const override
        {
            int w = rect_.w;
            int h = rect_.h;
            if (w <= 0 || h <= 0)
                return {};
            std::vector<std::vector<Cell>> cells(h, std::vector<Cell>(w));

            for (int r = 0; r < h; r++)
                for (int c = 0; c < w; c++)
                {
                    cells[r][c].ch = U' ';
                    cells[r][c].bg = bgColor_;
                    cells[r][c].fg = fgColor_;
                    cells[r][c].dirty = true;
                }

            if (!engine_ || !engine_->isGitRepo())
            {
                writeString(cells, 0, 0, "Not a git repository", {128, 128, 128}, w);
                return cells;
            }

            // Row 0: Branch info
            std::string branchInfo = " ⎇ " + branch_ + " │ " + std::to_string(files_.size()) + " changes";
            writeString(cells, 0, 0, branchInfo, branchColor_, w);

            // Rows 1..N: Changed files
            int visRows = visibleFileRows();
            int maxFileRows = std::min(std::max(0, (int)files_.size() - scrollOffset_), visRows);
            for (int i = 0; i < maxFileRows; i++)
            {
                int fileIdx = scrollOffset_ + i;
                auto &f = files_[fileIdx];
                bool selected = (fileIdx == selectedFile_);

                Color bg = selected ? selBgColor_ : bgColor_;
                for (int c = 0; c < w; c++)
                    cells[i + 1][c].bg = bg;

                // Status icon
                char32_t icon = U' ';
                Color statusColor = fgColor_;
                switch (f.status)
                {
                case GitFileStatus::MODIFIED:
                    icon = U'M';
                    statusColor = modifiedColor_;
                    break;
                case GitFileStatus::ADDED:
                    icon = U'A';
                    statusColor = addedColor_;
                    break;
                case GitFileStatus::DELETED:
                    icon = U'D';
                    statusColor = deletedColor_;
                    break;
                case GitFileStatus::RENAMED:
                    icon = U'R';
                    statusColor = {86, 156, 214};
                    break;
                case GitFileStatus::UNTRACKED:
                    icon = U'U';
                    statusColor = untrackedColor_;
                    break;
                case GitFileStatus::CONFLICT:
                    icon = U'C';
                    statusColor = {255, 0, 0};
                    break;
                default:
                    break;
                }

                // Staged indicator
                char32_t stagedIcon = f.staged ? U'✓' : U' ';
                if (w > 1)
                {
                    cells[i + 1][1].ch = stagedIcon;
                    cells[i + 1][1].fg = addedColor_;
                    cells[i + 1][1].dirty = true;
                }

                if (w > 3)
                {
                    cells[i + 1][3].ch = icon;
                    cells[i + 1][3].fg = statusColor;
                    cells[i + 1][3].dirty = true;
                }

                // File path
                writeString(cells, i + 1, 5, f.path, statusColor, w);
            }

            // Commit message input (second to last row)
            int commitRow = h - 2;
            if (commitRow > 0 && commitRow < h)
            {
                if (editingCommit_)
                {
                    for (int c = 0; c < w; c++)
                        cells[commitRow][c].bg = selBgColor_;
                }
                writeString(cells, commitRow, 0, " Commit: ", editingCommit_ ? branchColor_ : Color{128, 128, 128}, w);
                {
                    size_t si = 0;
                    int col = 9;
                    while (si < commitMsg_.size() && col < w)
                    {
                        cells[commitRow][col].ch = utf8Decode(commitMsg_, si);
                        cells[commitRow][col].fg = fgColor_;
                        cells[commitRow][col].dirty = true;
                        col++;
                    }
                    if (editingCommit_ && col < w)
                    {
                        cells[commitRow][col].ch = U'_';
                        cells[commitRow][col].fg = branchColor_;
                        cells[commitRow][col].dirty = true;
                    }
                }
            }

            // Status / help (last row)
            int helpRow = h - 1;
            if (helpRow > 0 && helpRow < h)
            {
                std::string help = " s/Space:stage  c:commit  p:push  r:refresh";
                if (editingCommit_)
                    help = " Enter:commit  Esc / Ctrl+G:back";
                else if (!statusMessage_.empty())
                    help = " " + statusMessage_;
                writeString(cells, helpRow, 0, help, {100, 100, 100}, w);
            }

            return cells;
        }

        // ── Status bar info ─────────────────────────────────────────

        std::string branchForStatusBar() const
        {
            if (!engine_ || !engine_->isGitRepo())
                return "";
            return branch_;
        }

        int changedFileCount() const { return (int)files_.size(); }
        const std::vector<GitFileEntry> &changedFiles() const { return files_; }

    private:
        const ThemeData &theme_;
        GitEngine *engine_ = nullptr;

        mutable std::string branch_;
        mutable std::vector<GitFileEntry> files_;
        mutable std::vector<GitEngine::LogEntry> log_;
        mutable int selectedFile_ = 0;
        mutable int scrollOffset_ = 0;
        mutable float smoothScroll_ = 0.0f;
        mutable float scrollTarget_ = 0.0f;

        mutable std::string commitMsg_;
        mutable int msgCursor_ = 0;
        mutable bool editingCommit_ = false;
        bool skipNextTextInput_ = false;
        mutable std::string statusMessage_;
        std::function<void(const std::string &)> onOpenDiff_;

        int visibleFileRows() const { return std::max(0, rect_.h - 3); }

        void ensureVisible() const
        {
            if (files_.empty())
            {
                selectedFile_ = 0;
                scrollOffset_ = 0;
                smoothScroll_ = scrollTarget_ = 0.0f;
                return;
            }
            if (selectedFile_ < 0)
                selectedFile_ = 0;
            if (selectedFile_ >= (int)files_.size())
                selectedFile_ = (int)files_.size() - 1;

            int vis = visibleFileRows();
            if (vis > 0)
            {
                if (selectedFile_ < scrollOffset_)
                    scrollOffset_ = selectedFile_;
                if (selectedFile_ >= scrollOffset_ + vis)
                    scrollOffset_ = selectedFile_ - vis + 1;
            }
            int maxScroll = std::max(0, (int)files_.size() - vis);
            if (scrollOffset_ < 0)
                scrollOffset_ = 0;
            if (scrollOffset_ > maxScroll)
                scrollOffset_ = maxScroll;
            smoothScroll_ = scrollTarget_ = (float)scrollOffset_;
        }

        // Colors
        Color bgColor_ = {24, 24, 24};
        Color fgColor_ = {204, 204, 204};
        Color selBgColor_ = {38, 38, 50};
        Color branchColor_ = {86, 156, 214};
        Color addedColor_ = {80, 200, 80};
        Color modifiedColor_ = {229, 192, 123};
        Color deletedColor_ = {244, 71, 71};
        Color untrackedColor_ = {128, 128, 128};
        mutable int lastPixelHeight_ = 400;
        mutable int lastRowH_ = 24;
        mutable int lastTopIdx_ = 0;
        mutable int lastHdrH_ = 32;
        mutable int pixelHoverIdx_ = -1;

        void loadPanelColors()
        {
            bgColor_ = getUIColor(theme_, "terminal_bg", bgColor_);
            fgColor_ = getUIColor(theme_, "terminal_fg", fgColor_);
        }

        void writeString(std::vector<std::vector<Cell>> &cells, int row, int col,
                         const std::string &text, Color fg, int maxW) const
        {
            size_t si = 0;
            int c = col;
            while (si < text.size() && c < maxW)
            {
                if (row >= 0 && row < (int)cells.size())
                {
                    cells[row][c].ch = utf8Decode(text, si);
                    cells[row][c].fg = fg;
                    cells[row][c].dirty = true;
                }
                else
                {
                    // Still advance the decoder even if row is out of range
                    utf8Decode(text, si);
                }
                c++;
            }
        }
    };

} // namespace xterm
