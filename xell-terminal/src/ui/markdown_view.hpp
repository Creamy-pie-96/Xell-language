#pragma once

#include <string>
#include <vector>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"
#include "extension_overlay.hpp"

namespace xterm
{
    struct MarkdownCopyHit
    {
        PixelRect rect{};
        std::string code;
        int blockIndex = -1;
    };

    struct MarkdownLinkHit
    {
        PixelRect rect{};
        std::string url;
    };

    // Shared Markdown parser & pixel renderer used by AIPanel and Editor Markdown Preview.
    class MarkdownView
    {
    public:
        static int measureHeight(UIRenderer &ui, const std::string &md, int maxWidth);

        // Renders markdown starting at (area.x, area.y - scrollY) clipped to `area`.
        // Returns total content height in pixels and populates clickable Copy button hits (absolute coords).
        static int render(UIRenderer &ui,
                          const PixelRect &area,
                          int scrollY,
                          const std::string &md,
                          const UITheme &theme,
                          std::vector<MarkdownCopyHit> &copyHitsOut,
                          int hoverX = -1,
                          int hoverY = -1,
                          int copiedBlockIdx = -1,
                          Color baseTextColor = Color{0, 0, 0, 0},
                          std::vector<MarkdownLinkHit> *linkHitsOut = nullptr,
                          std::vector<SurfaceRect> *surfacesOut = nullptr,
                          std::uint64_t surfaceIdBase = 0x500000ULL);
    };
} // namespace xterm
