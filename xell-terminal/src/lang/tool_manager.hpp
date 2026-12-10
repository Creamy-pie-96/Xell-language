#pragma once

// =============================================================================
// tool_manager.hpp — Auto-detection, caching, & sandboxed tool installer
// =============================================================================
// Production-IDE style tool lifecycle:
//   1. Checks <userConfigDir>/tool_state.json cache first (no repeated PATH scans)
//   2. Falls back to cross-platform PATH + <userConfigDir>/tools/ search
//   3. Persists "dismissed" state if user clicks [Close]
//   4. Runs non-blocking async installs into <userConfigDir>/tools/ (pip/npm/go/rustup)
//      with OS package-manager fallback, then hot-reloads language systems.
// =============================================================================

#include <chrono>
#include <future>
#include <string>
#include <unordered_map>
#include <vector>

#include "language_registry.hpp"

namespace xterm
{

    struct ToolCacheEntry
    {
        std::string path;
        std::string status; // "installed", "dismissed", "missing"
    };

    struct ToolInstallResult
    {
        bool success = false;
        std::string languageId;
        std::string languageName;
        std::string toolName;
        std::string outputLog;
        std::string errorMessage;
    };

    class ToolManager
    {
    public:
        ToolManager() = default;

        void init(const std::string &userConfigDir);

        const std::string &toolsDir() const { return toolsDir_; }
        const std::string &cachePath() const { return cachePath_; }

        bool loadCache();
        bool saveCache() const;

        /// Resolve an executable (checking cache -> managed toolsDir -> system PATH).
        /// Updates cache on hit. Returns empty string if not found.
        std::string resolveTool(const std::string &exeName);

        /// True if user previously dismissed install prompt for this language/tool key.
        bool isDismissed(const std::string &key) const;
        void setDismissed(const std::string &key, bool dismissed = true);
        void clearDismissed();

        /// Cross-platform executable lookup in managed dirs + PATH.
        std::string findInPath(const std::string &exeName) const;

        /// Check if a language has an install recipe configured.
        static bool canInstall(const LanguageConfig &lang);

        /// Build argv for installing `lang`'s tools into `toolsDir_`.
        std::vector<std::vector<std::string>> buildInstallCommands(const LanguageConfig &lang) const;

        /// Launch background installation for `lang` (and optional Tree-sitter grammar).
        bool startInstall(const LanguageConfig &lang,
                          const std::string &primaryToolName,
                          const std::string &grammarScriptPath = "",
                          bool needGrammar = false);

        bool isInstalling() const { return inFlight_; }
        const std::string &installingLanguageId() const { return installingLangId_; }

        /// Non-blocking poll on main UI thread.
        bool poll(ToolInstallResult &outResult);

        /// Helper: create a copy of `cmd` with `cmd[0]` resolved to full path if found.
        std::vector<std::string> resolveCommand(const std::vector<std::string> &cmd);

    private:
        std::string userConfigDir_;
        std::string toolsDir_;
        std::string cachePath_;
        std::unordered_map<std::string, ToolCacheEntry> cache_;

        bool inFlight_ = false;
        std::string installingLangId_;
        std::future<ToolInstallResult> future_;

        static bool isExecutableFile(const std::string &path);
        std::vector<std::string> managedBinDirs() const;
    };

} // namespace xterm
