#pragma once

#include <SDL3/SDL.h>
#include <string>
#include "../renderer/ui_renderer.hpp"

namespace xterm
{
    // Renders per-extension file icons:
    // - Real Xell PNG icons for .xel / .xell / .nxel / .xesy
    // - Nerd Font devicon glyphs (via JetBrainsMonoNerdFont) for all other extensions
    class FileIconRenderer
    {
    public:
        static FileIconRenderer &instance();

        bool init(SDL_Renderer *renderer);
        void shutdown();

        static void setWindowIcon(SDL_Window *window, bool ideMode = false);

        void drawFileIcon(UIRenderer &ui, int x, int y, int size,
                          const std::string &filename,
                          const std::string &nerdFontGlyph,
                          Color tint) const;

    private:
        FileIconRenderer() = default;
        ~FileIconRenderer();

        SDL_Renderer *renderer_ = nullptr;
        SDL_Texture *xellTex_ = nullptr;
        SDL_Texture *nxelTex_ = nullptr;
        SDL_Texture *xesyTex_ = nullptr;

        SDL_Texture *textureForFile(const std::string &filename) const;
        SDL_Texture *loadTexture(const std::string &iconFilename);
        static std::string findIconPath(const std::string &iconFilename);
    };
} // namespace xterm
