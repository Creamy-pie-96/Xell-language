#pragma once

#include <SDL3/SDL.h>
#include <string>
#include "../renderer/ui_renderer.hpp"

namespace xterm
{
    // Renders per-extension file icons:
    // - Real Xell PNG icon for .xel / .xell / .nxel
    // - Nerd Font devicon glyphs (via JetBrainsMonoNerdFont) for all other extensions
    class FileIconRenderer
    {
    public:
        static FileIconRenderer &instance();

        bool init(SDL_Renderer *renderer);
        void shutdown();

        void drawFileIcon(UIRenderer &ui, int x, int y, int size,
                          const std::string &filename,
                          const std::string &nerdFontGlyph,
                          Color tint) const;

    private:
        FileIconRenderer() = default;
        ~FileIconRenderer();

        SDL_Renderer *renderer_ = nullptr;
        SDL_Texture *xellTex_ = nullptr;

        static bool isXellSourceFile(const std::string &filename);
        static std::string findXellIconPath();
    };
} // namespace xterm
