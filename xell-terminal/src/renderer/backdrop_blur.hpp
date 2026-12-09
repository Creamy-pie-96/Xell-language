#pragma once

#include <SDL3/SDL.h>
#include <cstdint>
#include <string>
#include <vector>

namespace xterm
{
    // Real-time frosted-glass background blur using the desktop wallpaper
    // with a fast 3-pass separable box blur (cross-platform).
    class BackdropBlur
    {
    public:
        ~BackdropBlur();

        bool init(SDL_Renderer *renderer, SDL_Window *window, int initialRadius = 18);
        void shutdown();

        void setEnabled(bool enabled) { enabled_ = enabled; }
        bool isEnabled() const { return enabled_; }
        bool isActive() const { return enabled_ && blurTex_ != nullptr; }

        void setBlurRadius(int radius);
        int blurRadius() const { return radius_; }

        void renderBackdrop(SDL_Window *window, int winW, int winH) const;
        void renderBackdropRect(SDL_Window *window, int winW, int winH, int rx, int ry, int rw, int rh) const;

    private:
        SDL_Renderer *renderer_ = nullptr;
        SDL_Texture *blurTex_ = nullptr;
        int texW_ = 0;
        int texH_ = 0;
        int radius_ = 18;
        bool enabled_ = true;
        std::vector<uint8_t> basePixels_; // RGBA32 downsampled wallpaper

        bool rebuildBlurTexture(int radius);
        static std::string detectWallpaperPath();
    };
} // namespace xterm
