#pragma once

// =============================================================================
// workspace_config.hpp — 3-layer Settings, Tasks, & Launch for .xell-ide/
// =============================================================================
// Layer precedence (lowest -> highest):
//   1. Bundled defaults (assets/settings.json if present)
//   2. Global user config (~/.config/xell/settings.json)
//   3. Project workspace config (<projectRoot>/.xell-ide/settings.json)
//
// Also loads <projectRoot>/.xell-ide/tasks.json and launch.json, expands
// workspace/file variables, and scaffolds starter .xell-ide/ configs.
// =============================================================================

#include <string>
#include <vector>

#include "common/json.hpp"

namespace xterm
{
    struct WorkspaceTask
    {
        std::string label;
        std::string type = "shell";
        std::string command;
        std::string cwd;
        std::string group; // "build", "run", "test", or ""
        bool isDefault = false;
    };

    struct LaunchConfig
    {
        std::string name;
        std::string type; // "xell", "cpp", "python", "rust", "go", "pwa-node"
        std::string request = "launch";
        std::string program;
        std::vector<std::string> args;
        std::string cwd;
        std::string preLaunchTask;
    };

    class WorkspaceConfigManager
    {
    public:
        void loadWorkspace(const std::string &workspaceRoot,
                           const std::string &bundledDefaultsPath = "");

        bool reloadIfConfigFile(const std::string &filePath);

        const std::string &workspaceRoot() const { return workspaceRoot_; }
        std::string configDir() const;
        bool hasWorkspaceDir() const;

        const xell::json::Value &mergedSettings() const { return mergedSettings_; }
        const std::vector<WorkspaceTask> &tasks() const { return tasks_; }
        const std::vector<LaunchConfig> &launchConfigs() const { return launchConfigs_; }

        const WorkspaceTask *defaultBuildTask() const;
        const WorkspaceTask *defaultRunTask() const;
        const WorkspaceTask *findTaskByLabel(const std::string &label) const;
        const LaunchConfig *defaultLaunchConfig(const std::string &langType = "") const;

        // Typed helpers over mergedSettings_
        int tabSize(int fallback = 4) const;
        bool formatOnSave(bool fallback = false) const;
        std::string themeId(const std::string &fallback = "") const;
        int fontSize(int fallback = 0) const;

        // Expand ${workspaceFolder}, ${file}, ${fileBasename}, ${fileBasenameNoExtension},
        // ${fileStem}, ${fileDirname}, ${fileDir}, ${fileExtname}.
        std::string expandVariables(const std::string &text,
                                    const std::string &activeFilePath = "") const;

        // Auto-detect project type and create .xell-ide/{settings,tasks,launch,extensions}.json
        bool scaffoldWorkspace(const std::string &workspaceRoot, bool overwrite = false);

        static xell::json::Value mergeJsonObjects(const xell::json::Value &base,
                                                  const xell::json::Value &overlay);

    private:
        std::string workspaceRoot_;
        std::string bundledDefaultsPath_;
        xell::json::Value mergedSettings_;
        std::vector<WorkspaceTask> tasks_;
        std::vector<LaunchConfig> launchConfigs_;

        void loadSettingsLayers();
        void loadTasks();
        void loadLaunchConfigs();

        static xell::json::Value parseJsonFile(const std::string &path);
    };
} // namespace xterm
