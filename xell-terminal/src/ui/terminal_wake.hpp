#pragma once

// =============================================================================
// ui/terminal_wake.hpp — Wake the SDL event loop when a terminal has output
// =============================================================================
// Terminal reader threads call pushTerminalWake(); the main loop sees one
// event of type terminalWakeEvent() and redraws. Wake-ups are coalesced so a
// flood of output never floods the SDL event queue.
// =============================================================================

#include <SDL3/SDL.h>
#include <atomic>

namespace xterm
{

    inline Uint32 terminalWakeEvent()
    {
        static const Uint32 type = SDL_RegisterEvents(1);
        return type;
    }

    inline std::atomic<bool> &terminalWakePending()
    {
        static std::atomic<bool> pending{false};
        return pending;
    }

    /// Thread-safe. At most one wake event is queued at a time.
    inline void pushTerminalWake()
    {
        if (terminalWakePending().exchange(true))
            return;
        SDL_Event e{};
        e.type = terminalWakeEvent();
        SDL_PushEvent(&e);
    }

    /// Call on the UI thread when the wake event is handled.
    inline void consumeTerminalWake() { terminalWakePending().store(false); }

} // namespace xterm
