#pragma once

struct SDL_Window;

namespace xterm
{
    // Enables OS-native frosted-glass / blur-behind compositing when available
    // (Windows DWM Acrylic, KDE/KWin X11 blur hint, Wayland transparent blur).
    void applyWindowBackdrop(SDL_Window *window, bool darkMode, bool blurEnabled = true);
}
