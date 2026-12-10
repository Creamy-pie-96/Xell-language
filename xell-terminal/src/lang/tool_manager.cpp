#include "tool_manager.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "common/json.hpp"
#include "jsonrpc_transport.hpp"

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace xterm
{

    void ToolManager::init(const std::string &userConfigDir)
    {
        userConfigDir_ = userConfigDir;
        toolsDir_ = (fs::path(userConfigDir) / "tools").string();
        cachePath_ = (fs::path(userConfigDir) / "tool_state.json").string();

        std::error_code ec;
        fs::create_directories(fs::path(toolsDir_) / "bin", ec);
        fs::create_directories(fs::path(toolsDir_) / "pip" / "bin", ec);
        fs::create_directories(fs::path(toolsDir_) / "npm", ec);

        loadCache();
    }

    bool ToolManager::loadCache()
    {
        cache_.clear();
        std::ifstream f(cachePath_);
        if (!f.is_open())
            return false;

        std::string content((std::istreambuf_iterator<char>(f)),
                            std::istreambuf_iterator<char>());
        try
        {
            auto root = xell::json::parse(content);
            if (!root.isObject() || !root.has("tools") || !root["tools"].isObject())
                return false;
            for (const auto &[k, v] : root["tools"].asObject())
            {
                if (!v.isObject())
                    continue;
                ToolCacheEntry e;
                e.path = v.getString("path");
                e.status = v.getString("status");
                cache_[k] = std::move(e);
            }
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    bool ToolManager::saveCache() const
    {
        if (cachePath_.empty())
            return false;
        std::error_code ec;
        fs::create_directories(fs::path(cachePath_).parent_path(), ec);

        xell::json::Value root;
        xell::json::Object toolsObj;
        for (const auto &[k, e] : cache_)
        {
            xell::json::Value entry;
            if (!e.path.empty())
                entry["path"] = e.path;
            entry["status"] = e.status;
            toolsObj[k] = std::move(entry);
        }
        root["tools"] = xell::json::Value(std::move(toolsObj));

        std::ofstream f(cachePath_);
        if (!f.is_open())
            return false;
        f << xell::json::stringify(root, 2) << "\n";
        return true;
    }

    bool ToolManager::isExecutableFile(const std::string &path)
    {
        std::error_code ec;
        if (!fs::exists(path, ec) || !fs::is_regular_file(path, ec))
            return false;
#ifdef _WIN32
        return _access(path.c_str(), 0) == 0;
#else
        return ::access(path.c_str(), X_OK) == 0;
#endif
    }

    std::vector<std::string> ToolManager::managedBinDirs() const
    {
        std::vector<std::string> dirs;
        if (!toolsDir_.empty())
        {
            dirs.push_back((fs::path(toolsDir_) / "bin").string());
            dirs.push_back((fs::path(toolsDir_) / "pip" / "bin").string());
            dirs.push_back((fs::path(toolsDir_) / "npm" / "node_modules" / ".bin").string());
        }
        return dirs;
    }

    std::string ToolManager::findInPath(const std::string &exeName) const
    {
        if (exeName.empty())
            return "";

        // Direct path given
        if (exeName.find('/') != std::string::npos || exeName.find('\\') != std::string::npos)
            return isExecutableFile(exeName) ? exeName : "";

        std::vector<std::string> searchDirs = managedBinDirs();

        const char *envPath = std::getenv("PATH");
        if (envPath)
        {
#ifdef _WIN32
            const char delim = ';';
#else
            const char delim = ':';
#endif
            std::stringstream ss(envPath);
            std::string item;
            while (std::getline(ss, item, delim))
            {
                if (!item.empty())
                    searchDirs.push_back(item);
            }
        }

#ifdef _WIN32
        const std::vector<std::string> exts = {"", ".exe", ".cmd", ".bat"};
#else
        const std::vector<std::string> exts = {""};
#endif

        for (const auto &dir : searchDirs)
        {
            for (const auto &ext : exts)
            {
                std::string candidate = (fs::path(dir) / (exeName + ext)).string();
                if (isExecutableFile(candidate))
                    return candidate;
            }
        }
        return "";
    }

    std::string ToolManager::resolveTool(const std::string &exeName)
    {
        if (exeName.empty())
            return "";

        auto it = cache_.find(exeName);
        if (it != cache_.end() && it->second.status == "installed" && isExecutableFile(it->second.path))
            return it->second.path;

        std::string found = findInPath(exeName);
        if (!found.empty())
        {
            cache_[exeName] = {found, "installed"};
            saveCache();
        }
        return found;
    }

    std::vector<std::string> ToolManager::resolveCommand(const std::vector<std::string> &cmd)
    {
        if (cmd.empty())
            return cmd;
        std::vector<std::string> out = cmd;
        std::string resolved = resolveTool(cmd[0]);
        if (!resolved.empty())
            out[0] = std::move(resolved);
        return out;
    }

    bool ToolManager::isDismissed(const std::string &key) const
    {
        auto it = cache_.find(key);
        return it != cache_.end() && it->second.status == "dismissed";
    }

    void ToolManager::setDismissed(const std::string &key, bool dismissed)
    {
        if (dismissed)
            cache_[key] = {"", "dismissed"};
        else
            cache_.erase(key);
        saveCache();
    }

    void ToolManager::clearDismissed()
    {
        for (auto it = cache_.begin(); it != cache_.end();)
        {
            if (it->second.status == "dismissed")
                it = cache_.erase(it);
            else
                ++it;
        }
        saveCache();
    }

    bool ToolManager::canInstall(const LanguageConfig &lang)
    {
        const auto &i = lang.install;
        if (!i.pip.empty() || !i.npm.empty() || !i.rustup.empty() || !i.go.empty())
            return true;
#ifdef _WIN32
        return !i.win32Cmd.empty();
#elif defined(__APPLE__)
        return !i.darwinCmd.empty();
#else
        return !i.linuxCmd.empty();
#endif
    }

    std::vector<std::vector<std::string>> ToolManager::buildInstallCommands(const LanguageConfig &lang) const
    {
        std::vector<std::vector<std::string>> cmds;
        const auto &inst = lang.install;

        // 1. Prefer user-space sandboxed package managers (zero sudo)
        if (!inst.pip.empty() && !findInPath("python3").empty())
        {
            std::vector<std::string> cmd = {
                findInPath("python3"), "-m", "pip", "install", "--upgrade",
                "--target", (fs::path(toolsDir_) / "pip").string()};
            for (const auto &pkg : inst.pip)
                cmd.push_back(pkg);
            cmds.push_back(std::move(cmd));
            return cmds;
        }

        if (!inst.npm.empty() && !findInPath("npm").empty())
        {
            std::vector<std::string> cmd = {
                findInPath("npm"), "install", "--no-save",
                "--prefix", (fs::path(toolsDir_) / "npm").string()};
            for (const auto &pkg : inst.npm)
                cmd.push_back(pkg);
            cmds.push_back(std::move(cmd));
            return cmds;
        }

        if (!inst.rustup.empty() && !findInPath("rustup").empty())
        {
            std::vector<std::string> cmd = {findInPath("rustup"), "component", "add"};
            for (const auto &comp : inst.rustup)
                cmd.push_back(comp);
            cmds.push_back(std::move(cmd));
            return cmds;
        }

        if (!inst.go.empty() && !findInPath("go").empty())
        {
            for (const auto &pkg : inst.go)
            {
                cmds.push_back({findInPath("env"),
                                "GOBIN=" + (fs::path(toolsDir_) / "bin").string(),
                                findInPath("go"), "install", pkg});
            }
            return cmds;
        }

        // 2. OS package manager fallback
#ifdef _WIN32
        if (!inst.win32Cmd.empty())
            cmds.push_back(inst.win32Cmd);
#elif defined(__APPLE__)
        if (!inst.darwinCmd.empty())
            cmds.push_back(inst.darwinCmd);
#else
        if (!inst.linuxCmd.empty())
            cmds.push_back(inst.linuxCmd);
#endif
        return cmds;
    }

    bool ToolManager::startInstall(const LanguageConfig &lang,
                                   const std::string &primaryToolName,
                                   const std::string &grammarScriptPath,
                                   bool needGrammar)
    {
        if (inFlight_)
            return false;

        std::vector<std::vector<std::string>> cmds = buildInstallCommands(lang);
        if (needGrammar && !grammarScriptPath.empty() && fs::exists(grammarScriptPath))
        {
            cmds.push_back({grammarScriptPath, lang.id});
        }
        if (cmds.empty())
            return false;

        inFlight_ = true;
        installingLangId_ = lang.id;
        std::string langName = lang.name;

        future_ = std::async(std::launch::async,
                             [cmds = std::move(cmds), langId = lang.id, langName, primaryToolName]() -> ToolInstallResult
                             {
                                 ToolInstallResult res;
                                 res.languageId = langId;
                                 res.languageName = langName;
                                 res.toolName = primaryToolName;

                                 for (const auto &argv : cmds)
                                 {
                                     std::string out, err;
                                     int code = -1;
                                     if (!SubprocessPipe::runAndCapture(argv, "", out, err, code))
                                     {
                                         res.errorMessage = "Failed to run installer: " + argv[0];
                                         return res;
                                     }
                                     res.outputLog += out;
                                     if (!err.empty())
                                         res.outputLog += err;
                                     if (code != 0)
                                     {
                                         res.errorMessage = "Installer exited with code " + std::to_string(code);
                                         return res;
                                     }
                                 }
                                 res.success = true;
                                 return res;
                             });
        return true;
    }

    bool ToolManager::poll(ToolInstallResult &outResult)
    {
        if (!inFlight_ || !future_.valid())
            return false;
        if (future_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            return false;
        outResult = future_.get();
        inFlight_ = false;
        installingLangId_.clear();
        if (outResult.success && !outResult.toolName.empty())
            resolveTool(outResult.toolName);
        return true;
    }

} // namespace xterm
