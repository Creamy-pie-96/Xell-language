#pragma once

#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <SDL3/SDL.h>
#include "nxel_document.hpp"
#include "nxel_kernel_client.hpp"
#include "../editor/text_buffer.hpp"
#include "../highlight/highlighter.hpp"
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"
#include "../ui/markdown_view.hpp"
#include "../ui/ui_button.hpp"
#include "../ui/extension_overlay.hpp"

namespace xterm
{
    class NotebookView
    {
    public:
        enum class DesiredCursor
        {
            Arrow,
            Hand,
            IBeam
        };

        explicit NotebookView(const ThemeData &themeData);
        ~NotebookView();

        bool loadFromFile(const std::string &path);
        bool save();
        bool saveAs(const std::string &path);

        const std::string &filePath() const { return doc_.filePath; }
        bool isDirty() const { return doc_.dirty; }
        int cellCount() const { return static_cast<int>(doc_.cells.size()); }
        KernelState kernelState() const { return kernel_.state(); }

        void tick();
        bool hasActiveAnimation() const;

        void render(UIRenderer &ui,
                    const PixelRect &bodyRect,
                    const UITheme &theme,
                    int hoverX = -1,
                    int hoverY = -1);

        bool handleMouseDown(int absX, int absY, int button, int clicks);
        bool handleMouseMove(int absX, int absY);
        bool handleMouseUp(int button);
        bool handleMouseWheel(int deltaY);
        bool handleKeyDown(SDL_Keycode key, SDL_Keymod mod);
        bool handleTextInput(const char *utf8);

        DesiredCursor desiredCursor(int absX, int absY) const;
        bool isWaitingForInput() const { return waitingForInput_; }
        const std::vector<SurfaceRect> &petSurfaces() const { return petSurfaces_; }

    private:
        struct CellEditor
        {
            TextBuffer buffer;
            BufferPos cursor{0, 0};
            bool hasSelection = false;
            BufferPos selAnchor{0, 0};
            bool draggingSelection = false;
            PixelRect codeRect{}; // last rendered code area (abs coords)
            int codeLineH = 20;   // last rendered line height (px)
            int codeCharW = 9;    // last rendered monospace advance (px)
            int codeAdvance16 = 144; // width of 16 mono chars (px), for precise hit-testing
            std::unordered_map<int, std::string> lintErrors;
            bool lintDirty = false;
            uint64_t lastEditMs = 0;
            std::vector<std::vector<ColoredSpan>> cachedSpans;
            bool spansDirty = true;
            int cachedMdWidth = -1;
            int cachedMdHeight = 0;
            std::string cachedMdSource;
        };

        struct CellLintResult
        {
            std::string cellId;
            std::string source;
            std::unordered_map<int, std::string> errors;
        };

        struct CellHitInfo
        {
            int cellIndex = -1;
            PixelRect cardRect{};
            PixelRect bodyRect{};
            bool isCode = true;
            bool isEditing = false;
        };

        const ThemeData &themeData_;
        std::unique_ptr<Highlighter> highlighter_;
        NxelDocument doc_;
        NxelKernelClient kernel_;
        std::vector<CellEditor> editors_;

        int activeCell_ = 0;
        int scrollY_ = 0;
        mutable int maxScrollY_ = 0;
        uint64_t caretResetMs_ = 0;

        // Run All queue
        bool runAllActive_ = false;
        int runAllNextIdx_ = 0;

        // Per-frame hit tracking (mutable for const-friendly queries if needed)
        PixelRect lastBodyRect_{};
        PixelRect toolbarRect_{};
        std::vector<UIButtonHit> buttonHits_;
        std::vector<MarkdownCopyHit> mdCopyHits_;
        std::vector<CellHitInfo> cellHits_;
        int mdCopiedBlockIdx_ = -1;
        uint64_t mdCopiedUntilMs_ = 0;

        void syncEditorsFromDoc();
        void syncCellSourceFromEditor(int idx);
        void ensureCellVisible(int idx);

        void runCell(int idx);
        void runAllCells();
        void stopExecution();
        void restartKernel();
        void clearAllOutputs();
        void insertCell(int index, CellType type);
        void deleteCell(int index);
        void moveCell(int index, int delta);

        void ensureKernelStarted();
        void handleButtonAction(int btnId);
        void clampCursor(int idx);
        std::pair<BufferPos, BufferPos> normalizedSelection(int idx) const;
        std::string selectedText(int idx) const;
        void deleteSelection(int idx);
        BufferPos positionFromMouse(int idx, int absX, int absY) const;
        void parseErrorsIntoMap(const std::string &errText, std::unordered_map<int, std::string> &out) const;
        void pollCellLint();

        bool lintInFlight_ = false;
        std::future<CellLintResult> lintFuture_;
        uint32_t lastThemeSig_ = 0;
        std::vector<SurfaceRect> petSurfaces_;
        bool waitingForInput_ = false;
        std::string waitingCellId_;
        std::string inputPrompt_;
        std::string stdinInputBuffer_;
        int stdinCursor_ = 0;
    };
} // namespace xterm
