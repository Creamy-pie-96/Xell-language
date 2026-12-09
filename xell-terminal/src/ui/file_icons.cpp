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

    bool FileIconRenderer::isXellSourceFile(const std::string &filename)
    {
        auto dot = filename.rfind('.');
        if (dot == std::string::npos)
            return false;
        std::string ext = filename.substr(dot);
        for (char &c : ext)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return (ext == ".xel" || ext == ".xell" || ext == ".nxel");
    }

    std::string FileIconRenderer::findXellIconPath()
    {
        std::vector<std::string> candidates;
        const char *basePath = SDL_GetBasePath();
        if (basePath && *basePath)
        {
            fs::path exeDir(basePath);
            candidates.push_back((exeDir / "assets" / "icons" / "xell.png").string());
            candidates.push_back((exeDir / "icons" / "xell.png").string());
            candidates.push_back((exeDir.parent_path() / "share" / "xell-terminal" / "icons" / "xell.png").string());
        }
        candidates.push_back("xell-terminal/assets/icons/xell.png");
        candidates.push_back("Extensions/xell-vscode/images/icon.png");
        candidates.push_back("../Extensions/xell-vscode/images/icon.png");
#ifndef _WIN32
        const char *home = std::getenv("HOME");
        if (home && *home)
            candidates.push_back((fs::path(home) / ".local" / "share" / "xell-terminal" / "icons" / "xell.png").string());
        candidates.push_back("/usr/local/share/xell-terminal/icons/xell.png");
        candidates.push_back("/usr/share/xell-terminal/icons/xell.png");
#endif
        std::error_code ec;
        for (const auto &p : candidates)
        {
            if (fs::exists(p, ec) && fs::is_regular_file(p, ec))
                return p;
        }
        return "";
    }

    bool FileIconRenderer::init(SDL_Renderer *renderer)
    {
        shutdown();
        renderer_ = renderer;
        if (!renderer_)
            return false;

        std::string path = findXellIconPath();
        if (path.empty())
            return false;

        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f.is_open())
            return false;
        std::streamsize sz = f.tellg();
        if (sz <= 0 || sz > 8 * 1024 * 1024)
            return false;
        f.seekg(0, std::ios::beg);
        std::vector<unsigned char> bytes(static_cast<size_t>(sz));
        if (!f.read(reinterpret_cast<char *>(bytes.data()), sz))
            return false;

        int w = 0, h = 0, comp = 0;
        unsigned char *px = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 4);
        if (!px || w <= 0 || h <= 0)
        {
            if (px)
                stbi_image_free(px);
            return false;
        }

        xellTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32,
                                     SDL_TEXTUREACCESS_STATIC, w, h);
        if (xellTex_)
        {
            SDL_SetTextureBlendMode(xellTex_, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(xellTex_, SDL_SCALEMODE_LINEAR);
            SDL_UpdateTexture(xellTex_, nullptr, px, w * 4);
        }
        stbi_image_free(px);
        return xellTex_ != nullptr;
    }

    void FileIconRenderer::shutdown()
    {
        if (xellTex_)
        {
            SDL_DestroyTexture(xellTex_);
            xellTex_ = nullptr;
        }
        renderer_ = nullptr;
    }

    void FileIconRenderer::drawFileIcon(UIRenderer &ui, int x, int y, int size,
                                        const std::string &filename,
                                        const std::string &nerdFontGlyph,
                                        Color tint) const
    {
        if (xellTex_ && isXellSourceFile(filename))
        {
            SDL_SetTextureAlphaMod(xellTex_, tint.a);
            SDL_FRect dst{static_cast<float>(x), static_cast<float>(y),
                          static_cast<float>(size), static_cast<float>(size)};
            SDL_RenderTexture(renderer_, xellTex_, nullptr, &dst);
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
