#pragma once

#include <SDL3/SDL.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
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

        /// Call once per frame (cheap). Uploads a freshly decoded wallpaper if the OS wallpaper
        /// changed; returns true when the backdrop changed and the window must be redrawn.
        bool pollWallpaperChange();

        void renderBackdrop(SDL_Window *window, int winW, int winH) const;
        /// Texture + normalised UV rect that the backdrop shows behind window rect (rx,ry,rw,rh).
        /// Lets callers draw the backdrop onto a deformed mesh instead of a flat rect.
        bool backdropSource(SDL_Window *window, int winW, int winH, int rx, int ry, int rw, int rh,
                            SDL_Texture *&tex, SDL_FRect &uv) const;
        void renderBackdropRect(SDL_Window *window, int winW, int winH, int rx, int ry, int rw, int rh) const;

    private:
        SDL_Renderer *renderer_ = nullptr;
        SDL_Texture *blurTex_ = nullptr;
        int texW_ = 0;
        int texH_ = 0;
        int radius_ = 18;
        std::atomic<bool> enabled_{true};
        std::vector<uint8_t> basePixels_; // RGBA32 downsampled wallpaper

        bool rebuildBlurTexture(int radius);

        // Hot reload: a worker re-detects the wallpaper path (may shell out) and re-decodes it off the
        // render thread; the render thread only swaps the finished pixels in.
        struct Pending
        {
            std::vector<uint8_t> pixels;
            int w = 0, h = 0;
        };
        void startWatcher();
        void stopWatcher();
        void watcherLoop();
        std::thread watcher_;
        std::mutex mu_;
        std::condition_variable cv_;
        bool stopWatch_ = false;
        bool pendingReady_ = false;
        Pending pending_;
        std::string loadedKey_; // path + mtime + size of what is on screen (watcher thread only)
        static std::string detectWallpaperPath();
    };
} // namespace xterm
