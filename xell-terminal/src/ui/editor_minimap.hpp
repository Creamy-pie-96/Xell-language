#pragma once

#include <string>
#include <vector>
#include "../editor/editor_view.hpp"
#include "../editor/text_buffer.hpp"
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"

namespace xterm
{
    struct BreadcrumbHit
    {
        PixelRect rect{};
        std::string fullPath;
        int symbolLine = -1;
        bool isSymbol = false;
    };

    class EditorMinimap
    {
    public:
        static void shutdown();

        static std::string findEnclosingSymbol(const TextBuffer &buf, int cursorLine);
        static int findEnclosingSymbolLine(const TextBuffer &buf, int cursorLine, std::string *nameOut = nullptr);

        static void renderBreadcrumbBar(UIRenderer &ui,
                                        const PixelRect &barRect,
                                        const std::string &filePath,
                                        const std::string &workspaceRoot,
                                        const std::string &symbolName,
                                        int symbolLine,
                                        const UITheme &theme,
                                        int hoverX,
                                        int hoverY,
                                        std::vector<BreadcrumbHit> &hitsOut);

        static void renderMinimap(UIRenderer &ui,
                                  const PixelRect &minimapRect,
                                  const TextBuffer &buf,
                                  const EditorView *view,
                                  int scrollRow,
                                  int visibleRows,
                                  int cursorLine,
                                  const UITheme &theme,
                                  bool hovered);

        static int targetScrollRow(const PixelRect &minimapRect,
                                   int py,
                                   int totalLines,
                                   int visibleRows);
    };
} // namespace xterm
