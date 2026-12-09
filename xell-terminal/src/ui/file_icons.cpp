#include "file_icons.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "../third_party/stb_image.h"

namespace fs = std::filesystem;

namespace xterm
{
    FileIconRenderer &FileIconRenderer::instance()
    {
        static FileIconRenderer inst;
        return inst;
    }

    FileIconRenderer::~FileIconRenderer()
    {
        shutdown();
    }

    static std::string lowerExtension(const std::string &filename)
    {
        auto dot = filename.rfind('.');
        if (dot == std::string::npos)
            return "";
        std::string ext = filename.substr(dot);
        for (char &c : ext)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return ext;
    }

    SDL_Texture *FileIconRenderer::textureForFile(const std::string &filename) const
    {
        std::string ext = lowerExtension(filename);
        if (ext == ".nxel")
            return nxelTex_ ? nxelTex_ : xellTex_;
        if (ext == ".xesy")
            return xesyTex_ ? xesyTex_ : xellTex_;
        if (ext == ".xel" || ext == ".xell")
            return xellTex_;
        return nullptr;
    }

    std::string FileIconRenderer::findIconPath(const std::string &iconFilename)
    {
        std::vector<std::string> candidates;
        const char *basePath = SDL_GetBasePath();
        if (basePath && *basePath)
        {
            fs::path exeDir(basePath);
            candidates.push_back((exeDir / "assets" / "icons" / iconFilename).string());
            candidates.push_back((exeDir / "icons" / iconFilename).string());
            candidates.push_back((exeDir.parent_path() / "share" / "xell-terminal" / "icons" / iconFilename).string());
        }
        candidates.push_back("Icons/" + iconFilename);
        candidates.push_back("../Icons/" + iconFilename);
        candidates.push_back("xell-terminal/assets/icons/" + iconFilename);
#ifndef _WIN32
        const char *home = std::getenv("HOME");
        if (home && *home)
            candidates.push_back((fs::path(home) / ".local" / "share" / "xell-terminal" / "icons" / iconFilename).string());
        candidates.push_back("/usr/local/share/xell-terminal/icons/" + iconFilename);
        candidates.push_back("/usr/share/xell-terminal/icons/" + iconFilename);
#endif
        std::error_code ec;
        for (const auto &p : candidates)
        {
            if (fs::exists(p, ec) && fs::is_regular_file(p, ec))
                return p;
        }
        return "";
    }

    static unsigned char *loadPngPixels(const std::string &path, int &w, int &h)
    {
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f.is_open())
            return nullptr;
        std::streamsize sz = f.tellg();
        if (sz <= 0 || sz > 8 * 1024 * 1024)
            return nullptr;
        f.seekg(0, std::ios::beg);
        std::vector<unsigned char> bytes(static_cast<size_t>(sz));
        if (!f.read(reinterpret_cast<char *>(bytes.data()), sz))
            return nullptr;

        int comp = 0;
        unsigned char *px = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 4);
        if (!px || w <= 0 || h <= 0)
        {
            if (px)
                stbi_image_free(px);
            return nullptr;
        }
        return px;
    }

    void FileIconRenderer::setWindowIcon(SDL_Window *window, bool ideMode)
    {
        if (!window)
            return;
        std::string path = findIconPath(ideMode ? "xell-ide.png" : "xell-terminal.png");
        if (path.empty())
            path = findIconPath("xell-ide.png");
        if (path.empty())
            return;
        int w = 0, h = 0;
        unsigned char *px = loadPngPixels(path, w, h);
        if (!px)
            return;
        SDL_Surface *surf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4);
        if (surf)
        {
            SDL_SetWindowIcon(window, surf);
            SDL_DestroySurface(surf);
        }
        stbi_image_free(px);
    }

    SDL_Texture *FileIconRenderer::loadTexture(const std::string &iconFilename)
    {
        std::string path = findIconPath(iconFilename);
        if (path.empty())
            return nullptr;
        int w = 0, h = 0;
        unsigned char *px = loadPngPixels(path, w, h);
        if (!px)
            return nullptr;

        SDL_Texture *tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32,
                                             SDL_TEXTUREACCESS_STATIC, w, h);
        if (tex)
        {
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
            SDL_UpdateTexture(tex, nullptr, px, w * 4);
        }
        stbi_image_free(px);
        return tex;
    }

    bool FileIconRenderer::init(SDL_Renderer *renderer)
    {
        shutdown();
        renderer_ = renderer;
        if (!renderer_)
            return false;

        xellTex_ = loadTexture("xell.png");
        nxelTex_ = loadTexture("nxel.png");
        xesyTex_ = loadTexture("xesy.png");
        return xellTex_ != nullptr || nxelTex_ != nullptr || xesyTex_ != nullptr;
    }

    void FileIconRenderer::shutdown()
    {
        for (SDL_Texture **tex : {&xellTex_, &nxelTex_, &xesyTex_})
        {
            if (*tex)
            {
                SDL_DestroyTexture(*tex);
                *tex = nullptr;
            }
        }
        renderer_ = nullptr;
    }

    void FileIconRenderer::drawFileIcon(UIRenderer &ui, int x, int y, int size,
                                        const std::string &filename,
                                        const std::string &nerdFontGlyph,
                                        Color tint) const
    {
        if (SDL_Texture *tex = textureForFile(filename))
        {
            const int drawSize = size + 4;
            const int offset = (drawSize - size) / 2;
            SDL_SetTextureAlphaMod(tex, tint.a);
            SDL_FRect dst{static_cast<float>(x - offset), static_cast<float>(y - offset),
                          static_cast<float>(drawSize), static_cast<float>(drawSize)};
            SDL_RenderTexture(renderer_, tex, nullptr, &dst);
            return;
        }

        if (!nerdFontGlyph.empty())
        {
            int gh = ui.lineHeight(UIFontRole::MonoCode);
            int gy = y + (size - gh) / 2;
            ui.drawText(x, gy, nerdFontGlyph, UIFontRole::MonoCode, tint);
        }
    }
} // namespace xterm
