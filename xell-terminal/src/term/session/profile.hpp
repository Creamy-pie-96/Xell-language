#pragma once

// =============================================================================
// term/session/profile.hpp — What program a terminal tab runs
// =============================================================================
// A profile is just "program + args + cwd + env". The engine does not care
// whether it is xell, bash, pwsh or anything else.
// =============================================================================

#include "../pty/pty.hpp"
#include <string>
#include <vector>

namespace xterm::term
{

    struct Profile
    {
        std::string id;   // stable key for settings, e.g. "bash", "pwsh", "xell"
        std::string name; // display name
        SpawnOptions spawn;
    };

    /// Full path of `name` found in PATH (adds PATHEXT on Windows), or "".
    std::string findInPath(const std::string &name);

    /// The user's login shell: $SHELL (POSIX) / pwsh → powershell → %COMSPEC% (Windows).
    Profile defaultShellProfile();

    /// Well-known shells that exist on this machine (bash, zsh, fish, sh,
    /// pwsh, powershell, cmd, nu). Callers may add their own (e.g. xell).
    std::vector<Profile> detectShellProfiles();

} // namespace xterm::term
