#include "workspace_config.hpp"
#include "settings_paths.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace xterm
{
    namespace
    {
        void replaceAll(std::string &s, const std::string &from, const std::string &to)
        {
            if (from.empty())
                return;
            size_t pos = 0;
            while ((pos = s.find(from, pos)) != std::string::npos)
            {
                s.replace(pos, from.size(), to);
                pos += to.size();
            }
        }

        bool writeTextFile(const fs::path &p, const std::string &content, bool overwrite)
        {
            std::error_code ec;
            if (!overwrite && fs::exists(p, ec))
                return true;
            std::ofstream f(p, std::ios::binary | std::ios::trunc);
            if (!f.is_open())
                return false;
            f << content;
            return f.good();
        }
    } // namespace

    xell::json::Value WorkspaceConfigManager::parseJsonFile(const std::string &path)
    {
        if (path.empty())
            return xell::json::Value(xell::json::Object{});
        std::ifstream f(path);
        if (!f.is_open())
            return xell::json::Value(xell::json::Object{});
        std::ostringstream ss;
        ss << f.rdbuf();
        try
        {
            xell::json::Value v = xell::json::parse(ss.str());
            return v.isObject() ? v : xell::json::Value(xell::json::Object{});
        }
        catch (...)
        {
            return xell::json::Value(xell::json::Object{});
        }
    }

    xell::json::Value WorkspaceConfigManager::mergeJsonObjects(const xell::json::Value &base,
                                                               const xell::json::Value &overlay)
    {
        if (!base.isObject() || !overlay.isObject())
            return overlay.isNull() ? base : overlay;

        xell::json::Value out = base;
        for (const auto &[k, v] : overlay.asObject())
        {
            if (out.has(k) && out[k].isObject() && v.isObject())
                out[k] = mergeJsonObjects(out[k], v);
            else
                out[k] = v;
        }
        return out;
    }

    std::string WorkspaceConfigManager::configDir() const
    {
        if (workspaceRoot_.empty())
            return "";
        return (fs::path(workspaceRoot_) / ".xell-ide").string();
    }

    bool WorkspaceConfigManager::hasWorkspaceDir() const
    {
        if (workspaceRoot_.empty())
            return false;
        std::error_code ec;
        return fs::is_directory(fs::path(workspaceRoot_) / ".xell-ide", ec);
    }

    void WorkspaceConfigManager::loadWorkspace(const std::string &workspaceRoot,
                                               const std::string &bundledDefaultsPath)
    {
        workspaceRoot_ = workspaceRoot;
        if (!bundledDefaultsPath.empty())
            bundledDefaultsPath_ = bundledDefaultsPath;
        loadSettingsLayers();
        loadTasks();
        loadLaunchConfigs();
    }

    bool WorkspaceConfigManager::reloadIfConfigFile(const std::string &filePath)
    {
        if (filePath.empty())
            return false;
        std::error_code ec;
        fs::path p = fs::weakly_canonical(fs::path(filePath), ec);
        std::string norm = ec ? filePath : p.string();

        fs::path userSettings = fs::weakly_canonical(fs::path(settings_paths::getSettingsFilePath()), ec);
        if (!ec && norm == userSettings.string())
        {
            loadSettingsLayers();
            return true;
        }

        if (!workspaceRoot_.empty())
        {
            fs::path wsCfgDir = fs::weakly_canonical(fs::path(workspaceRoot_) / ".xell-ide", ec);
            if (!ec && norm.rfind(wsCfgDir.string(), 0) == 0)
            {
                std::string fname = p.filename().string();
                if (fname == "settings.json")
                    loadSettingsLayers();
                else if (fname == "tasks.json")
                    loadTasks();
                else if (fname == "launch.json")
                    loadLaunchConfigs();
                return true;
            }
        }
        return false;
    }

    void WorkspaceConfigManager::loadSettingsLayers()
    {
        xell::json::Value merged = xell::json::Value(xell::json::Object{});
        if (!bundledDefaultsPath_.empty())
            merged = mergeJsonObjects(merged, parseJsonFile(bundledDefaultsPath_));

        merged = mergeJsonObjects(merged, parseJsonFile(settings_paths::getSettingsFilePath()));

        if (!workspaceRoot_.empty())
        {
            std::string wsSettings = (fs::path(workspaceRoot_) / ".xell-ide" / "settings.json").string();
            merged = mergeJsonObjects(merged, parseJsonFile(wsSettings));
        }
        mergedSettings_ = std::move(merged);
    }

    void WorkspaceConfigManager::loadTasks()
    {
        tasks_.clear();
        if (workspaceRoot_.empty())
            return;
        std::string p = (fs::path(workspaceRoot_) / ".xell-ide" / "tasks.json").string();
        xell::json::Value root = parseJsonFile(p);
        if (!root.has("tasks") || !root["tasks"].isArray())
            return;

        for (const auto &item : root["tasks"].asArray())
        {
            if (!item.isObject())
                continue;
            WorkspaceTask t;
            t.label = item.getString("label", "");
            t.type = item.getString("type", "shell");
            t.command = item.getString("command", "");
            t.cwd = item.getString("cwd", "");
            t.group = item.getString("group", "");
            if (item.has("isDefault") && item["isDefault"].isBool())
                t.isDefault = item["isDefault"].asBool();
            if (!t.label.empty() && !t.command.empty())
                tasks_.push_back(std::move(t));
        }
    }

    void WorkspaceConfigManager::loadLaunchConfigs()
    {
        launchConfigs_.clear();
        if (workspaceRoot_.empty())
            return;
        std::string p = (fs::path(workspaceRoot_) / ".xell-ide" / "launch.json").string();
        xell::json::Value root = parseJsonFile(p);
        if (!root.has("configurations") || !root["configurations"].isArray())
            return;

        for (const auto &item : root["configurations"].asArray())
        {
            if (!item.isObject())
                continue;
            LaunchConfig cfg;
            cfg.name = item.getString("name", "");
            cfg.type = item.getString("type", "");
            cfg.request = item.getString("request", "launch");
            cfg.program = item.getString("program", "");
            cfg.cwd = item.getString("cwd", "");
            cfg.preLaunchTask = item.getString("preLaunchTask", "");
            if (item.has("args") && item["args"].isArray())
            {
                for (const auto &a : item["args"].asArray())
                {
                    if (a.isString())
                        cfg.args.push_back(a.asString());
                }
            }
            if (!cfg.name.empty() && !cfg.program.empty())
                launchConfigs_.push_back(std::move(cfg));
        }
    }

    const WorkspaceTask *WorkspaceConfigManager::defaultBuildTask() const
    {
        const WorkspaceTask *firstBuild = nullptr;
        for (const auto &t : tasks_)
        {
            if (t.group == "build")
            {
                if (t.isDefault)
                    return &t;
                if (!firstBuild)
                    firstBuild = &t;
            }
        }
        return firstBuild;
    }

    const WorkspaceTask *WorkspaceConfigManager::defaultRunTask() const
    {
        for (const auto &t : tasks_)
        {
            if (t.group == "run" && t.isDefault)
                return &t;
        }
        return nullptr;
    }

    const WorkspaceTask *WorkspaceConfigManager::findTaskByLabel(const std::string &label) const
    {
        for (const auto &t : tasks_)
        {
            if (t.label == label)
                return &t;
        }
        return nullptr;
    }

    const LaunchConfig *WorkspaceConfigManager::defaultLaunchConfig(const std::string &langType) const
    {
        if (launchConfigs_.empty())
            return nullptr;
        if (!langType.empty())
        {
            for (const auto &c : launchConfigs_)
            {
                if (c.type == langType)
                    return &c;
            }
        }
        return &launchConfigs_.front();
    }

    int WorkspaceConfigManager::tabSize(int fallback) const
    {
        if (mergedSettings_.has("editor") && mergedSettings_["editor"].isObject() &&
            mergedSettings_["editor"].has("tabSize") && mergedSettings_["editor"]["tabSize"].isInt())
            return static_cast<int>(mergedSettings_["editor"]["tabSize"].asInt());
        if (mergedSettings_.has("tabSize") && mergedSettings_["tabSize"].isInt())
            return static_cast<int>(mergedSettings_["tabSize"].asInt());
        return fallback;
    }

    bool WorkspaceConfigManager::formatOnSave(bool fallback) const
    {
        if (mergedSettings_.has("editor") && mergedSettings_["editor"].isObject() &&
            mergedSettings_["editor"].has("formatOnSave") && mergedSettings_["editor"]["formatOnSave"].isBool())
            return mergedSettings_["editor"]["formatOnSave"].asBool();
        if (mergedSettings_.has("formatOnSave") && mergedSettings_["formatOnSave"].isBool())
            return mergedSettings_["formatOnSave"].asBool();
        return fallback;
    }

    std::string WorkspaceConfigManager::themeId(const std::string &fallback) const
    {
        if (mergedSettings_.has("uiThemeId") && mergedSettings_["uiThemeId"].isString())
            return mergedSettings_["uiThemeId"].asString();
        if (mergedSettings_.has("theme") && mergedSettings_["theme"].isString())
            return mergedSettings_["theme"].asString();
        return fallback;
    }

    int WorkspaceConfigManager::fontSize(int fallback) const
    {
        if (mergedSettings_.has("editor") && mergedSettings_["editor"].isObject() &&
            mergedSettings_["editor"].has("fontSize") && mergedSettings_["editor"]["fontSize"].isInt())
            return static_cast<int>(mergedSettings_["editor"]["fontSize"].asInt());
        if (mergedSettings_.has("fontSize") && mergedSettings_["fontSize"].isInt())
            return static_cast<int>(mergedSettings_["fontSize"].asInt());
        return fallback;
    }

    std::string WorkspaceConfigManager::expandVariables(const std::string &text,
                                                        const std::string &activeFilePath) const
    {
        std::string out = text;
        replaceAll(out, "${workspaceFolder}", workspaceRoot_);
        replaceAll(out, "${workspaceRoot}", workspaceRoot_);
        std::error_code tmpEc;
        std::string tmpDir = fs::temp_directory_path(tmpEc).string();
        if (!tmpDir.empty() && (tmpDir.back() == '/' || tmpDir.back() == '\\'))
            tmpDir.pop_back();
        replaceAll(out, "${tempDir}", tmpDir.empty() ? "/tmp" : tmpDir);

        if (!activeFilePath.empty())
        {
            fs::path fp(activeFilePath);
            replaceAll(out, "${file}", activeFilePath);
            replaceAll(out, "${fileBasename}", fp.filename().string());
            replaceAll(out, "${fileBasenameNoExtension}", fp.stem().string());
            replaceAll(out, "${fileStem}", fp.stem().string());
            replaceAll(out, "${fileDirname}", fp.parent_path().string());
            replaceAll(out, "${fileDir}", fp.parent_path().string());
            replaceAll(out, "${fileExtname}", fp.extension().string());
        }
        return out;
    }

    bool WorkspaceConfigManager::scaffoldWorkspace(const std::string &workspaceRoot, bool overwrite)
    {
        if (workspaceRoot.empty())
            return false;

        std::error_code ec;
        fs::path root(workspaceRoot);
        fs::path dir = root / ".xell-ide";
        fs::create_directories(dir, ec);
        if (ec)
            return false;

        bool hasCMake = fs::exists(root / "CMakeLists.txt", ec);
        bool hasCargo = fs::exists(root / "Cargo.toml", ec);
        bool hasPython = fs::exists(root / "pyproject.toml", ec) || fs::exists(root / "requirements.txt", ec);
        bool hasNode = fs::exists(root / "package.json", ec);

        std::string settingsJson =
            "{\n"
            "  \"editor\": {\n"
            "    \"tabSize\": 4,\n"
            "    \"formatOnSave\": false\n"
            "  }\n"
            "}\n";

        std::ostringstream tasks;
        tasks << "{\n  \"version\": \"1.0\",\n  \"tasks\": [\n";
        std::vector<std::string> taskEntries;
        if (hasCMake)
        {
            taskEntries.push_back(
                "    {\n"
                "      \"label\": \"Build (CMake)\",\n"
                "      \"type\": \"shell\",\n"
                "      \"command\": \"cmake --build build -j$(nproc)\",\n"
                "      \"cwd\": \"${workspaceFolder}\",\n"
                "      \"group\": \"build\",\n"
                "      \"isDefault\": true\n"
                "    }");
            taskEntries.push_back(
                "    {\n"
                "      \"label\": \"Configure CMake\",\n"
                "      \"type\": \"shell\",\n"
                "      \"command\": \"cmake -B build\",\n"
                "      \"cwd\": \"${workspaceFolder}\",\n"
                "      \"group\": \"build\"\n"
                "    }");
        }
        if (hasCargo)
        {
            taskEntries.push_back(
                "    {\n"
                "      \"label\": \"Cargo Build\",\n"
                "      \"type\": \"shell\",\n"
                "      \"command\": \"cargo build\",\n"
                "      \"cwd\": \"${workspaceFolder}\",\n"
                "      \"group\": \"build\",\n"
                "      \"isDefault\": true\n"
                "    }");
            taskEntries.push_back(
                "    {\n"
                "      \"label\": \"Cargo Run\",\n"
                "      \"type\": \"shell\",\n"
                "      \"command\": \"cargo run\",\n"
                "      \"cwd\": \"${workspaceFolder}\",\n"
                "      \"group\": \"run\",\n"
                "      \"isDefault\": true\n"
                "    }");
        }
        if (hasPython)
        {
            taskEntries.push_back(
                "    {\n"
                "      \"label\": \"Run Python File\",\n"
                "      \"type\": \"shell\",\n"
                "      \"command\": \"python3 \\\"${file}\\\"\",\n"
                "      \"cwd\": \"${workspaceFolder}\",\n"
                "      \"group\": \"run\",\n"
                "      \"isDefault\": true\n"
                "    }");
        }
        if (hasNode)
        {
            taskEntries.push_back(
                "    {\n"
                "      \"label\": \"Run Node File\",\n"
                "      \"type\": \"shell\",\n"
                "      \"command\": \"node \\\"${file}\\\"\",\n"
                "      \"cwd\": \"${workspaceFolder}\",\n"
                "      \"group\": \"run\"\n"
                "    }");
        }
        if (taskEntries.empty())
        {
            taskEntries.push_back(
                "    {\n"
                "      \"label\": \"Run Active Xell File\",\n"
                "      \"type\": \"shell\",\n"
                "      \"command\": \"xell \\\"${file}\\\"\",\n"
                "      \"cwd\": \"${workspaceFolder}\",\n"
                "      \"group\": \"run\"\n"
                "    }");
        }
        for (size_t i = 0; i < taskEntries.size(); ++i)
        {
            tasks << taskEntries[i];
            if (i + 1 < taskEntries.size())
                tasks << ",";
            tasks << "\n";
        }
        tasks << "  ]\n}\n";

        std::ostringstream launch;
        launch << "{\n  \"version\": \"1.0\",\n  \"configurations\": [\n";
        if (hasCMake)
        {
            launch <<
                "    {\n"
                "      \"name\": \"Debug C++ Binary\",\n"
                "      \"type\": \"cpp\",\n"
                "      \"request\": \"launch\",\n"
                "      \"program\": \"${workspaceFolder}/build/${fileStem}\",\n"
                "      \"args\": [],\n"
                "      \"cwd\": \"${workspaceFolder}\",\n"
                "      \"preLaunchTask\": \"Build (CMake)\"\n"
                "    }\n";
        }
        else if (hasPython)
        {
            launch <<
                "    {\n"
                "      \"name\": \"Debug Python File\",\n"
                "      \"type\": \"python\",\n"
                "      \"request\": \"launch\",\n"
                "      \"program\": \"${file}\",\n"
                "      \"args\": [],\n"
                "      \"cwd\": \"${workspaceFolder}\"\n"
                "    }\n";
        }
        else
        {
            launch <<
                "    {\n"
                "      \"name\": \"Debug Active File\",\n"
                "      \"type\": \"xell\",\n"
                "      \"request\": \"launch\",\n"
                "      \"program\": \"${file}\",\n"
                "      \"args\": [],\n"
                "      \"cwd\": \"${workspaceFolder}\"\n"
                "    }\n";
        }
        launch << "  ]\n}\n";

        std::string extensionsJson =
            "{\n"
            "  \"recommendations\": []\n"
            "}\n";

        bool ok = true;
        ok &= writeTextFile(dir / "settings.json", settingsJson, overwrite);
        ok &= writeTextFile(dir / "tasks.json", tasks.str(), overwrite);
        ok &= writeTextFile(dir / "launch.json", launch.str(), overwrite);
        ok &= writeTextFile(dir / "extensions.json", extensionsJson, overwrite);
        loadWorkspace(workspaceRoot);
        return ok;
    }
} // namespace xterm
