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
#include <unordered_set>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <atomic>
#include <functional>
#ifndef _WIN32
#include <sys/wait.h>
#endif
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

    struct GitCommandResult
    {
        int exitCode = -1;
        std::string output;
    };

    static inline std::string summarizeGitOutput(const std::string &out)
    {
        if (out.empty())
            return "";
        std::istringstream iss(out);
        std::string line, lastNonEmpty;
        while (std::getline(iss, line))
        {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
                line.pop_back();
            if (!line.empty())
                lastNonEmpty = line;
        }
        if (lastNonEmpty.size() > 120)
            return lastNonEmpty.substr(0, 117) + "...";
        return lastNonEmpty;
    }

    static inline GitCommandResult gitRunCommand(const std::string &cmd, const std::string &workDir = "")
    {
        std::string gitCmd = cmd;
        if (!workDir.empty() && cmd.substr(0, 4) == "git ")
            gitCmd = "git -C \"" + workDir + "\" " + cmd.substr(4);

#ifdef _WIN32
        std::string fullCmd = "set GIT_TERMINAL_PROMPT=0 && " + gitCmd + " <NUL 2>&1";
#else
        std::string fullCmd = "GIT_TERMINAL_PROMPT=0 GIT_SSH_COMMAND=\"${GIT_SSH_COMMAND:-ssh -o BatchMode=yes}\" " + gitCmd + " </dev/null 2>&1";
#endif

        FILE *fp = popen(fullCmd.c_str(), "r");
        if (!fp)
            return {-1, "Failed to invoke git"};

        std::string result;
        char buf[4096];
        while (fgets(buf, sizeof(buf), fp))
            result += buf;
        int rc = pclose(fp);

#ifndef _WIN32
        int exitCode = WIFEXITED(rc) ? WEXITSTATUS(rc) : rc;
#else
        int exitCode = rc;
#endif

        while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
            result.pop_back();
        return {exitCode, result};
    }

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
                std::string rawPath = line.substr(3);
                // Handle renamed entries ("old -> new")
                auto arrowPos = rawPath.find(" -> ");
                if (arrowPos != std::string::npos)
                    rawPath = rawPath.substr(arrowPos + 4);
                // Strip surrounding double quotes if git quoted a path with spaces
                if (rawPath.size() >= 2 && rawPath.front() == '"' && rawPath.back() == '"')
                    rawPath = rawPath.substr(1, rawPath.size() - 2);
                entry.path = rawPath;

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

        bool unstageAll()
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            return gitExec("git reset HEAD", cmdDir) == 0;
        }

        bool discardFile(const std::string &filePath, GitFileStatus status)
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            std::string relPath = (!filePath.empty() && filePath[0] == '/')
                                      ? makeRelative(filePath)
                                      : filePath;
            if (relPath.empty())
                return false;

            if (status == GitFileStatus::UNTRACKED)
                return gitExec("git clean -fd -- \"" + relPath + "\"", cmdDir) == 0;

            if (status == GitFileStatus::ADDED)
            {
                gitExec("git reset HEAD -- \"" + relPath + "\"", cmdDir);
                return gitExec("git clean -fd -- \"" + relPath + "\"", cmdDir) == 0;
            }

            if (gitExec("git checkout HEAD -- \"" + relPath + "\"", cmdDir) == 0)
                return true;
            return gitExec("git checkout -- \"" + relPath + "\"", cmdDir) == 0;
        }

        bool discardAll()
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            return gitExec("git checkout -- .", cmdDir) == 0;
        }

        // ── Commit ───────────────────────────────────────────────────

        GitCommandResult commitWithStatus(const std::string &message)
        {
            if (message.empty())
                return {-1, "Empty commit message"};
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            std::string msgFile = writeTempCommitMsgFile(message);
            if (msgFile.empty())
                return {-1, "Failed to write commit message file"};
            GitCommandResult res = gitRunCommand("git commit -F \"" + escapeDoubleQuoted(msgFile) + "\"", cmdDir);
            std::error_code ec;
            std::filesystem::remove(msgFile, ec);
            return res;
        }

        bool commit(const std::string &message)
        {
            return commitWithStatus(message).exitCode == 0;
        }

        GitCommandResult commitFilesWithStatus(const std::string &message, const std::vector<std::string> &paths)
        {
            if (message.empty() || paths.empty())
                return {-1, "Empty commit message or file list"};
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            std::string pathArgs;
            for (const auto &p : paths)
            {
                stageFile(p);
                std::string relPath = (!p.empty() && p[0] == '/') ? makeRelative(p) : p;
                if (!relPath.empty())
                    pathArgs += " \"" + escapeDoubleQuoted(relPath) + "\"";
            }
            if (pathArgs.empty())
                return {-1, "No valid file paths"};
            std::string msgFile = writeTempCommitMsgFile(message);
            if (msgFile.empty())
                return {-1, "Failed to write commit message file"};
            GitCommandResult res = gitRunCommand("git commit -F \"" + escapeDoubleQuoted(msgFile) + "\" --" + pathArgs, cmdDir);
            std::error_code ec;
            std::filesystem::remove(msgFile, ec);
            return res;
        }

        bool commitFiles(const std::string &message, const std::vector<std::string> &paths)
        {
            return commitFilesWithStatus(message, paths).exitCode == 0;
        }

        // ── Push/Pull ────────────────────────────────────────────────

        GitCommandResult pushWithStatus()
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            return gitRunCommand("git push", cmdDir);
        }

        GitCommandResult pullWithStatus()
        {
            const std::string &cmdDir = gitRoot_.empty() ? workDir_ : gitRoot_;
            return gitRunCommand("git pull", cmdDir);
        }

        std::string push()
        {
            return pushWithStatus().output;
        }

        std::string pull()
        {
            return pullWithStatus().output;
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

        static std::string writeTempCommitMsgFile(const std::string &message)
        {
            try
            {
                static std::atomic<uint64_t> seq{0};
                auto p = std::filesystem::temp_directory_path() /
                         ("xell_commit_msg_" + std::to_string(SDL_GetTicks()) + "_" + std::to_string(seq.fetch_add(1)) + ".txt");
                std::ofstream out(p, std::ios::binary | std::ios::trunc);
                if (!out)
                    return "";
                out.write(message.data(), static_cast<std::streamsize>(message.size()));
                out.close();
                return p.string();
            }
            catch (...)
            {
                return "";
            }
        }

        static std::string escapeDoubleQuoted(const std::string &s)
        {
            std::string escaped;
            escaped.reserve(s.size() + 8);
#ifdef _WIN32
            for (char c : s)
            {
                if (c == '"')
                    escaped += "\\\"";
                else if (c == '%')
                    escaped += "%%";
                else
                    escaped += c;
            }
#else
            for (char c : s)
            {
                if (c == '"' || c == '\\' || c == '$' || c == '`')
                    escaped += '\\';
                escaped += c;
            }
#endif
            return escaped;
        }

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
        }

        ~GitPanel() override
        {
            shutdownWorker();
        }

        PanelType type() const override { return PanelType::Git; }
        std::string title() const override { return "Git"; }

        void setOnOpenDiff(std::function<void(const std::string &)> cb)
        {
            onOpenDiff_ = std::move(cb);
        }

        void setEngine(GitEngine *engine)
        {
            waitForIdle();
            engine_ = engine;
        }

        bool isBusy() const { return inFlightCount_.load() > 0; }

        void waitForIdle()
        {
            {
                std::unique_lock<std::mutex> lock(queueMutex_);
                idleCv_.wait(lock, [this]
                             { return inFlightCount_.load() == 0 && jobQueue_.empty(); });
            }
            pollAsyncResults();
        }

        void refreshAsync()
        {
            if (!engine_ || !engine_->isGitRepo())
                return;
            enqueueGitJob("Refreshing...", [](GitEngine &) { return std::string{}; }, true, false);
        }

        // ── Refresh status ──────────────────────────────────────────

        void refresh()
        {
            if (!engine_ || !engine_->isGitRepo())
                return;

            branch_ = engine_->currentBranch();
            files_ = engine_->getStatus();
            log_ = engine_->getLog(15);

            // Prune selectedPaths_ that no longer exist in files_
            if (!selectedPaths_.empty())
            {
                std::unordered_set<std::string> present;
                present.reserve(files_.size());
                for (const auto &f : files_)
                    present.insert(f.path);
                for (auto it = selectedPaths_.begin(); it != selectedPaths_.end();)
                {
                    if (present.find(*it) == present.end())
                        it = selectedPaths_.erase(it);
                    else
                        ++it;
                }
            }

            ensureVisible();
        }

        // ── Commit message editing ──────────────────────────────────

        bool isEditingCommit() const { return editingCommit_; }

        void beginCommit(std::vector<std::string> targetPaths = {})
        {
            commitTargetPaths_ = std::move(targetPaths);
            editingCommit_ = true;
            skipNextTextInput_ = false;
            msgCursor_ = static_cast<int>(commitMsg_.size());
            caretResetMs_ = SDL_GetTicks();
        }

        void cancelCommit()
        {
            editingCommit_ = false;
            commitTargetPaths_.clear();
            lastCommitDockH_ = 0;
            lastCommitBoxRect_ = {};
            lastSendBtnRect_ = {};
            hoverSendBtn_ = false;
        }

        void submitCommit()
        {
            bool hasNonWs = false;
            for (char c : commitMsg_)
            {
                if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                {
                    hasNonWs = true;
                    break;
                }
            }
            if (!hasNonWs || !engine_)
            {
                cancelCommit();
                return;
            }

            std::string msg = commitMsg_;
            std::vector<std::string> targets = commitTargetPaths_;
            commitMsg_.clear();
            msgCursor_ = 0;
            commitTargetPaths_.clear();
            editingCommit_ = false;
            lastCommitDockH_ = 0;
            lastCommitBoxRect_ = {};
            lastSendBtnRect_ = {};
            hoverSendBtn_ = false;

            enqueueGitJob(
                "Committing...",
                [msg, targets](GitEngine &eng) -> std::string
                {
                    GitCommandResult res = targets.empty()
                                               ? eng.commitWithStatus(msg)
                                               : eng.commitFilesWithStatus(msg, targets);
                    if (res.exitCode == 0)
                        return "Committed!";
                    std::string summary = summarizeGitOutput(res.output);
                    return summary.empty() ? "Commit failed (nothing staged?)"
                                           : ("Commit failed: " + summary);
                },
                true,
                true);
        }

        void handleChar(char ch)
        {
            if (skipNextTextInput_)
            {
                skipNextTextInput_ = false;
                return;
            }
            if (!editingCommit_)
                return;
            caretResetMs_ = SDL_GetTicks();
            msgCursor_ = std::clamp(msgCursor_, 0, static_cast<int>(commitMsg_.size()));

            if (ch == '\n' || ch == '\r')
            {
                submitCommit();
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

        bool tickSmoothScroll(float dt)
        {
            bool changed = pollAsyncResults();
            float diff = scrollTarget_ - smoothScroll_;
            if (diff != 0.0f)
            {
                if (std::abs(diff) < 0.05f)
                    smoothScroll_ = scrollTarget_;
                else
                    smoothScroll_ += diff * std::min(1.0f, dt * 18.0f);
                int maxScroll = std::max(0, (int)files_.size() - visibleFileRows());
                scrollOffset_ = std::clamp((int)std::round(smoothScroll_), 0, maxScroll);
                changed = true;
            }
            return changed || isBusy();
        }

        bool hasActiveAnimation() const
        {
            return std::abs(scrollTarget_ - smoothScroll_) >= 0.05f || isBusy() || hasPendingResults();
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
                caretResetMs_ = SDL_GetTicks();
                bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;
                msgCursor_ = std::clamp(msgCursor_, 0, static_cast<int>(commitMsg_.size()));

                if (key.key == SDLK_ESCAPE ||
                    (ctrl && (key.key == SDLK_G || key.key == SDLK_LEFTBRACKET)))
                {
                    cancelCommit();
                    setStatus("Exited commit input");
                    return true;
                }

                if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
                {
                    if (shift)
                    {
                        commitMsg_.insert(msgCursor_, 1, '\n');
                        msgCursor_++;
                    }
                    else
                    {
                        submitCommit();
                    }
                    return true;
                }

                if (ctrl && key.key == SDLK_V)
                {
                    char *clip = SDL_GetClipboardText();
                    if (clip)
                    {
                        std::string s;
                        for (const char *p = clip; *p; ++p)
                        {
                            if (*p != '\r')
                                s += *p;
                        }
                        SDL_free(clip);
                        commitMsg_.insert(msgCursor_, s);
                        msgCursor_ += static_cast<int>(s.size());
                    }
                    return true;
                }

                switch (key.key)
                {
                case SDLK_BACKSPACE:
                    handleChar('\b');
                    return true;
                case SDLK_DELETE:
                    if (msgCursor_ < static_cast<int>(commitMsg_.size()))
                    {
                        int next = msgCursor_ + 1;
                        while (next < static_cast<int>(commitMsg_.size()) &&
                               (static_cast<unsigned char>(commitMsg_[next]) & 0xC0) == 0x80)
                            next++;
                        commitMsg_.erase(msgCursor_, next - msgCursor_);
                    }
                    return true;
                case SDLK_LEFT:
                    if (msgCursor_ > 0)
                    {
                        msgCursor_--;
                        while (msgCursor_ > 0 && (static_cast<unsigned char>(commitMsg_[msgCursor_]) & 0xC0) == 0x80)
                            msgCursor_--;
                    }
                    return true;
                case SDLK_RIGHT:
                    if (msgCursor_ < static_cast<int>(commitMsg_.size()))
                    {
                        msgCursor_++;
                        while (msgCursor_ < static_cast<int>(commitMsg_.size()) &&
                               (static_cast<unsigned char>(commitMsg_[msgCursor_]) & 0xC0) == 0x80)
                            msgCursor_++;
                    }
                    return true;
                case SDLK_HOME:
                    msgCursor_ = 0;
                    return true;
                case SDLK_END:
                    msgCursor_ = static_cast<int>(commitMsg_.size());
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
                    // Toggle stage/unstage on worker thread
                    if (selectedFile_ >= 0 && selectedFile_ < (int)files_.size() && engine_)
                    {
                        std::string path = files_[selectedFile_].path;
                        bool wasStaged = files_[selectedFile_].staged;
                        enqueueGitJob(
                            wasStaged ? "Unstaging..." : "Staging...",
                            [path, wasStaged](GitEngine &eng) -> std::string
                            {
                                if (wasStaged)
                                    eng.unstageFile(path);
                                else
                                    eng.stageFile(path);
                                return std::string(wasStaged ? "Unstaged: " : "Staged: ") + path;
                            });
                    }
                    return true;
                }
                break;

            case SDLK_C:
                if (!ctrl && !(key.mod & SDL_KMOD_ALT))
                {
                    beginCommit({});
                    skipNextTextInput_ = true;
                    setStatus("Commit mode (Esc / Ctrl+G to exit)");
                    return true;
                }
                break;

            case SDLK_R:
                if (!ctrl)
                {
                    enqueueGitJob("Refreshing...", [](GitEngine &) { return std::string("Refreshed"); });
                    return true;
                }
                break;

            case SDLK_A:
                if (ctrl && engine_)
                {
                    enqueueGitJob("Staging all...", [](GitEngine &eng)
                                  {
                                      eng.stageAll();
                                      return std::string("Staged all");
                                  });
                    return true;
                }
                break;

            case SDLK_P:
                if (engine_)
                {
                    enqueueGitJob(
                        "Pushing...",
                        [](GitEngine &eng) -> std::string
                        {
                            GitCommandResult res = eng.pushWithStatus();
                            std::string summary = summarizeGitOutput(res.output);
                            if (res.exitCode == 0)
                                return summary.empty() ? "Pushed" : ("Pushed: " + summary);
                            return summary.empty() ? "Push failed" : ("Push failed: " + summary);
                        },
                        true);
                    return true;
                }
                break;

            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (!commitMsg_.empty())
                    handleChar('\n');
                else
                    beginCommit({});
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
            lastPanelW_ = r.w;
            ui.pushClip(r);

            ui.fillSurface(r, theme.surfaces.sidebarBg);

            const int hdrH = theme.metrics.panelHeaderHeight; // 32
            lastHdrH_ = hdrH;
            const int rowH = std::max(theme.metrics.treeRowHeight, ui.lineHeight(UIFontRole::UIRegular) + 8);
            lastRowH_ = rowH;

            // Header bar: title + sleek Actions button
            PixelRect actBtn = topActionButtonRect(r.x, r.y, r.w, hdrH);
            int hty = r.y + (hdrH - ui.lineHeight(UIFontRole::UISmall)) / 2;
            int titleMaxW = std::max(0, actBtn.x - (r.x + 12) - 6);
            ui.drawText(r.x + 12, hty, "SOURCE CONTROL", UIFontRole::UISmall, theme.text.secondary, titleMaxW);

            if (engine_ && engine_->isGitRepo())
            {
                bool active = menuOpen_ && menuFromTopBtn_;
                Color btnBg = active ? theme.controls.itemSelected
                                     : (hoverTopActionBtn_ ? theme.controls.buttonHover : theme.controls.buttonBg);
                Color btnBorder = active ? theme.text.accent.withAlpha(160)
                                         : (hoverTopActionBtn_ ? theme.text.accent.withAlpha(120) : theme.surfaces.borderSubtle);
                Color btnFg = (active || hoverTopActionBtn_) ? theme.text.primary : theme.text.secondary;

                ui.fillRoundedRect(actBtn, 5.0f, btnBg);
                ui.strokeRoundedRect(actBtn, 5.0f, btnBorder, 1.0f);

                if (actBtn.w >= 60)
                {
                    int smallH = ui.lineHeight(UIFontRole::UISmall);
                    ui.drawText(actBtn.x + 8, actBtn.y + (actBtn.h - smallH) / 2, "Actions", UIFontRole::UISmall, btnFg);
                    // Vector down-chevron on right
                    float cx = static_cast<float>(actBtn.x + actBtn.w - 11);
                    float cy = static_cast<float>(actBtn.y) + actBtn.h * 0.5f;
                    ui.drawLineThick(cx - 3.2f, cy - 1.5f, cx, cy + 1.8f, 1.4f, btnFg);
                    ui.drawLineThick(cx, cy + 1.8f, cx + 3.2f, cy - 1.5f, 1.4f, btnFg);
                }
                else
                {
                    // Compact 3-dot icon when sidebar is very narrow
                    float cy = static_cast<float>(actBtn.y) + actBtn.h * 0.5f;
                    float cx = static_cast<float>(actBtn.x) + actBtn.w * 0.5f;
                    ui.fillCircle(cx - 4.5f, cy, 1.4f, btnFg);
                    ui.fillCircle(cx, cy, 1.4f, btnFg);
                    ui.fillCircle(cx + 4.5f, cy, 1.4f, btnFg);
                }
            }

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
            if (selectedPaths_.size() > 1)
                bText += " · " + std::to_string(selectedPaths_.size()) + " sel";
            ui.drawText(lx + 16, subY + (rowH - ui.lineHeight(UIFontRole::UIRegular)) / 2,
                        bText, UIFontRole::UIRegular, theme.text.primary, r.w - 36);
            ui.drawHairlineH(r.x, subY + rowH - 1, r.w, theme.surfaces.borderSubtle);

            const int listY = subY + rowH;
            int commitH = 0;
            if (editingCommit_)
            {
                int compW = std::max(60, r.w - 16);
                int compH = computeCommitBoxHeight(ui, compW);
                commitH = compH + 12;
                lastCommitDockH_ = commitH;
                lastCommitBoxRect_ = {8, r.h - compH - 6, compW, compH};
                lastSendBtnRect_ = {lastCommitBoxRect_.x + lastCommitBoxRect_.w - 30,
                                    lastCommitBoxRect_.y + lastCommitBoxRect_.h - 30, 24, 24};
            }
            else
            {
                lastCommitDockH_ = 0;
                lastCommitBoxRect_ = {};
                lastSendBtnRect_ = {};
            }
            const int footerH = activeStatusFooterHeight();
            PixelRect listArea{r.x, listY, r.w, std::max(0, r.y + r.h - listY - commitH - footerH)};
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

                bool isSel = isPathSelected(f.path);
                bool isHov = (idx == pixelHoverIdx_);
                if (isSel)
                {
                    Color selTop = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.16f).withAlpha(215);
                    Color selBot = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.06f).withAlpha(190);
                    ui.fillRoundedRectGradient({listArea.x + 4, ry + 1, listArea.w - 8, rowH - 2}, 3.0f, selTop, selBot);
                    ui.fillRect({listArea.x + 4, ry + 4, 2, rowH - 8}, theme.text.accent.withAlpha(220));
                }
                else if (isHov)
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

                float dotCx = static_cast<float>(listArea.x + 15);
                float dotCy = static_cast<float>(ry + rowH / 2);
                if (f.staged)
                    ui.fillCircle(dotCx, dotCy, 5.2f, theme.status.gitAdded.withAlpha(80));
                ui.fillCircle(dotCx, dotCy, 3.5f, stCol);

                int pathMaxW = isHov ? std::max(24, listArea.w - 76) : std::max(24, listArea.w - 52);
                ui.drawText(listArea.x + 25, ry + (rowH - textH) / 2, f.path, UIFontRole::UIRegular,
                            isSel ? theme.text.primary : theme.text.secondary, pathMaxW);

                // Hover + / - Quick Action Icon button (vector, unified theme)
                if (isHov)
                {
                    PixelRect qBtn = rowQuickActionRect(listArea.x, listArea.w, ry, rowH);
                    Color qBg = hoverRowActionBtn_ ? theme.controls.buttonHover : theme.controls.buttonBg;
                    Color qBorder = hoverRowActionBtn_ ? theme.text.accent.withAlpha(150) : theme.surfaces.borderSubtle;
                    Color qIcon = hoverRowActionBtn_ ? theme.text.primary : theme.text.secondary;
                    ui.fillRoundedRect(qBtn, 4.0f, qBg);
                    ui.strokeRoundedRect(qBtn, 4.0f, qBorder, 1.0f);

                    float qcx = static_cast<float>(qBtn.x) + qBtn.w * 0.5f;
                    float qcy = static_cast<float>(qBtn.y) + qBtn.h * 0.5f;
                    float arm = 3.8f;
                    ui.drawLineThick(qcx - arm, qcy, qcx + arm, qcy, 1.6f, qIcon);
                    if (!f.staged)
                        ui.drawLineThick(qcx, qcy - arm, qcx, qcy + arm, 1.6f, qIcon);
                }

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

            // Compact status / busy footer
            if (footerH > 0)
            {
                int fy = r.y + r.h - commitH - footerH;
                ui.drawHairlineH(r.x, fy, r.w, theme.surfaces.borderSubtle);
                if (isBusy())
                {
                    float pulse = 0.55f + 0.45f * std::sin(static_cast<float>(SDL_GetTicks()) * 0.01f);
                    Color dotCol = theme.text.accent.withAlpha(static_cast<uint8_t>(pulse * 255.0f));
                    ui.fillCircle(static_cast<float>(r.x + 14), static_cast<float>(fy) + footerH * 0.5f, 3.2f, dotCol);
                    ui.drawText(r.x + 23, fy + (footerH - ui.lineHeight(UIFontRole::UISmall)) / 2,
                                currentActiveOpLabel(), UIFontRole::UISmall, theme.text.primary, r.w - 32);
                }
                else
                {
                    ui.drawText(r.x + 10, fy + (footerH - ui.lineHeight(UIFontRole::UISmall)) / 2,
                                statusMessage_, UIFontRole::UISmall, theme.text.secondary, r.w - 20);
                }
            }

            // Conditional auto-expanding multi-line commit composer + Send button
            if (editingCommit_)
            {
                PixelRect comp{r.x + lastCommitBoxRect_.x, r.y + lastCommitBoxRect_.y,
                               lastCommitBoxRect_.w, lastCommitBoxRect_.h};
                ui.fillRoundedRect(comp, static_cast<float>(theme.metrics.inputRadius), theme.controls.inputBg);
                ui.strokeRoundedRect(comp, static_cast<float>(theme.metrics.inputRadius), theme.controls.inputFocusBorder, 1.0f);

                const int compTextX = comp.x + 10;
                const int compTextY = comp.y + 8;
                const int compTextW = std::max(30, comp.w - 46);
                const int regH = ui.lineHeight(UIFontRole::UIRegular);
                const bool caretOn = ((SDL_GetTicks() - caretResetMs_) / 530) % 2 == 0;

                if (commitMsg_.empty())
                {
                    std::string placeholder = commitTargetPaths_.empty()
                                                  ? "Commit msg... (Shift+Enter newline)"
                                                  : ("Commit " + std::to_string(commitTargetPaths_.size()) + " file(s)...");
                    ui.drawText(compTextX, compTextY, placeholder, UIFontRole::UIRegular, theme.text.muted, compTextW);
                    if (caretOn)
                        ui.fillRect({compTextX, compTextY + 1, 2, std::max(8, regH - 2)}, theme.editor.cursor);
                }
                else
                {
                    std::vector<size_t> lineStarts;
                    auto lines = wrapCommitLines(ui, compTextW, &lineStarts);
                    int maxVis = std::max(1, (comp.h - 16) / (regH + 3));
                    size_t caret = static_cast<size_t>(std::clamp(msgCursor_, 0, static_cast<int>(commitMsg_.size())));

                    int caretLine = -1;
                    for (int li = 0; li < static_cast<int>(lines.size()); ++li)
                    {
                        size_t ls = lineStarts[li];
                        size_t le = ls + lines[li].size();
                        bool isLast = (li + 1 == static_cast<int>(lines.size()));
                        size_t nextStart = isLast ? (commitMsg_.size() + 1) : lineStarts[li + 1];
                        if ((caret >= ls && caret < nextStart) || (isLast && caret == le))
                        {
                            caretLine = li;
                            break;
                        }
                    }

                    int startLine = std::max(0, static_cast<int>(lines.size()) - maxVis);
                    if (caretLine >= 0)
                    {
                        if (caretLine < startLine)
                            startLine = caretLine;
                        else if (caretLine >= startLine + maxVis)
                            startLine = caretLine - maxVis + 1;
                    }

                    for (int li = startLine; li < static_cast<int>(lines.size()) && (li - startLine) < maxVis; ++li)
                    {
                        int ly = compTextY + (li - startLine) * (regH + 3);
                        ui.drawText(compTextX, ly, lines[li], UIFontRole::UIRegular, theme.text.primary, compTextW);

                        if (caretOn && li == caretLine)
                        {
                            size_t ls = lineStarts[li];
                            std::string sub = lines[li].substr(0, std::min(lines[li].size(), caret - ls));
                            int cx = compTextX + ui.measureText(sub, UIFontRole::UIRegular).first;
                            if (cx < comp.x + comp.w - 36)
                                ui.fillRect({cx, ly + 1, 2, std::max(8, regH - 2)}, theme.editor.cursor);
                        }
                    }
                }

                // Send button (matches AIPanel vector paper-plane button)
                PixelRect sendBtn{r.x + lastSendBtnRect_.x, r.y + lastSendBtnRect_.y,
                                  lastSendBtnRect_.w, lastSendBtnRect_.h};
                if (hoverSendBtn_)
                {
                    Color hovTop = Color::lerp(theme.surfaces.activityBarBg, theme.text.accent, 0.18f).withAlpha(215);
                    Color hovBot = Color::lerp(theme.surfaces.activityBarBg, theme.text.accent, 0.07f).withAlpha(190);
                    ui.fillRoundedRectGradient(sendBtn, 7.0f, hovTop, hovBot);
                    ui.strokeRoundedRect(sendBtn, 7.0f, theme.text.accent.withAlpha(120), 1.0f);
                }
                else
                {
                    ui.fillRoundedRect(sendBtn, 7.0f, theme.ai.sendButtonBg);
                    ui.strokeRoundedRect(sendBtn, 7.0f, theme.surfaces.borderSubtle, 1.0f);
                }
                bool hasMsg = false;
                for (char c : commitMsg_)
                {
                    if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                    {
                        hasMsg = true;
                        break;
                    }
                }
                Color iconCol = hasMsg ? theme.ai.sendIcon : theme.text.muted;
                const float sx = static_cast<float>(sendBtn.x) + sendBtn.w * 0.5f;
                const float sy = static_cast<float>(sendBtn.y) + sendBtn.h * 0.5f;
                ui.fillTriangle({sx - 5.0f, sy - 4.5f}, {sx + 5.5f, sy}, {sx - 2.0f, sy}, iconCol);
                ui.fillTriangle({sx - 5.0f, sy + 4.5f}, {sx + 5.5f, sy}, {sx - 2.0f, sy}, iconCol);
            }

            ui.popClip();
        }

        // ── Floating Popup Menu Overlay (Top Actions & Right-Click) ─

        bool isMenuOpen() const { return menuOpen_; }

        void closeMenu()
        {
            menuOpen_ = false;
            menuHoverIdx_ = -1;
        }

        void openTopActionsMenu()
        {
            if (!engine_ || !engine_->isGitRepo())
                return;

            auto sel = selectedEntries();
            int selCount = static_cast<int>(sel.size());
            int selUnstaged = 0, selStaged = 0;
            for (const auto &e : sel)
            {
                if (e.staged)
                    selStaged++;
                else
                    selUnstaged++;
            }

            int totalUnstaged = 0, totalStaged = 0;
            for (const auto &f : files_)
            {
                if (f.staged)
                    totalStaged++;
                else
                    totalUnstaged++;
            }
            int totalFiles = static_cast<int>(files_.size());

            menuItems_.clear();
            if (selUnstaged > 0)
                menuItems_.push_back({"stage_selected", "Stage Selected (" + std::to_string(selUnstaged) + ")", "", true});
            menuItems_.push_back({"stage_all", "Stage All", "Ctrl+A", totalUnstaged > 0});
            if (selStaged > 0)
                menuItems_.push_back({"unstage_selected", "Unstage Selected (" + std::to_string(selStaged) + ")", "", true});
            menuItems_.push_back({"unstage_all", "Unstage All", "", totalStaged > 0});
            menuItems_.push_back({"sep1", "", "", false, true});
            menuItems_.push_back({"commit", "Commit...", "C", totalStaged > 0});
            if (selCount > 0)
                menuItems_.push_back({"commit_selected", "Commit Selected (" + std::to_string(selCount) + ")...", "", true});
            menuItems_.push_back({"push", "Push", "P", true});
            menuItems_.push_back({"pull", "Pull", "", true});
            menuItems_.push_back({"sep2", "", "", false, true});
            if (selCount > 0)
                menuItems_.push_back({"discard_selected", "Discard Selected (" + std::to_string(selCount) + ")", "", true, false, true});
            menuItems_.push_back({"discard_all", "Discard All Changes", "", totalFiles > 0, false, true});
            menuItems_.push_back({"sep3", "", "", false, true});
            menuItems_.push_back({"refresh", "Refresh", "R", true});

            PixelRect btn = topActionButtonRect(0, 0, lastPanelW_, lastHdrH_);
            menuAnchorX_ = btn.x;
            menuAnchorY_ = btn.y + btn.h + 4;
            menuOpen_ = true;
            menuFromTopBtn_ = true;
            menuHoverIdx_ = -1;
        }

        bool handlePixelRightClick(int px, int py)
        {
            if (!engine_ || !engine_->isGitRepo())
                return false;

            const int listY = lastHdrH_ + lastRowH_;
            const int listBottom = lastPixelHeight_ - activeCommitHeight() - activeStatusFooterHeight();
            if (py >= listY && py < listBottom)
            {
                int idx = lastTopIdx_ + (py - listY) / lastRowH_;
                if (idx >= 0 && idx < (int)files_.size())
                {
                    // Preserve multi-selection if right-clicking an already-selected row
                    if (!isPathSelected(files_[idx].path))
                    {
                        selectedPaths_.clear();
                        selectedPaths_.insert(files_[idx].path);
                        selectedFile_ = idx;
                        anchorFile_ = idx;
                    }

                    auto sel = selectedEntries();
                    int n = static_cast<int>(sel.size());
                    int unstagedCount = 0, stagedCount = 0;
                    for (const auto &e : sel)
                    {
                        if (e.staged)
                            stagedCount++;
                        else
                            unstagedCount++;
                    }

                    menuItems_.clear();
                    if (unstagedCount > 0)
                        menuItems_.push_back({"stage_selected",
                                              n > 1 ? ("Stage Selected (" + std::to_string(unstagedCount) + ")") : "Stage File",
                                              "", true});
                    if (stagedCount > 0)
                        menuItems_.push_back({"unstage_selected",
                                              n > 1 ? ("Unstage Selected (" + std::to_string(stagedCount) + ")") : "Unstage File",
                                              "", true});
                    menuItems_.push_back({"commit_selected",
                                          n > 1 ? ("Commit Selected (" + std::to_string(n) + ")...") : "Commit File...",
                                          "", true});
                    menuItems_.push_back({"sep1", "", "", false, true});
                    if (n == 1)
                        menuItems_.push_back({"open_diff", "Open Diff", "", true});
                    menuItems_.push_back({"discard_selected",
                                          n > 1 ? ("Discard Selected (" + std::to_string(n) + ")") : "Discard Changes",
                                          "", true, false, true});

                    menuAnchorX_ = px;
                    menuAnchorY_ = py;
                    menuOpen_ = true;
                    menuFromTopBtn_ = false;
                    menuHoverIdx_ = -1;
                    return true;
                }
            }

            // Empty area right-click: open general git actions menu at cursor
            openTopActionsMenu();
            menuAnchorX_ = px;
            menuAnchorY_ = py;
            menuFromTopBtn_ = false;
            return true;
        }

        bool handleMenuMotion(int mx, int my)
        {
            if (!menuOpen_)
                return false;
            int idx = menuItemIndexAt(mx, my);
            if (idx >= 0 && idx < (int)menuItems_.size() && !menuItems_[idx].separator && menuItems_[idx].enabled)
            {
                menuHoverIdx_ = idx;
                return true;
            }
            menuHoverIdx_ = -1;
            return false;
        }

        bool handleMenuClick(int mx, int my)
        {
            if (!menuOpen_)
                return false;
            int idx = menuItemIndexAt(mx, my);
            if (idx >= 0 && idx < (int)menuItems_.size() && !menuItems_[idx].separator && menuItems_[idx].enabled)
            {
                std::string actionId = menuItems_[idx].id;
                closeMenu();
                executeMenuAction(actionId);
                return true;
            }
            closeMenu();
            return true;
        }

        void executeMenuAction(const std::string &id)
        {
            if (!engine_)
                return;

            if (id == "stage_selected")
            {
                auto sel = selectedEntries();
                enqueueGitJob(
                    "Staging selected...",
                    [sel](GitEngine &eng) -> std::string
                    {
                        int count = 0;
                        for (const auto &e : sel)
                        {
                            if (!e.staged && eng.stageFile(e.path))
                                count++;
                        }
                        return "Staged " + std::to_string(count) + " file(s)";
                    });
            }
            else if (id == "stage_all")
            {
                enqueueGitJob(
                    "Staging all...",
                    [](GitEngine &eng) -> std::string
                    {
                        eng.stageAll();
                        return "Staged all";
                    });
            }
            else if (id == "unstage_selected")
            {
                auto sel = selectedEntries();
                enqueueGitJob(
                    "Unstaging selected...",
                    [sel](GitEngine &eng) -> std::string
                    {
                        int count = 0;
                        for (const auto &e : sel)
                        {
                            if (e.staged && eng.unstageFile(e.path))
                                count++;
                        }
                        return "Unstaged " + std::to_string(count) + " file(s)";
                    });
            }
            else if (id == "unstage_all")
            {
                enqueueGitJob(
                    "Unstaging all...",
                    [](GitEngine &eng) -> std::string
                    {
                        eng.unstageAll();
                        return "Unstaged all";
                    });
            }
            else if (id == "commit")
            {
                beginCommit({});
                setStatus("Enter commit message (Enter to commit, Esc to cancel)");
            }
            else if (id == "commit_selected")
            {
                auto sel = selectedEntries();
                std::vector<std::string> paths;
                paths.reserve(sel.size());
                for (const auto &e : sel)
                    paths.push_back(e.path);
                if (!paths.empty())
                {
                    beginCommit(std::move(paths));
                    setStatus("Commit " + std::to_string(commitTargetPaths_.size()) + " file(s) (Enter to commit)");
                }
            }
            else if (id == "open_diff")
            {
                auto sel = selectedEntries();
                if (sel.size() == 1 && onOpenDiff_)
                    onOpenDiff_(sel[0].path);
            }
            else if (id == "push")
            {
                enqueueGitJob(
                    "Pushing...",
                    [](GitEngine &eng) -> std::string
                    {
                        GitCommandResult res = eng.pushWithStatus();
                        std::string summary = summarizeGitOutput(res.output);
                        if (res.exitCode == 0)
                            return summary.empty() ? "Pushed" : ("Pushed: " + summary);
                        return summary.empty() ? "Push failed" : ("Push failed: " + summary);
                    });
            }
            else if (id == "pull")
            {
                enqueueGitJob(
                    "Pulling...",
                    [](GitEngine &eng) -> std::string
                    {
                        GitCommandResult res = eng.pullWithStatus();
                        std::string summary = summarizeGitOutput(res.output);
                        if (res.exitCode == 0)
                            return summary.empty() ? "Pulled" : ("Pulled: " + summary);
                        return summary.empty() ? "Pull failed" : ("Pull failed: " + summary);
                    });
            }
            else if (id == "discard_selected")
            {
                auto sel = selectedEntries();
                enqueueGitJob(
                    "Discarding selected...",
                    [sel](GitEngine &eng) -> std::string
                    {
                        int count = 0;
                        for (const auto &e : sel)
                        {
                            if (eng.discardFile(e.path, e.status))
                                count++;
                        }
                        return "Discarded " + std::to_string(count) + " file(s)";
                    },
                    true,
                    true);
            }
            else if (id == "discard_all")
            {
                enqueueGitJob(
                    "Discarding all...",
                    [](GitEngine &eng) -> std::string
                    {
                        eng.discardAll();
                        return "Discarded all changes";
                    },
                    true,
                    true);
            }
            else if (id == "refresh")
            {
                enqueueGitJob(
                    "Refreshing...",
                    [](GitEngine &) -> std::string
                    {
                        return "Refreshed";
                    });
            }
        }

        void renderPixelOverlay(UIRenderer &ui, const PixelRect &ws, const UITheme &theme) const
        {
            if (!menuOpen_ || menuItems_.empty())
                return;

            const int menuW = 224;
            const int padY = 6;
            const int itemH = 26;
            const int sepH = 9;

            int menuH = padY * 2;
            for (const auto &it : menuItems_)
                menuH += it.separator ? sepH : itemH;

            int mx = std::clamp(menuAnchorX_, 4, std::max(4, ws.w - menuW - 4));
            int my = std::clamp(menuAnchorY_, 4, std::max(4, ws.h - menuH - 4));
            lastMenuRect_ = {mx, my, menuW, menuH};

            PixelRect sr{ws.x + mx, ws.y + my, menuW, menuH};
            ui.drawShadow(sr, 8.0f, 8, 110);
            ui.fillRoundedRect(sr, 8.0f, theme.surfaces.elevatedBg.withAlpha(250));
            ui.strokeRoundedRect(sr, 8.0f, theme.surfaces.borderStrong, 1.0f);

            int cy = sr.y + padY;
            int smallH = ui.lineHeight(UIFontRole::UISmall);
            int regH = ui.lineHeight(UIFontRole::UIRegular);

            for (size_t i = 0; i < menuItems_.size(); ++i)
            {
                const auto &item = menuItems_[i];
                if (item.separator)
                {
                    ui.drawHairlineH(sr.x + 8, cy + sepH / 2, sr.w - 16, theme.surfaces.borderSubtle);
                    cy += sepH;
                    continue;
                }

                bool hovered = (static_cast<int>(i) == menuHoverIdx_ && item.enabled);
                if (hovered)
                {
                    Color hovCol = item.danger ? theme.status.error.withAlpha(45) : theme.controls.buttonHover;
                    ui.fillRoundedRect({sr.x + 4, cy + 1, sr.w - 8, itemH - 2}, 5.0f, hovCol);
                }

                Color fg = !item.enabled ? theme.text.disabled
                                         : (item.danger ? theme.status.error : theme.text.primary);
                int shortcutW = item.shortcut.empty() ? 0 : ui.measureText(item.shortcut, UIFontRole::UISmall).first + 10;
                ui.drawText(sr.x + 12, cy + (itemH - regH) / 2, item.label, UIFontRole::UIRegular,
                            fg, std::max(40, sr.w - 24 - shortcutW));

                if (!item.shortcut.empty())
                {
                    int sw = ui.measureText(item.shortcut, UIFontRole::UISmall).first;
                    ui.drawText(sr.x + sr.w - 12 - sw, cy + (itemH - smallH) / 2,
                                item.shortcut, UIFontRole::UISmall,
                                item.enabled ? theme.text.muted : theme.text.disabled);
                }

                cy += itemH;
            }
        }

        // ── Mouse Interaction ───────────────────────────────────────

        bool handlePixelClick(int px, int py, bool shift) override
        {
            return handlePixelClick(px, py, shift, false);
        }

        bool handlePixelClick(int px, int py, bool shift, bool ctrl)
        {
            const int hdrH = lastHdrH_;
            const int rowH = lastRowH_;

            // 1. Top Actions button
            if (engine_ && engine_->isGitRepo() &&
                topActionButtonRect(0, 0, lastPanelW_, hdrH).contains(px, py))
            {
                if (menuOpen_ && menuFromTopBtn_)
                    closeMenu();
                else
                    openTopActionsMenu();
                return true;
            }

            // 2. Commit composer Send button & input box (when active)
            if (editingCommit_ && lastSendBtnRect_.contains(px, py))
            {
                submitCommit();
                return true;
            }
            if (editingCommit_ && isPointInCommitBox(px, py))
            {
                editingCommit_ = true;
                caretResetMs_ = SDL_GetTicks();
                return true;
            }
            if (editingCommit_)
                cancelCommit();

            // 3. File list
            const int listY = hdrH + rowH;
            const int listBottom = lastPixelHeight_ - activeCommitHeight() - activeStatusFooterHeight();
            if (py < listY || py >= listBottom)
                return false;

            int idx = lastTopIdx_ + (py - listY) / rowH;
            if (idx < 0 || idx >= (int)files_.size())
                return false;

            int rowY = listY + (idx - lastTopIdx_) * rowH;

            // 3a. Hover + / - Quick Action button hit-test FIRST (does not open diff)
            if (engine_ && rowQuickActionRect(0, lastPanelW_, rowY, rowH).contains(px, py))
            {
                std::string path = files_[idx].path;
                bool wasStaged = files_[idx].staged;
                enqueueGitJob(
                    wasStaged ? "Unstaging..." : "Staging...",
                    [path, wasStaged](GitEngine &eng) -> std::string
                    {
                        if (wasStaged)
                            eng.unstageFile(path);
                        else
                            eng.stageFile(path);
                        return std::string(wasStaged ? "Unstaged: " : "Staged: ") + path;
                    });
                return true;
            }

            // 3b. Ctrl + Left-Click: multi-select toggle (does not open diff)
            if (ctrl)
            {
                const std::string &path = files_[idx].path;
                if (selectedPaths_.count(path))
                    selectedPaths_.erase(path);
                else
                    selectedPaths_.insert(path);
                selectedFile_ = idx;
                anchorFile_ = idx;
                ensureVisible();
                return true;
            }

            // 3c. Shift + Left-Click: contiguous range select (does not open diff)
            if (shift)
            {
                if (anchorFile_ < 0 || anchorFile_ >= (int)files_.size())
                    anchorFile_ = selectedFile_;
                int lo = std::clamp(std::min(anchorFile_, idx), 0, (int)files_.size() - 1);
                int hi = std::clamp(std::max(anchorFile_, idx), 0, (int)files_.size() - 1);
                selectedPaths_.clear();
                for (int i = lo; i <= hi; ++i)
                    selectedPaths_.insert(files_[i].path);
                selectedFile_ = idx;
                ensureVisible();
                return true;
            }

            // 3d. Plain Single Left-Click: select single file + open side-by-side diff
            selectedPaths_.clear();
            selectedPaths_.insert(files_[idx].path);
            selectedFile_ = idx;
            anchorFile_ = idx;
            ensureVisible();
            if (onOpenDiff_)
                onOpenDiff_(files_[idx].path);
            return true;
        }

        bool isPointInCommitBox(int localX, int localY) const
        {
            if (!editingCommit_)
                return false;
            if (!lastCommitBoxRect_.empty())
                return lastCommitBoxRect_.contains(localX, localY) && !lastSendBtnRect_.contains(localX, localY);
            return localY >= lastPixelHeight_ - activeCommitHeight() && localY < lastPixelHeight_;
        }

        bool isPointInInteractiveControl(int px, int py) const
        {
            if (editingCommit_ && lastSendBtnRect_.contains(px, py))
                return true;
            if (engine_ && engine_->isGitRepo() &&
                topActionButtonRect(0, 0, lastPanelW_, lastHdrH_).contains(px, py))
                return true;
            if (pixelHoverIdx_ >= 0 && pixelHoverIdx_ < (int)files_.size() && hoverRowActionBtn_)
                return true;
            return false;
        }

        void handlePixelMotion(int px, int py)
        {
            if (px < 0 || py < 0)
            {
                pixelHoverIdx_ = -1;
                hoverTopActionBtn_ = false;
                hoverRowActionBtn_ = false;
                hoverSendBtn_ = false;
                return;
            }

            hoverSendBtn_ = editingCommit_ && lastSendBtnRect_.contains(px, py);
            hoverTopActionBtn_ = (engine_ && engine_->isGitRepo() &&
                                  topActionButtonRect(0, 0, lastPanelW_, lastHdrH_).contains(px, py));

            const int listY = lastHdrH_ + lastRowH_;
            const int listBottom = lastPixelHeight_ - activeCommitHeight() - activeStatusFooterHeight();
            if (py < listY || py >= listBottom)
            {
                pixelHoverIdx_ = -1;
                hoverRowActionBtn_ = false;
                return;
            }

            int idx = lastTopIdx_ + (py - listY) / lastRowH_;
            if (idx >= 0 && idx < (int)files_.size())
            {
                pixelHoverIdx_ = idx;
                int rowY = listY + (idx - lastTopIdx_) * lastRowH_;
                hoverRowActionBtn_ = rowQuickActionRect(0, lastPanelW_, rowY, lastRowH_).contains(px, py);
            }
            else
            {
                pixelHoverIdx_ = -1;
                hoverRowActionBtn_ = false;
            }
        }

        bool handlePixelWheel(int delta, int /*px*/, int /*py*/) override
        {
            int listH = std::max(lastRowH_, lastPixelHeight_ - lastHdrH_ - lastRowH_ - activeCommitHeight() - activeStatusFooterHeight());
            int maxScroll = std::max(0, (int)files_.size() - std::max(1, listH / lastRowH_));
            scrollOffset_ = std::clamp(std::min(scrollOffset_, maxScroll) - delta, 0, maxScroll);
            lastTopIdx_ = scrollOffset_;
            return true;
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
        const std::unordered_set<std::string> &selectedPaths() const { return selectedPaths_; }

    private:
        struct GitMenuItem
        {
            std::string id;
            std::string label;
            std::string shortcut;
            bool enabled = true;
            bool separator = false;
            bool danger = false;
        };

        const ThemeData &theme_;
        GitEngine *engine_ = nullptr;

        mutable std::string branch_;
        mutable std::vector<GitFileEntry> files_;
        mutable std::vector<GitEngine::LogEntry> log_;
        mutable int selectedFile_ = 0;
        mutable int anchorFile_ = -1;
        mutable std::unordered_set<std::string> selectedPaths_;
        mutable std::vector<std::string> commitTargetPaths_;
        mutable int scrollOffset_ = 0;
        mutable float smoothScroll_ = 0.0f;
        mutable float scrollTarget_ = 0.0f;

        mutable std::string commitMsg_;
        mutable int msgCursor_ = 0;
        mutable bool editingCommit_ = false;
        bool skipNextTextInput_ = false;
        mutable std::string statusMessage_;
        mutable Uint64 statusMessageTimeMs_ = 0;
        std::function<void(const std::string &)> onOpenDiff_;

        // Popup menu state
        bool menuOpen_ = false;
        bool menuFromTopBtn_ = false;
        int menuAnchorX_ = 0;
        int menuAnchorY_ = 0;
        mutable PixelRect lastMenuRect_{};
        int menuHoverIdx_ = -1;
        std::vector<GitMenuItem> menuItems_;

        // Background worker infrastructure
        struct GitJob
        {
            std::string label;
            std::function<std::string(GitEngine &)> work;
            bool refreshAfter = true;
            bool clearSelectionOnSuccess = false;
        };

        struct GitResult
        {
            bool hasRefresh = false;
            std::string branch;
            std::vector<GitFileEntry> files;
            std::vector<GitEngine::LogEntry> log;
            std::string statusMsg;
            bool clearSelection = false;
        };

        mutable std::thread workerThread_;
        mutable std::mutex queueMutex_;
        mutable std::condition_variable workerCv_;
        mutable std::condition_variable idleCv_;
        mutable std::queue<GitJob> jobQueue_;
        mutable bool workerStop_ = false;
        mutable bool workerStarted_ = false;
        mutable std::mutex resultMutex_;
        mutable std::queue<GitResult> pendingResults_;
        mutable std::atomic<int> inFlightCount_{0};
        mutable std::mutex activeOpMutex_;
        mutable std::string activeOpLabel_;

        void ensureWorkerStarted() const
        {
            if (workerStarted_)
                return;
            workerStarted_ = true;
            workerStop_ = false;
            workerThread_ = std::thread(&GitPanel::workerLoop, const_cast<GitPanel *>(this));
        }

        void shutdownWorker()
        {
            {
                std::lock_guard<std::mutex> lock(queueMutex_);
                workerStop_ = true;
            }
            workerCv_.notify_all();
            if (workerThread_.joinable())
                workerThread_.join();
            workerStarted_ = false;
        }

        void workerLoop()
        {
            while (true)
            {
                GitJob job;
                {
                    std::unique_lock<std::mutex> lock(queueMutex_);
                    workerCv_.wait(lock, [this]
                                   { return workerStop_ || !jobQueue_.empty(); });
                    if (workerStop_ && jobQueue_.empty())
                        return;
                    job = std::move(jobQueue_.front());
                    jobQueue_.pop();
                }

                {
                    std::lock_guard<std::mutex> lk(activeOpMutex_);
                    activeOpLabel_ = job.label;
                }

                GitResult res;
                if (engine_ && engine_->isGitRepo())
                {
                    if (job.work)
                        res.statusMsg = job.work(*engine_);
                    if (job.refreshAfter)
                    {
                        res.hasRefresh = true;
                        res.branch = engine_->currentBranch();
                        res.files = engine_->getStatus();
                        res.log = engine_->getLog(15);
                    }
                    res.clearSelection = job.clearSelectionOnSuccess &&
                                         res.statusMsg.find("failed") == std::string::npos;
                }

                {
                    std::lock_guard<std::mutex> lock(resultMutex_);
                    pendingResults_.push(std::move(res));
                }

                {
                    std::lock_guard<std::mutex> lk(activeOpMutex_);
                    activeOpLabel_.clear();
                }
                inFlightCount_.fetch_sub(1);
                idleCv_.notify_all();

                SDL_Event ev{};
                ev.type = SDL_EVENT_USER;
                SDL_PushEvent(&ev);
            }
        }

        void enqueueGitJob(std::string label,
                           std::function<std::string(GitEngine &)> work,
                           bool refreshAfter = true,
                           bool clearSelectionOnSuccess = false) const
        {
            if (!engine_ || !engine_->isGitRepo())
                return;
            {
                std::lock_guard<std::mutex> lk(activeOpMutex_);
                if (activeOpLabel_.empty())
                    activeOpLabel_ = label;
            }
            {
                std::lock_guard<std::mutex> lock(queueMutex_);
                ensureWorkerStarted();
                inFlightCount_.fetch_add(1);
                jobQueue_.push(GitJob{std::move(label), std::move(work), refreshAfter, clearSelectionOnSuccess});
            }
            workerCv_.notify_one();
        }

        bool hasPendingResults() const
        {
            std::lock_guard<std::mutex> lock(resultMutex_);
            return !pendingResults_.empty();
        }

        bool pollAsyncResults() const
        {
            std::queue<GitResult> local;
            {
                std::lock_guard<std::mutex> lock(resultMutex_);
                std::swap(local, pendingResults_);
            }
            if (local.empty())
                return false;

            while (!local.empty())
            {
                GitResult res = std::move(local.front());
                local.pop();

                if (res.hasRefresh)
                {
                    branch_ = std::move(res.branch);
                    files_ = std::move(res.files);
                    log_ = std::move(res.log);

                    if (res.clearSelection)
                    {
                        selectedPaths_.clear();
                    }
                    else if (!selectedPaths_.empty())
                    {
                        std::unordered_set<std::string> present;
                        present.reserve(files_.size());
                        for (const auto &f : files_)
                            present.insert(f.path);
                        for (auto it = selectedPaths_.begin(); it != selectedPaths_.end();)
                        {
                            if (present.find(*it) == present.end())
                                it = selectedPaths_.erase(it);
                            else
                                ++it;
                        }
                    }
                    ensureVisible();
                }

                if (!res.statusMsg.empty())
                    setStatus(res.statusMsg);
            }
            return true;
        }

        std::string currentActiveOpLabel() const
        {
            std::lock_guard<std::mutex> lk(activeOpMutex_);
            return activeOpLabel_.empty() ? std::string("Working...") : activeOpLabel_;
        }

        void setStatus(const std::string &msg) const
        {
            statusMessage_ = msg;
            statusMessageTimeMs_ = SDL_GetTicks();
        }

        std::vector<std::string> wrapCommitLines(UIRenderer &ui, int textW,
                                                 std::vector<size_t> *lineStartsOut = nullptr) const
        {
            std::vector<std::string> out;
            if (lineStartsOut)
                lineStartsOut->clear();

            if (commitMsg_.empty())
            {
                out.push_back("");
                if (lineStartsOut)
                    lineStartsOut->push_back(0);
                return out;
            }

            size_t i = 0;
            while (i <= commitMsg_.size())
            {
                size_t nl = commitMsg_.find('\n', i);
                size_t segEnd = (nl == std::string::npos) ? commitMsg_.size() : nl;
                std::string seg = commitMsg_.substr(i, segEnd - i);

                if (seg.empty())
                {
                    out.push_back("");
                    if (lineStartsOut)
                        lineStartsOut->push_back(i);
                }
                else
                {
                    size_t pos = 0;
                    while (pos < seg.size())
                    {
                        size_t len = seg.size() - pos;
                        while (len > 1 && ui.measureText(seg.substr(pos, len), UIFontRole::UIRegular).first > textW)
                        {
                            --len;
                        }
                        if (pos + len < seg.size())
                        {
                            size_t sp = seg.rfind(' ', pos + len);
                            if (sp != std::string::npos && sp > pos)
                                len = sp - pos + 1;
                        }
                        out.push_back(seg.substr(pos, len));
                        if (lineStartsOut)
                            lineStartsOut->push_back(i + pos);
                        pos += len;
                    }
                }

                if (nl == std::string::npos)
                    break;
                i = nl + 1;
            }

            if (out.empty())
            {
                out.push_back("");
                if (lineStartsOut)
                    lineStartsOut->push_back(0);
            }
            return out;
        }

        int computeCommitBoxHeight(UIRenderer &ui, int availW) const
        {
            int lh = ui.lineHeight(UIFontRole::UIRegular);
            int textW = std::max(40, availW - 46);
            auto lines = wrapCommitLines(ui, textW);
            int visLines = std::clamp(static_cast<int>(lines.size()), 1, 5);
            return std::max(46, visLines * (lh + 3) + 20);
        }

        int activeCommitHeight() const
        {
            if (!editingCommit_)
                return 0;
            return lastCommitDockH_ > 0 ? lastCommitDockH_ : 58;
        }

        int activeStatusFooterHeight() const
        {
            if (isBusy())
                return 22;
            if (statusMessage_.empty())
                return 0;
            if ((SDL_GetTicks() - statusMessageTimeMs_) >= 5000)
                return 0;
            return 22;
        }

        bool isPathSelected(const std::string &path) const
        {
            return selectedPaths_.find(path) != selectedPaths_.end();
        }

        std::vector<GitFileEntry> selectedEntries() const
        {
            std::vector<GitFileEntry> out;
            for (const auto &f : files_)
            {
                if (isPathSelected(f.path))
                    out.push_back(f);
            }
            return out;
        }

        PixelRect topActionButtonRect(int panelX, int panelY, int panelW, int hdrH) const
        {
            int btnH = std::min(22, std::max(18, hdrH - 10));
            int btnW = (panelW >= 185) ? 74 : 26;
            int bx = panelX + std::max(4, panelW - btnW - 8);
            int by = panelY + (hdrH - btnH) / 2;
            return {bx, by, btnW, btnH};
        }

        PixelRect rowQuickActionRect(int listX, int listW, int rowY, int rowH) const
        {
            int sz = std::clamp(rowH - 6, 16, 20);
            int bx = listX + std::max(28, listW - 24 - sz - 4);
            int by = rowY + (rowH - sz) / 2;
            return {bx, by, sz, sz};
        }

        int menuItemIndexAt(int mx, int my) const
        {
            if (!menuOpen_ || !lastMenuRect_.contains(mx, my))
                return -1;
            const int padY = 6;
            const int itemH = 26;
            const int sepH = 9;
            int cy = lastMenuRect_.y + padY;
            for (size_t i = 0; i < menuItems_.size(); ++i)
            {
                int h = menuItems_[i].separator ? sepH : itemH;
                if (my >= cy && my < cy + h)
                    return static_cast<int>(i);
                cy += h;
            }
            return -1;
        }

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

        mutable int lastPixelHeight_ = 400;
        mutable int lastPanelW_ = 240;
        mutable int lastRowH_ = 24;
        mutable int lastTopIdx_ = 0;
        mutable int lastHdrH_ = 32;
        mutable int lastCommitDockH_ = 0;
        mutable PixelRect lastCommitBoxRect_{};
        mutable PixelRect lastSendBtnRect_{};
        mutable int pixelHoverIdx_ = -1;
        mutable bool hoverTopActionBtn_ = false;
        mutable bool hoverRowActionBtn_ = false;
        mutable bool hoverSendBtn_ = false;
        mutable Uint64 caretResetMs_ = 0;

    };

} // namespace xterm
