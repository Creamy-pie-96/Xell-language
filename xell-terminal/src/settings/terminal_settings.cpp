// =============================================================================
// settings/terminal_settings.cpp
// =============================================================================

#include "terminal_settings.hpp"
#include "settings_paths.hpp"
#include "common/json.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace xterm
{

    namespace fs = std::filesystem;

    namespace
    {
        std::string settingsFile()
        {
            return (fs::path(settings_paths::getUserConfigDir()) / "terminal.json").string();
        }

        bool isExecutable(const fs::path &p)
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

        std::string exeDir()
        {
            if (const char *base = SDL_GetBasePath())
                return base; // includes trailing separator
            return "./";
        }
    } // namespace

    TerminalSettings &TerminalSettings::instance()
    {
        static TerminalSettings s;
        static bool loaded = false;
        if (!loaded)
        {
            loaded = true;
            s.load();
        }
        return s;
    }

    void TerminalSettings::set(const TerminalSettingsData &d)
    {
        data_ = d;
        data_.scrollbackLines = std::clamp(data_.scrollbackLines, 0, 200000);
    }

    void TerminalSettings::load()
    {
        std::ifstream f(settingsFile());
        if (!f.is_open())
            return;
        std::stringstream ss;
        ss << f.rdbuf();
        try
        {
            auto v = xell::json::parse(ss.str());
            if (!v.isObject())
                return;
            TerminalSettingsData d;
            d.defaultProfile = v.getString("defaultProfile", d.defaultProfile);
            d.customProgram = v.getString("customProgram", "");
            if (v.contains("customArgs") && v["customArgs"].isArray())
                for (const auto &a : v["customArgs"].asArray())
                    if (a.isString())
                        d.customArgs.push_back(a.asString());
            d.scrollbackLines = static_cast<int>(v.getInt("scrollbackLines", d.scrollbackLines));
            d.preserveScrollbackOnClear = v.getBool("preserveScrollbackOnClear", d.preserveScrollbackOnClear);
            d.allowClipboardWrite = v.getBool("allowClipboardWrite", d.allowClipboardWrite);
            d.copyOnSelect = v.getBool("copyOnSelect", d.copyOnSelect);
            set(d);
        }
        catch (...)
        {
            // keep defaults on a malformed file
        }
    }

    bool TerminalSettings::save() const
    {
        if (!settings_paths::ensureUserDirs())
            return false;
        xell::json::Object o;
        o["defaultProfile"] = data_.defaultProfile;
        o["customProgram"] = data_.customProgram;
        xell::json::Array args;
        for (const auto &a : data_.customArgs)
            args.emplace_back(a);
        o["customArgs"] = args;
        o["scrollbackLines"] = data_.scrollbackLines;
        o["preserveScrollbackOnClear"] = data_.preserveScrollbackOnClear;
        o["allowClipboardWrite"] = data_.allowClipboardWrite;
        o["copyOnSelect"] = data_.copyOnSelect;
        std::ofstream f(settingsFile());
        if (!f.is_open())
            return false;
        f << xell::json::stringify(xell::json::Value(o), 2) << "\n";
        return f.good();
    }

    term::TerminalOptions TerminalSettings::engineOptions() const
    {
        term::TerminalOptions o;
        o.scrollbackLines = data_.scrollbackLines;
        o.preserveScrollbackOnClear = data_.preserveScrollbackOnClear;
        o.allowClipboardWrite = data_.allowClipboardWrite;
        return o;
    }

    std::string TerminalSettings::findXellBinary()
    {
#ifdef _WIN32
        const std::string name = "xell.exe";
#else
        const std::string name = "xell";
#endif
        if (const char *env = std::getenv("XELL_PATH"); env && *env && isExecutable(env))
            return env;

        fs::path dir(exeDir());
        if (isExecutable(dir / name))
            return (dir / name).string();

        // <project>/xell-terminal/build/xell-terminal → <project>/build/xell
        std::error_code ec;
        fs::path d = fs::weakly_canonical(dir, ec);
        if (d.filename().empty())
            d = d.parent_path();
        fs::path project = d.parent_path().parent_path();
        for (const char *sub : {"build", "build_release"})
            if (isExecutable(project / sub / name))
                return fs::weakly_canonical(project / sub / name, ec).string();

        const char *home = std::getenv("HOME");
#ifdef _WIN32
        if (!home)
            home = std::getenv("USERPROFILE");
#endif
        if (home && isExecutable(fs::path(home) / ".local" / "bin" / name))
            return (fs::path(home) / ".local" / "bin" / name).string();

        if (auto p = term::findInPath("xell"); !p.empty())
            return p;

        for (const char *p : {"/usr/local/bin/xell", "/usr/bin/xell", "/opt/xell/bin/xell"})
            if (isExecutable(p))
                return p;
        return {};
    }

    std::vector<term::Profile> TerminalSettings::availableProfiles() const
    {
        std::vector<term::Profile> out;
        if (std::string xell = findXellBinary(); !xell.empty())
        {
            term::Profile p;
            p.id = "xell";
            p.name = "Xell";
            p.spawn.program = xell;
            // Tells the Xell REPL it runs inside the Xell terminal (prompt style).
            p.spawn.env = {{"XELL_TERMINAL", "1"}, {"XELL_GUI_TERMINAL", "1"}};
            out.push_back(p);
        }
        term::Profile login = term::defaultShellProfile();
        login.id = "default";
        login.name = "Login shell (" + fs::path(login.spawn.program).filename().string() + ")";
        out.push_back(login);
        for (auto &p : term::detectShellProfiles())
            out.push_back(std::move(p));
        if (!data_.customProgram.empty())
        {
            term::Profile c;
            c.id = "custom";
            c.name = "Custom (" + fs::path(data_.customProgram).filename().string() + ")";
            c.spawn.program = data_.customProgram;
            c.spawn.args = data_.customArgs;
            out.push_back(c);
        }
        return out;
    }

    term::Profile TerminalSettings::profileById(const std::string &id) const
    {
        auto all = availableProfiles();
        for (auto &p : all)
            if (p.id == id)
                return p;
        // Unknown or unavailable (e.g. xell not built): use the login shell.
        for (auto &p : all)
            if (p.id == "default")
                return p;
        return term::defaultShellProfile();
    }

    term::Profile TerminalSettings::defaultProfile() const
    {
        return profileById(data_.defaultProfile);
    }

} // namespace xterm
