// =============================================================================
// term/session/profile.cpp
// =============================================================================

#include "profile.hpp"
#include <cstdlib>
#include <filesystem>
#include <sstream>

namespace xterm::term
{

    namespace fs = std::filesystem;

    namespace
    {
        std::string envOr(const char *name, const std::string &fallback = {})
        {
#ifdef _WIN32
            char *buf = nullptr;
            size_t len = 0;
            if (_dupenv_s(&buf, &len, name) == 0 && buf)
            {
                std::string v(buf);
                free(buf);
                return v;
            }
            return fallback;
#else
            const char *v = std::getenv(name);
            return v ? std::string(v) : fallback;
#endif
        }

        bool isExecutableFile(const fs::path &p)
        {
            std::error_code ec;
            if (!fs::is_regular_file(p, ec))
                return false;
#ifdef _WIN32
            return true;
#else
            auto perms = fs::status(p, ec).permissions();
            return (perms & (fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec)) != fs::perms::none;
#endif
        }

        Profile make(const std::string &id, const std::string &name, const std::string &path,
                     std::vector<std::string> args = {})
        {
            Profile p;
            p.id = id;
            p.name = name;
            p.spawn.program = path;
            p.spawn.args = std::move(args);
            return p;
        }
    } // namespace

    std::string findInPath(const std::string &name)
    {
        if (name.empty())
            return {};
        fs::path direct(name);
        if (direct.has_parent_path())
            return isExecutableFile(direct) ? name : std::string();

#ifdef _WIN32
        const char sep = ';';
        std::vector<std::string> exts{""};
        std::stringstream es(envOr("PATHEXT", ".COM;.EXE;.BAT;.CMD"));
        for (std::string e; std::getline(es, e, ';');)
            if (!e.empty())
                exts.push_back(e);
#else
        const char sep = ':';
        std::vector<std::string> exts{""};
#endif
        std::stringstream ss(envOr("PATH"));
        for (std::string dir; std::getline(ss, dir, sep);)
        {
            if (dir.empty())
                continue;
            for (const auto &ext : exts)
            {
                fs::path cand = fs::path(dir) / (name + ext);
                if (isExecutableFile(cand))
                    return cand.string();
            }
        }
        return {};
    }

    Profile defaultShellProfile()
    {
#ifdef _WIN32
        if (auto p = findInPath("pwsh.exe"); !p.empty())
            return make("pwsh", "PowerShell", p, {"-NoLogo"});
        if (auto p = findInPath("powershell.exe"); !p.empty())
            return make("powershell", "Windows PowerShell", p, {"-NoLogo"});
        return make("cmd", "Command Prompt", envOr("COMSPEC", "cmd.exe"));
#else
        std::string sh = envOr("SHELL");
        if (sh.empty() || !isExecutableFile(sh))
            sh = "/bin/sh";
        std::string id = fs::path(sh).filename().string();
        return make(id, id, sh);
#endif
    }

    std::vector<Profile> detectShellProfiles()
    {
        std::vector<Profile> out;
        struct Known
        {
            const char *id, *name, *exe;
            std::vector<std::string> args;
        };
#ifdef _WIN32
        const Known known[] = {
            {"pwsh", "PowerShell", "pwsh.exe", {"-NoLogo"}},
            {"powershell", "Windows PowerShell", "powershell.exe", {"-NoLogo"}},
            {"cmd", "Command Prompt", "cmd.exe", {}},
            {"bash", "Git Bash / WSL bash", "bash.exe", {"--login", "-i"}},
            {"nu", "Nushell", "nu.exe", {}},
        };
#else
        const Known known[] = {
            {"bash", "bash", "bash", {}},
            {"zsh", "zsh", "zsh", {}},
            {"fish", "fish", "fish", {}},
            {"sh", "sh", "sh", {}},
            {"pwsh", "PowerShell", "pwsh", {"-NoLogo"}},
            {"nu", "Nushell", "nu", {}},
        };
#endif
        for (const auto &k : known)
        {
            std::string path = findInPath(k.exe);
            if (!path.empty())
                out.push_back(make(k.id, k.name, path, k.args));
        }
        return out;
    }

} // namespace xterm::term
