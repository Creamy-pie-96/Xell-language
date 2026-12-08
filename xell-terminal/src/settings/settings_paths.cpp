#include "settings_paths.hpp"

#include <SDL3/SDL.h>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace xterm
{
    namespace settings_paths
    {
        std::string getUserConfigDir()
        {
#ifdef _WIN32
            const char *appdata = std::getenv("APPDATA");
            if (appdata && *appdata)
                return (fs::path(appdata) / "xell").string();
            const char *profile = std::getenv("USERPROFILE");
            if (profile && *profile)
                return (fs::path(profile) / ".config" / "xell").string();
            return "xell_config";
#else
            const char *xdg = std::getenv("XDG_CONFIG_HOME");
            if (xdg && *xdg)
                return (fs::path(xdg) / "xell").string();
            const char *home = std::getenv("HOME");
            if (home && *home)
                return (fs::path(home) / ".config" / "xell").string();
            return ".xell_config";
#endif
        }

        std::string getUserThemesDir()
        {
            return (fs::path(getUserConfigDir()) / "themes").string();
        }

        std::vector<std::string> getInstalledThemesDirs()
        {
            std::vector<std::string> dirs;
            const char *basePath = SDL_GetBasePath();
            if (basePath && *basePath)
            {
                fs::path exeDir(basePath);
                dirs.push_back((exeDir / "assets" / "themes").string());
                dirs.push_back((exeDir / "themes").string());
                dirs.push_back((exeDir.parent_path() / "share" / "xell-terminal" / "themes").string());
            }
            dirs.push_back("xell-terminal/assets/themes");
            dirs.push_back("assets/themes");

#ifndef _WIN32
            const char *home = std::getenv("HOME");
            if (home && *home)
                dirs.push_back((fs::path(home) / ".local" / "share" / "xell-terminal" / "themes").string());
            dirs.push_back("/usr/local/share/xell-terminal/themes");
            dirs.push_back("/usr/share/xell-terminal/themes");
#endif
            return dirs;
        }

        std::string getKeymapsFilePath()
        {
            return (fs::path(getUserConfigDir()) / "keymaps.json").string();
        }

        std::string getSettingsFilePath()
        {
            return (fs::path(getUserConfigDir()) / "settings.json").string();
        }

        bool ensureUserDirs()
        {
            std::error_code ec;
            fs::create_directories(getUserConfigDir(), ec);
            if (ec)
                return false;
            fs::create_directories(getUserThemesDir(), ec);
            return !ec;
        }
    } // namespace settings_paths
} // namespace xterm
