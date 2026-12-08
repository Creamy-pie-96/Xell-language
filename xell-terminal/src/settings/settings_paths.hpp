#pragma once

#include <string>
#include <vector>

namespace xterm
{
    // Cross-platform config and theme asset path resolution for Xell Terminal IDE.
    namespace settings_paths
    {
        std::string getUserConfigDir();
        std::string getUserThemesDir();
        std::vector<std::string> getInstalledThemesDirs();
        std::string getKeymapsFilePath();
        std::string getSettingsFilePath();
        bool ensureUserDirs();
    } // namespace settings_paths
} // namespace xterm
