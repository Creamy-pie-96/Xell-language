#include "backdrop_blur.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "../third_party/stb_image.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace xterm
{
    namespace
    {
        std::string urlDecode(const std::string &in)
        {
            std::string out;
            out.reserve(in.size());
            for (size_t i = 0; i < in.size(); ++i)
            {
                if (in[i] == '%' && i + 2 < in.size() &&
                    std::isxdigit(static_cast<unsigned char>(in[i + 1])) &&
                    std::isxdigit(static_cast<unsigned char>(in[i + 2])))
                {
                    int v = std::stoi(in.substr(i + 1, 2), nullptr, 16);
                    out.push_back(static_cast<char>(v));
                    i += 2;
                }
                else
                {
                    out.push_back(in[i]);
                }
            }
            return out;
        }

        std::string cleanWallpaperUri(std::string s)
        {
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\'' || s.back() == '"'))
                s.pop_back();
            size_t start = 0;
            while (start < s.size() && (s[start] == ' ' || s[start] == '\'' || s[start] == '"'))
                ++start;
            s = s.substr(start);
            if (s.rfind("file://", 0) == 0)
                s = urlDecode(s.substr(7));
            return s;
        }

#ifndef _WIN32
        std::string runQuickCmd(const char *cmd)
        {
            FILE *p = popen(cmd, "r");
            if (!p)
                return "";
            char buf[1024];
            std::string out;
            while (fgets(buf, sizeof(buf), p))
                out += buf;
            pclose(p);
            return out;
        }
#endif

        void boxBlurH(const uint8_t *src, uint8_t *dst, int w, int h, int r)
        {
            if (r <= 0)
            {
                std::copy(src, src + w * h * 4, dst);
                return;
            }
            const float inv = 1.0f / static_cast<float>(r * 2 + 1);
            for (int y = 0; y < h; ++y)
            {
                const int row = y * w * 4;
                int sumR = 0, sumG = 0, sumB = 0;
                for (int ix = -r; ix <= r; ++ix)
                {
                    int sx = std::clamp(ix, 0, w - 1);
                    const int idx = row + sx * 4;
                    sumR += src[idx];
                    sumG += src[idx + 1];
                    sumB += src[idx + 2];
                }
                for (int x = 0; x < w; ++x)
                {
                    const int outIdx = row + x * 4;
                    dst[outIdx] = static_cast<uint8_t>(std::clamp(static_cast<int>(sumR * inv), 0, 255));
                    dst[outIdx + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(sumG * inv), 0, 255));
                    dst[outIdx + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(sumB * inv), 0, 255));
                    dst[outIdx + 3] = 255;

                    int remX = std::clamp(x - r, 0, w - 1);
                    int addX = std::clamp(x + r + 1, 0, w - 1);
                    const int remIdx = row + remX * 4;
                    const int addIdx = row + addX * 4;
                    sumR += src[addIdx] - src[remIdx];
                    sumG += src[addIdx + 1] - src[remIdx + 1];
                    sumB += src[addIdx + 2] - src[remIdx + 2];
                }
            }
        }

        void boxBlurV(const uint8_t *src, uint8_t *dst, int w, int h, int r)
        {
            if (r <= 0)
            {
                std::copy(src, src + w * h * 4, dst);
                return;
            }
            const float inv = 1.0f / static_cast<float>(r * 2 + 1);
            for (int x = 0; x < w; ++x)
            {
                int sumR = 0, sumG = 0, sumB = 0;
                for (int iy = -r; iy <= r; ++iy)
                {
                    int sy = std::clamp(iy, 0, h - 1);
                    const int idx = (sy * w + x) * 4;
                    sumR += src[idx];
                    sumG += src[idx + 1];
                    sumB += src[idx + 2];
                }
                for (int y = 0; y < h; ++y)
                {
                    const int outIdx = (y * w + x) * 4;
                    dst[outIdx] = static_cast<uint8_t>(std::clamp(static_cast<int>(sumR * inv), 0, 255));
                    dst[outIdx + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(sumG * inv), 0, 255));
                    dst[outIdx + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(sumB * inv), 0, 255));
                    dst[outIdx + 3] = 255;

                    int remY = std::clamp(y - r, 0, h - 1);
                    int addY = std::clamp(y + r + 1, 0, h - 1);
                    const int remIdx = (remY * w + x) * 4;
                    const int addIdx = (addY * w + x) * 4;
                    sumR += src[addIdx] - src[remIdx];
                    sumG += src[addIdx + 1] - src[remIdx + 1];
                    sumB += src[addIdx + 2] - src[remIdx + 2];
                }
            }
        }

        std::string wallpaperKey(const std::string &path)
        {
            std::error_code ec;
            auto t = fs::last_write_time(path, ec);
            auto sz = fs::file_size(path, ec);
            return path + "|" + std::to_string(static_cast<long long>(t.time_since_epoch().count())) + "|" + std::to_string(static_cast<unsigned long long>(sz));
        }

        // Decode + downsample to ~480px wide (fast blur, tiny memory). RGBA32 out.
        bool decodeWallpaper(const std::string &path, std::vector<uint8_t> &out, int &outW, int &outH)
        {
            std::ifstream wf(path, std::ios::binary | std::ios::ate);
            if (!wf.is_open())
                return false;
            std::streamsize sz = wf.tellg();
            if (sz <= 0 || sz > 64 * 1024 * 1024)
                return false;
            wf.seekg(0, std::ios::beg);
            std::vector<unsigned char> fileBytes(static_cast<size_t>(sz));
            if (!wf.read(reinterpret_cast<char *>(fileBytes.data()), sz))
                return false;

            int srcW = 0, srcH = 0, comp = 0;
            unsigned char *img = stbi_load_from_memory(fileBytes.data(), static_cast<int>(fileBytes.size()), &srcW, &srcH, &comp, 4);
            if (!img || srcW <= 0 || srcH <= 0)
            {
                if (img)
                    stbi_image_free(img);
                return false;
            }
            outW = std::min(480, srcW);
            outH = std::max(1, (srcH * outW) / srcW);
            out.resize(static_cast<size_t>(outW) * outH * 4);
            for (int dy = 0; dy < outH; ++dy)
            {
                int sy = std::clamp((dy * srcH) / outH, 0, srcH - 1);
                for (int dx = 0; dx < outW; ++dx)
                {
                    int sx = std::clamp((dx * srcW) / outW, 0, srcW - 1);
                    const size_t sIdx = (static_cast<size_t>(sy) * srcW + sx) * 4;
                    const size_t dIdx = (static_cast<size_t>(dy) * outW + dx) * 4;
                    out[dIdx] = img[sIdx];
                    out[dIdx + 1] = img[sIdx + 1];
                    out[dIdx + 2] = img[sIdx + 2];
                    out[dIdx + 3] = 255;
                }
            }
            stbi_image_free(img);
            return true;
        }
    } // namespace

    BackdropBlur::~BackdropBlur()
    {
        shutdown();
    }

    std::string BackdropBlur::detectWallpaperPath()
    {
#ifdef _WIN32
        char buf[MAX_PATH] = {};
        if (SystemParametersInfoA(SPI_GETDESKWALLPAPER, MAX_PATH, buf, 0) && buf[0])
        {
            std::error_code ec;
            if (fs::exists(buf, ec))
                return std::string(buf);
        }
        return "";
#elif defined(__linux__)
        const char *cmds[] = {
            "gsettings get org.cinnamon.desktop.background picture-uri 2>/dev/null",
            "gsettings get org.gnome.desktop.background picture-uri-dark 2>/dev/null",
            "gsettings get org.gnome.desktop.background picture-uri 2>/dev/null",
            "xfconf-query -c xfce4-desktop -p /backdrop/screen0/monitor0/workspace0/last-image 2>/dev/null"};
        for (const char *cmd : cmds)
        {
            std::string p = cleanWallpaperUri(runQuickCmd(cmd));
            if (!p.empty())
            {
                std::error_code ec;
                if (fs::exists(p, ec) && fs::is_regular_file(p, ec))
                    return p;
            }
        }
        return "";
#else
        return "";
#endif
    }

    bool BackdropBlur::init(SDL_Renderer *renderer, SDL_Window * /*window*/, int initialRadius)
    {
        shutdown();
        renderer_ = renderer;
        radius_ = std::clamp(initialRadius, 0, 40);
        if (!renderer_)
            return false;

        startWatcher(); // keep watching even if there is no wallpaper yet (it may be set later)

        std::string path = detectWallpaperPath();
        if (path.empty())
            return false;
        Pending p;
        if (!decodeWallpaper(path, p.pixels, p.w, p.h))
            return false;
        texW_ = p.w;
        texH_ = p.h;
        basePixels_ = std::move(p.pixels);
        {
            std::lock_guard<std::mutex> lk(mu_);
            loadedKey_ = wallpaperKey(path);
        }
        return rebuildBlurTexture(radius_);
    }

    void BackdropBlur::shutdown()
    {
        stopWatcher();
        if (blurTex_)
        {
            SDL_DestroyTexture(blurTex_);
            blurTex_ = nullptr;
        }
        basePixels_.clear();
        texW_ = 0;
        texH_ = 0;
        renderer_ = nullptr;
    }

    void BackdropBlur::setBlurRadius(int radius)
    {
        int clamped = std::clamp(radius, 0, 40);
        if (clamped == radius_ && blurTex_)
            return;
        radius_ = clamped;
        if (!basePixels_.empty() && renderer_)
            rebuildBlurTexture(radius_);
    }

    bool BackdropBlur::rebuildBlurTexture(int radius)
    {
        if (!renderer_ || basePixels_.empty() || texW_ <= 0 || texH_ <= 0)
            return false;

        std::vector<uint8_t> bufA = basePixels_;
        std::vector<uint8_t> bufB(basePixels_.size(), 255);

        // Scale radius from screen px to 480px-wide texture space
        int texRadius = std::clamp((radius * texW_) / 1920, 0, 24);
        if (texRadius > 0)
        {
            for (int pass = 0; pass < 3; ++pass)
            {
                boxBlurH(bufA.data(), bufB.data(), texW_, texH_, texRadius);
                boxBlurV(bufB.data(), bufA.data(), texW_, texH_, texRadius);
            }
        }

        if (!blurTex_)
        {
            blurTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32,
                                         SDL_TEXTUREACCESS_STATIC, texW_, texH_);
            if (!blurTex_)
                return false;
            SDL_SetTextureBlendMode(blurTex_, SDL_BLENDMODE_NONE);
            SDL_SetTextureScaleMode(blurTex_, SDL_SCALEMODE_LINEAR);
        }
        SDL_UpdateTexture(blurTex_, nullptr, bufA.data(), texW_ * 4);
        return true;
    }

    void BackdropBlur::startWatcher()
    {
        if (watcher_.joinable())
            return;
        stopWatch_ = false;
        watcher_ = std::thread([this] { watcherLoop(); });
    }

    void BackdropBlur::stopWatcher()
    {
        if (!watcher_.joinable())
            return;
        {
            std::lock_guard<std::mutex> lk(mu_);
            stopWatch_ = true;
        }
        cv_.notify_all();
        watcher_.join();
        pendingReady_ = false;
        pending_ = Pending{};
    }

    void BackdropBlur::watcherLoop()
    {
        constexpr auto kPeriod = std::chrono::seconds(2);
        std::unique_lock<std::mutex> lk(mu_);
        while (!stopWatch_)
        {
            cv_.wait_for(lk, kPeriod, [this] { return stopWatch_; });
            if (stopWatch_)
                break;
            if (!enabled_.load())
                continue; // nothing is drawn in OS Glass mode: don't spend time on it
            std::string known = loadedKey_;
            lk.unlock();
            std::string path = detectWallpaperPath(); // may spawn gsettings: keep off the render thread
            std::string key = path.empty() ? std::string() : wallpaperKey(path);
            Pending fresh;
            bool ok = !key.empty() && key != known && decodeWallpaper(path, fresh.pixels, fresh.w, fresh.h);
            lk.lock();
            if (ok && !stopWatch_)
            {
                loadedKey_ = key;
                pending_ = std::move(fresh);
                pendingReady_ = true;
            }
        }
    }

    bool BackdropBlur::pollWallpaperChange()
    {
        Pending p;
        {
            std::unique_lock<std::mutex> lk(mu_, std::try_to_lock);
            if (!lk.owns_lock() || !pendingReady_)
                return false;
            p = std::move(pending_);
            pendingReady_ = false;
        }
        if (!renderer_ || p.w <= 0 || p.h <= 0)
            return false;
        const bool sizeChanged = (p.w != texW_ || p.h != texH_);
        basePixels_ = std::move(p.pixels);
        texW_ = p.w;
        texH_ = p.h;
        if (sizeChanged && blurTex_)
        {
            SDL_DestroyTexture(blurTex_);
            blurTex_ = nullptr;
        }
        return rebuildBlurTexture(radius_);
    }

    void BackdropBlur::renderBackdrop(SDL_Window *window, int winW, int winH) const
    {
        renderBackdropRect(window, winW, winH, 0, 0, winW, winH);
    }

    bool BackdropBlur::backdropSource(SDL_Window *window, int winW, int winH, int rx, int ry, int rw, int rh,
                                      SDL_Texture *&tex, SDL_FRect &uv) const
    {
        if (!renderer_ || !blurTex_ || !window || winW <= 0 || winH <= 0 || rw <= 0 || rh <= 0)
            return false;

        SDL_Rect dispBounds{0, 0, 1920, 1080};
        SDL_DisplayID dispId = SDL_GetDisplayForWindow(window);
        if (dispId != 0)
            SDL_GetDisplayBounds(dispId, &dispBounds);

        int wx = 0, wy = 0;
        SDL_GetWindowPosition(window, &wx, &wy);

        float relX = static_cast<float>(wx + rx - dispBounds.x) / static_cast<float>(std::max(1, dispBounds.w));
        float relY = static_cast<float>(wy + ry - dispBounds.y) / static_cast<float>(std::max(1, dispBounds.h));
        float relW = static_cast<float>(rw) / static_cast<float>(std::max(1, dispBounds.w));
        float relH = static_cast<float>(rh) / static_cast<float>(std::max(1, dispBounds.h));

        float sx = std::clamp(relX, 0.0f, 0.98f) * static_cast<float>(texW_);
        float sy = std::clamp(relY, 0.0f, 0.98f) * static_cast<float>(texH_);
        float sw = std::clamp(relW * static_cast<float>(texW_), 1.0f, static_cast<float>(texW_) - sx);
        float sh = std::clamp(relH * static_cast<float>(texH_), 1.0f, static_cast<float>(texH_) - sy);

        tex = blurTex_;
        uv = SDL_FRect{sx / static_cast<float>(texW_), sy / static_cast<float>(texH_),
                       sw / static_cast<float>(texW_), sh / static_cast<float>(texH_)};
        return true;
    }

    void BackdropBlur::renderBackdropRect(SDL_Window *window, int winW, int winH, int rx, int ry, int rw, int rh) const
    {
        SDL_Texture *tex = nullptr;
        SDL_FRect uv{};
        if (!backdropSource(window, winW, winH, rx, ry, rw, rh, tex, uv))
            return;
        SDL_FRect src{uv.x * static_cast<float>(texW_), uv.y * static_cast<float>(texH_),
                      uv.w * static_cast<float>(texW_), uv.h * static_cast<float>(texH_)};
        SDL_FRect dst{static_cast<float>(rx), static_cast<float>(ry), static_cast<float>(rw), static_cast<float>(rh)};
        SDL_RenderTexture(renderer_, tex, &src, &dst);
    }
} // namespace xterm
