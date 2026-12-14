#include "notebook_view.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace xterm
{
    namespace
    {
        // Global toolbar button IDs (1..99)
        constexpr int kBtnRunAll = 1;
        constexpr int kBtnAddCode = 2;
        constexpr int kBtnAddMd = 3;
        constexpr int kBtnRestart = 4;
        constexpr int kBtnStop = 5;
        constexpr int kBtnClear = 6;
        constexpr int kBtnSave = 7;

        // Per-cell button ID encoding: base + cellIndex * 10
        constexpr int kCellBtnBase = 1000;
        constexpr int kCellActionRun = 0;
        constexpr int kCellActionUp = 1;
        constexpr int kCellActionDown = 2;
        constexpr int kCellActionEditMd = 3;
        constexpr int kCellActionDelete = 4;
        constexpr int kCellActionInsertCodeBelow = 5;
        constexpr int kCellActionInsertMdBelow = 6;

        std::vector<std::string> splitLines(const std::string &s)
        {
            std::vector<std::string> lines;
            size_t start = 0;
            while (true)
            {
                size_t nl = s.find('\n', start);
                if (nl == std::string::npos)
                {
                    lines.push_back(s.substr(start));
                    break;
                }
                lines.push_back(s.substr(start, nl - start));
                start = nl + 1;
            }
            if (lines.empty())
                lines.push_back("");
            return lines;
        }

        std::string formatDuration(double sec)
        {
            char buf[32];
            if (sec < 10.0)
                std::snprintf(buf, sizeof(buf), "%.2fs", sec);
            else if (sec < 60.0)
                std::snprintf(buf, sizeof(buf), "%.1fs", sec);
            else
            {
                int mins = static_cast<int>(sec) / 60;
                double rem = sec - mins * 60;
                std::snprintf(buf, sizeof(buf), "%dm%.0fs", mins, rem);
            }
            return std::string(buf);
        }
    } // namespace

    NotebookView::NotebookView(const ThemeData &themeData)
        : themeData_(themeData)
    {
        highlighter_ = std::make_unique<Highlighter>(themeData_);
        caretResetMs_ = SDL_GetTicks();
    }

    NotebookView::~NotebookView()
    {
        kernel_.stop();
    }

    bool NotebookView::loadFromFile(const std::string &path)
    {
        bool ok = doc_.loadFromFile(path);
        syncEditorsFromDoc();
        activeCell_ = doc_.cells.empty() ? -1 : 0;
        scrollY_ = 0;
        return ok;
    }

    bool NotebookView::save()
    {
        if (doc_.filePath.empty())
            return false;
        for (int i = 0; i < static_cast<int>(doc_.cells.size()); ++i)
            syncCellSourceFromEditor(i);
        return doc_.saveToFile(doc_.filePath);
    }

    bool NotebookView::saveAs(const std::string &path)
    {
        for (int i = 0; i < static_cast<int>(doc_.cells.size()); ++i)
            syncCellSourceFromEditor(i);
        return doc_.saveToFile(path);
    }

    void NotebookView::syncEditorsFromDoc()
    {
        editors_.resize(doc_.cells.size());
        for (size_t i = 0; i < doc_.cells.size(); ++i)
        {
            editors_[i].buffer.loadFromString(doc_.cells[i].source, "cell.xel");
            editors_[i].cursor = {0, 0};
            editors_[i].hasSelection = false;
            editors_[i].spansDirty = true;
            editors_[i].cachedMdWidth = -1;
        }
    }

    void NotebookView::syncCellSourceFromEditor(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(doc_.cells.size()) || idx >= static_cast<int>(editors_.size()))
            return;
        const auto &buf = editors_[idx].buffer;
        std::string s;
        for (int r = 0; r < buf.lineCount(); ++r)
        {
            if (r > 0)
                s.push_back('\n');
            s += buf.getLine(r);
        }
        if (s != doc_.cells[idx].source)
        {
            doc_.cells[idx].source = std::move(s);
            doc_.dirty = true;
            editors_[idx].spansDirty = true;
            editors_[idx].cachedMdWidth = -1;
            if (doc_.cells[idx].type == CellType::Code)
            {
                editors_[idx].lintDirty = true;
                editors_[idx].lastEditMs = SDL_GetTicks();
            }
        }
    }

    void NotebookView::ensureKernelStarted()
    {
        if (kernel_.state() == KernelState::Dead || kernel_.state() == KernelState::Error)
            kernel_.start();
    }

    void NotebookView::runCell(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(doc_.cells.size()))
            return;
        auto &cell = doc_.cells[idx];
        if (cell.type == CellType::Markdown)
        {
            syncCellSourceFromEditor(idx);
            cell.editingMarkdown = false;
            return;
        }

        syncCellSourceFromEditor(idx);
        ensureKernelStarted();

        cell.outputs.clear();
        cell.running = true;
        cell.lastError = false;
        cell.runStartMs = SDL_GetTicks();
        cell.lastDurationSec = -1.0;
        waitingForInput_ = false;
        waitingCellId_.clear();
        inputPrompt_.clear();
        stdinInputBuffer_.clear();
        stdinCursor_ = 0;

        if (!kernel_.execute(cell.id, cell.source))
        {
            cell.running = false;
            cell.lastError = true;
            cell.outputs.push_back({"stderr", "Failed to start or communicate with `xell --kernel`."});
        }
    }

    void NotebookView::runAllCells()
    {
        if (doc_.cells.empty())
            return;
        runAllActive_ = true;
        runAllNextIdx_ = 0;
        while (runAllNextIdx_ < static_cast<int>(doc_.cells.size()))
        {
            if (doc_.cells[runAllNextIdx_].type == CellType::Code)
            {
                int idx = runAllNextIdx_++;
                runCell(idx);
                return;
            }
            doc_.cells[runAllNextIdx_].editingMarkdown = false;
            ++runAllNextIdx_;
        }
        runAllActive_ = false;
    }

    void NotebookView::stopExecution()
    {
        runAllActive_ = false;
        waitingForInput_ = false;
        waitingCellId_.clear();
        inputPrompt_.clear();
        stdinInputBuffer_.clear();
        stdinCursor_ = 0;
        uint64_t now = SDL_GetTicks();
        for (auto &c : doc_.cells)
        {
            if (c.running)
            {
                c.running = false;
                c.lastError = true;
                c.lastDurationSec = static_cast<double>(now - c.runStartMs) / 1000.0;
                c.outputs.push_back({"stderr", "[Interrupted by user]"});
            }
        }
        kernel_.interruptAndRestart();
    }

    void NotebookView::restartKernel()
    {
        runAllActive_ = false;
        waitingForInput_ = false;
        waitingCellId_.clear();
        inputPrompt_.clear();
        stdinInputBuffer_.clear();
        stdinCursor_ = 0;
        for (auto &c : doc_.cells)
            c.running = false;
        kernel_.interruptAndRestart();
    }

    void NotebookView::clearAllOutputs()
    {
        for (auto &c : doc_.cells)
        {
            c.outputs.clear();
            c.executionCount = -1;
            c.lastError = false;
            c.lastDurationSec = -1.0;
        }
        doc_.dirty = true;
    }

    void NotebookView::insertCell(int index, CellType type)
    {
        index = std::clamp(index, 0, static_cast<int>(doc_.cells.size()));
        NxelCell cell;
        cell.id = NxelDocument::generateCellId();
        cell.type = type;
        cell.editingMarkdown = (type == CellType::Markdown);
        doc_.cells.insert(doc_.cells.begin() + index, std::move(cell));

        CellEditor ed;
        ed.buffer.loadFromString("", "cell.xel");
        editors_.insert(editors_.begin() + index, std::move(ed));

        activeCell_ = index;
        doc_.dirty = true;
        caretResetMs_ = SDL_GetTicks();
    }

    void NotebookView::deleteCell(int index)
    {
        if (doc_.cells.size() <= 1 || index < 0 || index >= static_cast<int>(doc_.cells.size()))
            return;
        doc_.cells.erase(doc_.cells.begin() + index);
        editors_.erase(editors_.begin() + index);
        activeCell_ = std::clamp(activeCell_, 0, static_cast<int>(doc_.cells.size()) - 1);
        doc_.dirty = true;
    }

    void NotebookView::moveCell(int index, int delta)
    {
        int target = index + delta;
        if (index < 0 || index >= static_cast<int>(doc_.cells.size()) ||
            target < 0 || target >= static_cast<int>(doc_.cells.size()))
            return;
        std::swap(doc_.cells[index], doc_.cells[target]);
        std::swap(editors_[index], editors_[target]);
        if (activeCell_ == index)
            activeCell_ = target;
        else if (activeCell_ == target)
            activeCell_ = index;
        doc_.dirty = true;
    }

    void NotebookView::tick()
    {
        KernelResponse resp;
        while (kernel_.pollResponse(resp))
        {
            if (resp.status == "input_request")
            {
                waitingForInput_ = true;
                waitingCellId_ = resp.cellId;
                inputPrompt_ = resp.promptText;
                stdinInputBuffer_.clear();
                stdinCursor_ = 0;
                caretResetMs_ = SDL_GetTicks();
                continue;
            }

            uint64_t now = SDL_GetTicks();
            for (size_t i = 0; i < doc_.cells.size(); ++i)
            {
                auto &c = doc_.cells[i];
                if (c.id == resp.cellId)
                {
                    if (waitingCellId_ == resp.cellId)
                    {
                        waitingForInput_ = false;
                        waitingCellId_.clear();
                        inputPrompt_.clear();
                        stdinInputBuffer_.clear();
                        stdinCursor_ = 0;
                    }
                    c.running = false;
                    c.lastDurationSec = static_cast<double>(now - c.runStartMs) / 1000.0;
                    if (resp.executionCount >= 0)
                        c.executionCount = resp.executionCount;
                    if (!resp.stdoutText.empty())
                        c.outputs.push_back({"stdout", resp.stdoutText});
                    if (!resp.resultText.empty())
                        c.outputs.push_back({"result", resp.resultText});
                    if (!resp.stderrText.empty())
                    {
                        c.outputs.push_back({"stderr", resp.stderrText});
                        c.lastError = true;
                        if (i < editors_.size())
                        {
                            editors_[i].lintErrors.clear();
                            parseErrorsIntoMap(resp.stderrText, editors_[i].lintErrors);
                        }
                    }
                    else
                    {
                        c.lastError = (resp.status == "error");
                        if (!c.lastError && i < editors_.size())
                            editors_[i].lintErrors.clear();
                    }
                    doc_.dirty = true;
                    break;
                }
            }

            if (runAllActive_)
            {
                if (resp.status == "error")
                {
                    runAllActive_ = false;
                }
                else
                {
                    while (runAllNextIdx_ < static_cast<int>(doc_.cells.size()) &&
                           doc_.cells[runAllNextIdx_].type != CellType::Code)
                    {
                        doc_.cells[runAllNextIdx_].editingMarkdown = false;
                        ++runAllNextIdx_;
                    }
                    if (runAllNextIdx_ < static_cast<int>(doc_.cells.size()))
                    {
                        int nextIdx = runAllNextIdx_++;
                        runCell(nextIdx);
                    }
                    else
                    {
                        runAllActive_ = false;
                    }
                }
            }
        }
        pollCellLint();
    }

    bool NotebookView::hasActiveAnimation() const
    {
        if (kernel_.isRunning())
            return true;
        for (const auto &c : doc_.cells)
        {
            if (c.running)
                return true;
        }
        return false;
    }

    void NotebookView::render(UIRenderer &ui,
                              const PixelRect &bodyRect,
                              const UITheme &theme,
                              int hoverX,
                              int hoverY)
    {
        if (bodyRect.empty())
            return;

        lastBodyRect_ = bodyRect;
        buttonHits_.clear();
        mdCopyHits_.clear();
        cellHits_.clear();
        petSurfaces_.clear();

        const uint64_t nowMs = SDL_GetTicks();
        if (mdCopiedBlockIdx_ >= 0 && nowMs > mdCopiedUntilMs_)
            mdCopiedBlockIdx_ = -1;

        // 1. Canvas background — IDE's background
        ui.pushClip(bodyRect);
        ui.fillSurface(bodyRect, theme.surfaces.windowBackdrop);

        // 2. Sticky top toolbar
        constexpr int kToolbarH = 38;
        toolbarRect_ = {bodyRect.x, bodyRect.y, bodyRect.w, kToolbarH};
        ui.fillSurface(toolbarRect_, theme.surfaces.titleBarBg);
        ui.drawHairlineH(toolbarRect_.x, toolbarRect_.y + toolbarRect_.h - 1, toolbarRect_.w, theme.surfaces.borderSubtle);

        bool anyRunning = hasActiveAnimation();
        int bx = toolbarRect_.x + 12;
        const int by = toolbarRect_.y + (kToolbarH - UIButton::heightForSize(ButtonSize::Compact)) / 2;
        const int bh = UIButton::heightForSize(ButtonSize::Compact);

        auto addToolbarBtn = [&](int id, const std::string &lbl, ButtonVariant var, bool play = false, bool stop = false, bool disabled = false, bool loading = false)
        {
            ButtonSpec spec;
            spec.id = id;
            spec.label = lbl;
            spec.variant = var;
            spec.size = ButtonSize::Compact;
            spec.radius = 5.0f;
            spec.playIcon = play;
            spec.stopIcon = stop;
            int bw = UIButton::measureWidth(ui, spec);
            if (bx + bw > toolbarRect_.x + toolbarRect_.w - 140)
                return;
            UIButton::drawAndRegister(ui, {bx, by, bw, bh}, spec, theme, hoverX, hoverY, buttonHits_,
                                      false, disabled, loading, false, nowMs);
            bx += bw + 6;
        };

        addToolbarBtn(kBtnRunAll, "Run All", ButtonVariant::Primary, true, false, anyRunning, anyRunning);
        addToolbarBtn(kBtnAddCode, "+ Code", ButtonVariant::Secondary);
        addToolbarBtn(kBtnAddMd, "+ Markdown", ButtonVariant::Secondary);
        addToolbarBtn(kBtnStop, "Stop", ButtonVariant::Danger, false, true, !anyRunning);
        addToolbarBtn(kBtnRestart, "Restart", ButtonVariant::Ghost);
        addToolbarBtn(kBtnClear, "Clear", ButtonVariant::Ghost);
        addToolbarBtn(kBtnSave, doc_.dirty ? "Save*" : "Save", doc_.dirty ? ButtonVariant::Primary : ButtonVariant::Ghost);

        // Right-aligned Kernel Status Pill
        {
            std::string statusText = "Xell • Idle";
            Color dotCol = theme.status.success;
            if (anyRunning)
            {
                double elapsed = 0.0;
                for (const auto &c : doc_.cells)
                {
                    if (c.running)
                    {
                        elapsed = static_cast<double>(nowMs - c.runStartMs) / 1000.0;
                        break;
                    }
                }
                statusText = "Running " + formatDuration(elapsed);
                dotCol = theme.text.accent;
            }
            else if (kernel_.state() == KernelState::Error)
            {
                statusText = "Kernel Error";
                dotCol = theme.status.error;
            }
            else if (kernel_.state() == KernelState::Dead)
            {
                statusText = "Xell • Ready";
                dotCol = theme.text.muted;
            }

            int pillTextW = ui.measureText(statusText, UIFontRole::UISmall).first;
            int pillW = pillTextW + 26;
            PixelRect pill{toolbarRect_.x + toolbarRect_.w - pillW - 12, by, pillW, bh};
            ui.fillRoundedRect(pill, 11.0f, theme.controls.buttonBg);
            ui.strokeRoundedRect(pill, 11.0f, anyRunning ? theme.text.accent.withAlpha(140) : theme.surfaces.borderSubtle, 1.0f);

            float pulse = anyRunning ? (0.55f + 0.45f * std::sin(static_cast<float>(nowMs) * 0.008f)) : 1.0f;
            ui.fillCircle(static_cast<float>(pill.x + 11), pill.y + pill.h * 0.5f, 3.6f,
                          dotCol.withAlpha(static_cast<uint8_t>(255 * pulse)));
            ui.drawText(pill.x + 19, pill.y + (pill.h - ui.lineHeight(UIFontRole::UISmall)) / 2,
                        statusText, UIFontRole::UISmall, theme.text.secondary);
            if (pill.w > 24)
                petSurfaces_.push_back({0x40099ULL, static_cast<float>(pill.x), static_cast<float>(pill.y),
                                        static_cast<float>(pill.w), 2.0f, SurfaceKind::PanelTop});
        }

        // Emit toolbar buttons as walkable upper surfaces
        for (const auto &bh : buttonHits_)
        {
            if (bh.id < 100 && bh.rect.w > 16)
                petSurfaces_.push_back({0x40000ULL + static_cast<std::uint64_t>(bh.id),
                                        static_cast<float>(bh.rect.x), static_cast<float>(bh.rect.y),
                                        static_cast<float>(bh.rect.w), 2.0f, SurfaceKind::PanelTop});
        }

        // 3. Scrollable cells viewport
        PixelRect contentArea{bodyRect.x, bodyRect.y + kToolbarH, bodyRect.w, std::max(0, bodyRect.h - kToolbarH)};
        ui.pushClip(contentArea);

        const int padX = 24;
        const int maxCardW = std::min(960, std::max(240, contentArea.w - padX * 2));
        const int cardX = contentArea.x + std::max(padX, (contentArea.w - maxCardW) / 2);
        const int gutterW = 54;
        const int codeLineH = std::max(18, ui.lineHeight(UIFontRole::MonoCode) + 4);
        const int smallH = ui.lineHeight(UIFontRole::UISmall);
        const int monoSmallH = std::max(16, ui.lineHeight(UIFontRole::MonoSmall) + 3);

        uint32_t themeSig = (static_cast<uint32_t>(theme.syntax.keyword.r) << 24) ^
                            (static_cast<uint32_t>(theme.syntax.keyword.g) << 16) ^
                            (static_cast<uint32_t>(theme.syntax.string.b) << 8) ^
                            static_cast<uint32_t>(theme.syntax.function.g);
        if (themeSig != lastThemeSig_)
        {
            lastThemeSig_ = themeSig;
            highlighter_->applySyntaxOverrides(theme.syntax);
            for (auto &e : editors_)
                e.spansDirty = true;
        }
        const bool caretOn = (((nowMs - caretResetMs_) / 530) % 2) == 0;

        int curY = contentArea.y + 18 - scrollY_;
        int contentStartY = curY;

        for (int ci = 0; ci < static_cast<int>(doc_.cells.size()); ++ci)
        {
            auto &cell = doc_.cells[ci];
            auto &ed = editors_[ci];
            const bool isFocused = (ci == activeCell_);
            const bool isCode = (cell.type == CellType::Code);
            const bool isEditing = isCode || cell.editingMarkdown;

            const int innerX = cardX + gutterW + 10;
            const int innerW = std::max(80, maxCardW - gutterW - 22);
            const int headerH = 26;

            // Measure body height
            int bodyH = 0;
            if (isEditing)
            {
                int lines = std::max(1, ed.buffer.lineCount());
                bodyH = lines * codeLineH + 14;
            }
            else
            {
                const std::string &mdSrc = cell.source.empty() ? "*Empty markdown cell — double-click to edit*" : cell.source;
                int mdW = innerW - 8;
                if (ed.cachedMdWidth != mdW || ed.cachedMdSource != mdSrc)
                {
                    ed.cachedMdHeight = MarkdownView::measureHeight(ui, mdSrc, mdW);
                    ed.cachedMdWidth = mdW;
                    ed.cachedMdSource = mdSrc;
                }
                bodyH = std::max(28, ed.cachedMdHeight + 12);
            }

            // Measure output height
            int outputsH = 0;
            struct MeasuredOut
            {
                std::string type;
                std::vector<std::string> lines;
                int h = 0;
            };
            std::vector<MeasuredOut> measuredOuts;
            if (isCode && !cell.outputs.empty())
            {
                outputsH += 8;
                for (const auto &o : cell.outputs)
                {
                    MeasuredOut mo;
                    mo.type = o.type;
                    std::string trimmed = o.text;
                    while (!trimmed.empty() && trimmed.back() == '\n')
                        trimmed.pop_back();
                    mo.lines = splitLines(trimmed);
                    mo.h = static_cast<int>(mo.lines.size()) * monoSmallH + 10;
                    outputsH += mo.h + 4;
                    measuredOuts.push_back(std::move(mo));
                }
            }
            const bool isWaitingCell = (isCode && waitingForInput_ && cell.id == waitingCellId_);
            const int inputBarH = monoSmallH + 14;
            if (isWaitingCell)
            {
                if (cell.outputs.empty())
                    outputsH += 8;
                outputsH += inputBarH + 4;
            }

            int cardH = headerH + bodyH + outputsH + 10;
            PixelRect cardRect{cardX, curY, maxCardW, cardH};
            bool cardHovered = (hoverX >= 0 && hoverY >= 0 && cardRect.contains(hoverX, hoverY));

            // Only draw if visible inside contentArea
            if (cardRect.y + cardRect.h > contentArea.y && cardRect.y < contentArea.y + contentArea.h)
            {
                // Card background: Editor's background for code, subtle surface for markdown
                Color cardBg = isCode ? theme.surfaces.editorBg : Color::lerp(theme.surfaces.editorBg, theme.surfaces.sidebarBg, 0.35f);
                ui.fillRoundedRect(cardRect, 8.0f, cardBg);

                Color borderCol = cell.running ? theme.text.accent
                                               : (isFocused ? theme.text.accent.withAlpha(180)
                                                            : (cardHovered ? theme.surfaces.borderStrong : theme.surfaces.borderSubtle));
                ui.strokeRoundedRect(cardRect, 8.0f, borderCol, isFocused || cell.running ? 1.4f : 1.0f);

                if (cardRect.y >= contentArea.y && cardRect.y < contentArea.y + contentArea.h && cardRect.w > 24)
                    petSurfaces_.push_back({0x41000ULL + static_cast<std::uint64_t>(ci),
                                            static_cast<float>(cardRect.x), static_cast<float>(cardRect.y),
                                            static_cast<float>(cardRect.w), 2.0f, SurfaceKind::PanelTop});

                // Left focus accent strip
                if (isFocused || cell.running)
                {
                    PixelRect strip{cardRect.x + 1, cardRect.y + 8, 3, cardRect.h - 16};
                    ui.fillRoundedRect(strip, 1.5f, cell.running ? theme.text.accent : theme.text.accent.withAlpha(200));
                }

                // Animated shimmer bar at top of running cell
                if (cell.running)
                {
                    float phase = static_cast<float>((nowMs % 1400) / 1400.0);
                    int barW = std::max(40, cardRect.w / 3);
                    int barX = cardRect.x + static_cast<int>(phase * (cardRect.w - barW));
                    ui.fillRoundedRect({barX, cardRect.y, barW, 2}, 1.0f, theme.text.accent);
                }

                // Gutter area
                PixelRect gutterRect{cardRect.x, cardRect.y, gutterW, cardRect.h};
                ui.drawHairlineV(gutterRect.x + gutterW, cardRect.y + 6, cardRect.h - 12, theme.surfaces.borderSubtle);

                // Gutter Run/Stop button
                if (isCode)
                {
                    ButtonSpec runSpec;
                    runSpec.id = kCellBtnBase + ci * 10 + kCellActionRun;
                    runSpec.variant = cell.running ? ButtonVariant::Danger : ButtonVariant::Primary;
                    runSpec.size = ButtonSize::Compact;
                    runSpec.radius = 11.0f;
                    runSpec.playIcon = !cell.running;
                    runSpec.stopIcon = cell.running;
                    runSpec.circular = true;
                    runSpec.tooltip = cell.running ? "Stop cell" : "Run cell (Shift+Enter)";
                    PixelRect runBtn{cardRect.x + (gutterW - 24) / 2, cardRect.y + 8, 24, 24};
                    UIButton::drawAndRegister(ui, runBtn, runSpec, theme, hoverX, hoverY, buttonHits_,
                                              false, false, cell.running, false, nowMs);
                }

                // Execution badge [ ] / [1] / [*]
                std::string badge = isCode ? (cell.running ? "[*]" : (cell.executionCount >= 0 ? "[" + std::to_string(cell.executionCount) + "]" : "[ ]"))
                                           : "MD";
                int bw = ui.measureText(badge, UIFontRole::MonoSmall).first;
                ui.drawText(cardRect.x + (gutterW - bw) / 2, cardRect.y + (isCode ? 38 : 12),
                            badge, UIFontRole::MonoSmall, cell.running ? theme.text.accent : theme.text.muted);

                // Cell header row
                int hdrY = cardRect.y + 5;
                std::string cellKindLabel = isCode ? "Xell" : "Markdown";
                ui.drawText(innerX, hdrY + 2, cellKindLabel, UIFontRole::UISmall, theme.text.muted);

                // Timer / status badge next to cell kind
                int kindW = ui.measureText(cellKindLabel, UIFontRole::UISmall).first;
                if (cell.running)
                {
                    double sec = static_cast<double>(nowMs - cell.runStartMs) / 1000.0;
                    std::string tStr = "running " + formatDuration(sec);
                    ui.drawText(innerX + kindW + 10, hdrY + 2, tStr, UIFontRole::UISmall, theme.text.accent);
                }
                else if (cell.lastDurationSec >= 0.0)
                {
                    std::string tStr = (cell.lastError ? "✗ " : "✓ ") + formatDuration(cell.lastDurationSec);
                    ui.drawText(innerX + kindW + 10, hdrY + 2, tStr, UIFontRole::UISmall,
                                cell.lastError ? theme.status.error : theme.status.success);
                }

                // Hover / focused cell action buttons (top-right of cell)
                if (cardHovered || isFocused)
                {
                    int ax = cardRect.x + cardRect.w - 8;
                    auto addCellBtn = [&](int action, const std::string &lbl, ButtonVariant var = ButtonVariant::Ghost, bool disabled = false)
                    {
                        ButtonSpec s;
                        s.id = kCellBtnBase + ci * 10 + action;
                        s.label = lbl;
                        s.variant = var;
                        s.size = ButtonSize::Compact;
                        s.radius = 4.0f;
                        int w = UIButton::measureWidth(ui, s);
                        ax -= w;
                        UIButton::drawAndRegister(ui, {ax, hdrY, w, 20}, s, theme, hoverX, hoverY, buttonHits_,
                                                  false, disabled, false, false, nowMs);
                        ax -= 4;
                    };

                    addCellBtn(kCellActionDelete, "×", ButtonVariant::Ghost, doc_.cells.size() <= 1);
                    addCellBtn(kCellActionDown, "↓", ButtonVariant::Ghost, ci + 1 >= static_cast<int>(doc_.cells.size()));
                    addCellBtn(kCellActionUp, "↑", ButtonVariant::Ghost, ci == 0);
                    if (!isCode)
                        addCellBtn(kCellActionEditMd, cell.editingMarkdown ? "Preview" : "Edit", ButtonVariant::Toggle);
                }

                // Cell body
                PixelRect cellBodyRect{innerX, cardRect.y + headerH + 2, innerW, bodyH - 4};
                ed.codeRect = isEditing ? cellBodyRect : PixelRect{};
                ed.codeLineH = codeLineH;
                {
                    // Measure a long run to get an accurate fractional-free advance
                    int w16 = ui.measureText(std::string(16, 'M'), UIFontRole::MonoCode).first;
                    ed.codeCharW = std::max(1, (w16 + 8) / 16);
                    ed.codeAdvance16 = w16;
                }
                cellHits_.push_back({ci, cardRect, cellBodyRect, isCode, isEditing});

                if (isEditing)
                {
                    int clipTop = std::max(cellBodyRect.y, contentArea.y);
                    int clipBot = std::min(cellBodyRect.y + cellBodyRect.h, contentArea.y + contentArea.h);
                    if (clipBot > clipTop)
                    {
                        PixelRect clippedBody{cellBodyRect.x, clipTop, cellBodyRect.w, clipBot - clipTop};
                        ui.pushClip(clippedBody);

                        const int numGutterW = 28;
                        const int textStartX = cellBodyRect.x + numGutterW + 6;
                        const int lines = std::max(1, ed.buffer.lineCount());
                        if (isCode && (ed.spansDirty || static_cast<int>(ed.cachedSpans.size()) != lines))
                        {
                            highlighter_->resetMultilineState();
                            ed.cachedSpans.resize(lines);
                            for (int r = 0; r < lines; ++r)
                                ed.cachedSpans[r] = highlighter_->highlightLine(ed.buffer.getLine(r));
                            ed.spansDirty = false;
                        }
                        auto [selStart, selEnd] = ed.hasSelection ? normalizedSelection(ci) : std::make_pair(BufferPos{0, 0}, BufferPos{0, 0});

                        for (int r = 0; r < lines; ++r)
                        {
                            int ly = cellBodyRect.y + 4 + r * codeLineH;
                            if (ly + codeLineH <= clipTop || ly >= clipBot)
                                continue;
                            std::string line = ed.buffer.getLine(r);
                            const std::vector<ColoredSpan> &spans = isCode ? ed.cachedSpans[r] : std::vector<ColoredSpan>{};

                        // Current line highlight
                        if (isFocused && r == ed.cursor.row)
                            ui.fillRect({cellBodyRect.x + 2, ly, cellBodyRect.w - 4, codeLineH}, theme.editor.activeLineBg);

                        // Lint / runtime error highlight
                        auto errIt = ed.lintErrors.find(r);
                        if (isCode && errIt != ed.lintErrors.end())
                            ui.fillRect({cellBodyRect.x + 2, ly, cellBodyRect.w - 4, codeLineH}, theme.status.error.withAlpha(26));

                        // Selection highlight
                        if (ed.hasSelection && r >= selStart.row && r <= selEnd.row)
                        {
                            int c0 = (r == selStart.row) ? std::clamp(selStart.col, 0, static_cast<int>(line.size())) : 0;
                            int c1 = (r == selEnd.row) ? std::clamp(selEnd.col, 0, static_cast<int>(line.size())) : static_cast<int>(line.size());
                            int x0 = textStartX + (c0 > 0 ? ui.measureText(line.substr(0, c0), UIFontRole::MonoCode).first : 0);
                            int x1 = textStartX + (c1 > 0 ? ui.measureText(line.substr(0, c1), UIFontRole::MonoCode).first : 0);
                            int selW = (r < selEnd.row && c1 == static_cast<int>(line.size())) ? std::max(8, x1 - x0 + 8) : (x1 - x0);
                            if (selW > 0)
                                ui.fillRect({x0, ly, selW, codeLineH}, theme.editor.selectionBg);
                        }

                        std::string lnStr = std::to_string(r + 1);
                        int lnW = ui.measureText(lnStr, UIFontRole::MonoSmall).first;
                        ui.drawText(cellBodyRect.x + numGutterW - lnW - 4, ly + 1, lnStr, UIFontRole::MonoSmall,
                                    (isCode && errIt != ed.lintErrors.end()) ? theme.status.error
                                    : ((isFocused && r == ed.cursor.row) ? theme.text.secondary : theme.text.muted));

                        if (isCode)
                        {
                            int curCol = 0;
                            int drawX = textStartX;
                            for (const auto &sp : spans)
                            {
                                if (sp.startCol > curCol && curCol < static_cast<int>(line.size()))
                                {
                                    std::string gap = line.substr(curCol, sp.startCol - curCol);
                                    ui.drawText(drawX, ly, gap, UIFontRole::MonoCode, theme.text.primary);
                                    drawX += ui.measureText(gap, UIFontRole::MonoCode).first;
                                }
                                int endC = std::min(sp.endCol, static_cast<int>(line.size()));
                                if (endC > sp.startCol)
                                {
                                    std::string seg = line.substr(sp.startCol, endC - sp.startCol);
                                    ui.drawText(drawX, ly, seg, UIFontRole::MonoCode, sp.fg);
                                    drawX += ui.measureText(seg, UIFontRole::MonoCode).first;
                                }
                                curCol = endC;
                            }
                            if (curCol < static_cast<int>(line.size()))
                            {
                                ui.drawText(drawX, ly, line.substr(curCol), UIFontRole::MonoCode, theme.text.primary);
                            }

                            if (errIt != ed.lintErrors.end())
                            {
                                int lineW = line.empty() ? 18 : ui.measureText(line, UIFontRole::MonoCode).first;
                                ui.drawLineThick(static_cast<float>(textStartX), static_cast<float>(ly + codeLineH - 2),
                                                 static_cast<float>(textStartX + lineW), static_cast<float>(ly + codeLineH - 2),
                                                 1.4f, theme.status.error);
                                int msgX = textStartX + lineW + 14;
                                int availW = cellBodyRect.x + cellBodyRect.w - msgX - 6;
                                if (availW > 50)
                                    ui.drawText(msgX, ly + 2, errIt->second, UIFontRole::UISmall, theme.status.error, availW);
                            }
                        }
                        else
                        {
                            ui.drawText(textStartX, ly, line, UIFontRole::MonoCode, theme.text.primary);
                        }

                        if (isFocused && caretOn && r == ed.cursor.row)
                        {
                            int col = std::clamp(ed.cursor.col, 0, static_cast<int>(line.size()));
                            int cx = textStartX + (col > 0 ? ui.measureText(line.substr(0, col), UIFontRole::MonoCode).first : 0);
                            ui.fillRect({cx, ly + 1, 2, codeLineH - 3}, theme.text.accent);
                        }

                        // Emit walkable non-whitespace code segments (ignoring >= 3-space gaps)
                        if ((r & 1) == 0 && ly >= clipTop && ly + codeLineH <= clipBot)
                        {
                            int len = static_cast<int>(line.size());
                            int c = 0;
                            int segIdx = 0;
                            while (c < len)
                            {
                                while (c < len && (line[c] == ' ' || line[c] == '\t'))
                                    ++c;
                                if (c >= len)
                                    break;
                                int segStart = c;
                                int segEnd = c;
                                int spaceRun = 0;
                                while (c < len)
                                {
                                    if (line[c] == ' ' || line[c] == '\t')
                                    {
                                        ++spaceRun;
                                        if (spaceRun >= 3)
                                            break;
                                    }
                                    else
                                    {
                                        spaceRun = 0;
                                        segEnd = c;
                                    }
                                    ++c;
                                }
                                if (segEnd - segStart + 1 >= 3)
                                {
                                    int sx0 = textStartX + (segStart > 0 ? ui.measureText(line.substr(0, segStart), UIFontRole::MonoCode).first : 0);
                                    int sw = ui.measureText(line.substr(segStart, segEnd - segStart + 1), UIFontRole::MonoCode).first;
                                    if (sw > 16)
                                    {
                                        std::uint64_t sid = 0x420000ULL + (static_cast<std::uint64_t>(ci) << 14) +
                                                            (static_cast<std::uint64_t>(r) << 6) + static_cast<std::uint64_t>(segIdx++);
                                        petSurfaces_.push_back({sid, static_cast<float>(sx0), static_cast<float>(ly),
                                                                static_cast<float>(sw), static_cast<float>(codeLineH),
                                                                SurfaceKind::CodeLineWalkable});
                                    }
                                }
                            }
                        }
                        }
                        ui.popClip();
                    }
                }
                else
                {
                    // Rendered Markdown using existing MarkdownView!
                    std::string mdText = cell.source.empty() ? "*Empty markdown cell — double-click to edit*" : cell.source;
                    MarkdownView::render(ui, cellBodyRect.inset(4, 4), 0, mdText, theme, mdCopyHits_,
                                         hoverX, hoverY, mdCopiedBlockIdx_, Color{0, 0, 0, 0}, nullptr,
                                         &petSurfaces_, 0x600000ULL + static_cast<std::uint64_t>(ci) * 0x1000ULL);
                }

                // Cell outputs
                if (!measuredOuts.empty())
                {
                    int oy = cellBodyRect.y + cellBodyRect.h + 6;
                    ui.drawHairlineH(innerX, oy - 3, innerW, theme.surfaces.borderSubtle);
                    for (const auto &mo : measuredOuts)
                    {
                        PixelRect outCard{innerX, oy, innerW, mo.h};
                        if (mo.type == "stderr")
                        {
                            ui.fillRoundedRect(outCard, 5.0f, theme.status.error.withAlpha(24));
                            ui.strokeRoundedRect(outCard, 5.0f, theme.status.error.withAlpha(90), 1.0f);
                        }
                        else if (mo.type == "result")
                        {
                            ui.fillRoundedRect({outCard.x, outCard.y + 2, 3, outCard.h - 4}, 1.5f, theme.text.accent);
                        }

                        Color outCol = (mo.type == "stderr") ? theme.status.error
                                                             : (mo.type == "result" ? theme.text.accent : theme.text.primary);
                        for (size_t li = 0; li < mo.lines.size(); ++li)
                        {
                            ui.drawText(outCard.x + 8, outCard.y + 5 + static_cast<int>(li) * monoSmallH,
                                        mo.lines[li], UIFontRole::MonoSmall, outCol, std::max(20, outCard.w - 16));
                        }
                        oy += mo.h + 4;
                    }
                }
                if (isWaitingCell)
                {
                    int iy = cellBodyRect.y + cellBodyRect.h + 6;
                    if (measuredOuts.empty())
                        ui.drawHairlineH(innerX, iy - 3, innerW, theme.surfaces.borderSubtle);
                    for (const auto &mo : measuredOuts)
                        iy += mo.h + 4;

                    PixelRect inBox{innerX, iy, innerW, inputBarH};
                    ui.fillRoundedRect(inBox, 5.0f, theme.text.accent.withAlpha(22));
                    ui.strokeRoundedRect(inBox, 5.0f, theme.text.accent.withAlpha(180), 1.2f);

                    std::string prefix = inputPrompt_.empty() ? ">> " : (inputPrompt_ + " ");
                    std::string fullLine = prefix + stdinInputBuffer_;
                    int textX = inBox.x + 8;
                    int textY = inBox.y + (inputBarH - monoSmallH) / 2;
                    ui.drawText(textX, textY, prefix, UIFontRole::MonoSmall, theme.text.accent);
                    int prefW = ui.measureText(prefix, UIFontRole::MonoSmall).first;
                    if (!stdinInputBuffer_.empty())
                        ui.drawText(textX + prefW, textY, stdinInputBuffer_, UIFontRole::MonoSmall,
                                    theme.text.primary, std::max(20, inBox.w - 16 - prefW));

                    if (((nowMs - caretResetMs_) / 530) % 2 == 0)
                    {
                        std::string beforeCaret = stdinInputBuffer_.substr(
                            0, std::min(stdinInputBuffer_.size(), static_cast<size_t>(std::max(0, stdinCursor_))));
                        int caretX = textX + prefW + ui.measureText(beforeCaret, UIFontRole::MonoSmall).first;
                        caretX = std::min(caretX, inBox.x + inBox.w - 6);
                        ui.fillRect({caretX, textY, 2, monoSmallH}, theme.text.accent);
                    }
                }
            }

            curY += cardH + 14;

            // Hover between-cell insert buttons
            PixelRect betweenRect{cardX, curY - 12, maxCardW, 12};
            if (hoverX >= 0 && hoverY >= 0 && betweenRect.contains(hoverX, hoverY))
            {
                int midX = cardX + maxCardW / 2;
                ButtonSpec insCode;
                insCode.id = kCellBtnBase + ci * 10 + kCellActionInsertCodeBelow;
                insCode.label = "+ Code";
                insCode.variant = ButtonVariant::Secondary;
                insCode.size = ButtonSize::Compact;
                insCode.radius = 4.0f;
                int cw = UIButton::measureWidth(ui, insCode);

                ButtonSpec insMd = insCode;
                insMd.id = kCellBtnBase + ci * 10 + kCellActionInsertMdBelow;
                insMd.label = "+ Markdown";
                int mw = UIButton::measureWidth(ui, insMd);

                UIButton::drawAndRegister(ui, {midX - cw - 3, curY - 16, cw, 20}, insCode, theme, hoverX, hoverY, buttonHits_);
                UIButton::drawAndRegister(ui, {midX + 3, curY - 16, mw, 20}, insMd, theme, hoverX, hoverY, buttonHits_);
            }
        }

        int totalContentH = (curY - contentStartY) + 32;
        maxScrollY_ = std::max(0, totalContentH - contentArea.h);
        scrollY_ = std::clamp(scrollY_, 0, maxScrollY_);

        if (maxScrollY_ > 0)
        {
            float visRatio = static_cast<float>(contentArea.h) / static_cast<float>(std::max(1, totalContentH));
            float scrRatio = static_cast<float>(scrollY_) / static_cast<float>(maxScrollY_);
            ui.drawScrollbar({contentArea.x + contentArea.w - 9, contentArea.y + 2, 8, contentArea.h - 4},
                             visRatio, scrRatio, theme, false);
        }

        ui.popClip();
        ui.popClip();
    }

    void NotebookView::handleButtonAction(int btnId)
    {
        if (btnId == kBtnRunAll)
            runAllCells();
        else if (btnId == kBtnAddCode)
            insertCell(activeCell_ >= 0 ? activeCell_ + 1 : static_cast<int>(doc_.cells.size()), CellType::Code);
        else if (btnId == kBtnAddMd)
            insertCell(activeCell_ >= 0 ? activeCell_ + 1 : static_cast<int>(doc_.cells.size()), CellType::Markdown);
        else if (btnId == kBtnStop)
            stopExecution();
        else if (btnId == kBtnRestart)
            restartKernel();
        else if (btnId == kBtnClear)
            clearAllOutputs();
        else if (btnId == kBtnSave)
            save();
        else if (btnId >= kCellBtnBase)
        {
            int rel = btnId - kCellBtnBase;
            int ci = rel / 10;
            int action = rel % 10;
            if (ci >= 0 && ci < static_cast<int>(doc_.cells.size()))
            {
                if (action == kCellActionRun)
                {
                    if (doc_.cells[ci].running)
                        stopExecution();
                    else
                        runCell(ci);
                }
                else if (action == kCellActionUp)
                    moveCell(ci, -1);
                else if (action == kCellActionDown)
                    moveCell(ci, 1);
                else if (action == kCellActionEditMd)
                {
                    if (doc_.cells[ci].editingMarkdown)
                        syncCellSourceFromEditor(ci);
                    doc_.cells[ci].editingMarkdown = !doc_.cells[ci].editingMarkdown;
                    activeCell_ = ci;
                    caretResetMs_ = SDL_GetTicks();
                }
                else if (action == kCellActionDelete)
                    deleteCell(ci);
                else if (action == kCellActionInsertCodeBelow)
                    insertCell(ci + 1, CellType::Code);
                else if (action == kCellActionInsertMdBelow)
                    insertCell(ci + 1, CellType::Markdown);
            }
        }
    }

    BufferPos NotebookView::positionFromMouse(int idx, int absX, int absY) const
    {
        if (idx < 0 || idx >= static_cast<int>(editors_.size()))
            return {0, 0};
        const auto &ed = editors_[idx];
        const PixelRect &br = ed.codeRect;
        if (br.empty())
            return ed.cursor;
        int relY = absY - (br.y + 4);
        int row = std::clamp(relY / std::max(1, ed.codeLineH), 0, std::max(0, ed.buffer.lineCount() - 1));
        int lineLen = static_cast<int>(ed.buffer.getLine(row).size());
        int relX = std::max(0, absX - (br.x + 34));
        // Round to nearest character boundary using the real glyph advance
        int col = std::clamp((relX * 16 + ed.codeAdvance16 / 2) / std::max(1, ed.codeAdvance16), 0, lineLen);
        return {row, col};
    }

    std::pair<BufferPos, BufferPos> NotebookView::normalizedSelection(int idx) const
    {
        if (idx < 0 || idx >= static_cast<int>(editors_.size()))
            return {{0, 0}, {0, 0}};
        const auto &ed = editors_[idx];
        BufferPos a = ed.selAnchor;
        BufferPos b = ed.cursor;
        if (b.row < a.row || (b.row == a.row && b.col < a.col))
            std::swap(a, b);
        return {a, b};
    }

    std::string NotebookView::selectedText(int idx) const
    {
        if (idx < 0 || idx >= static_cast<int>(editors_.size()) || !editors_[idx].hasSelection)
            return "";
        const auto &buf = editors_[idx].buffer;
        auto [start, end] = normalizedSelection(idx);
        if (start.row == end.row)
        {
            std::string line = buf.getLine(start.row);
            int c0 = std::clamp(start.col, 0, static_cast<int>(line.size()));
            int c1 = std::clamp(end.col, c0, static_cast<int>(line.size()));
            return line.substr(c0, c1 - c0);
        }
        std::string out;
        for (int r = start.row; r <= end.row && r < buf.lineCount(); ++r)
        {
            std::string line = buf.getLine(r);
            if (r == start.row)
                out += line.substr(std::clamp(start.col, 0, static_cast<int>(line.size())));
            else if (r == end.row)
                out += line.substr(0, std::clamp(end.col, 0, static_cast<int>(line.size())));
            else
                out += line;
            if (r < end.row)
                out.push_back('\n');
        }
        return out;
    }

    void NotebookView::deleteSelection(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(editors_.size()) || !editors_[idx].hasSelection)
            return;
        auto &ed = editors_[idx];
        auto [start, end] = normalizedSelection(idx);
        ed.buffer.deleteRange(start, end);
        ed.cursor = start;
        ed.hasSelection = false;
        clampCursor(idx);
        syncCellSourceFromEditor(idx);
    }

    void NotebookView::parseErrorsIntoMap(const std::string &errText, std::unordered_map<int, std::string> &out) const
    {
        std::istringstream iss(errText);
        std::string line;
        while (std::getline(iss, line))
        {
            if (line.empty())
                continue;
            int lineNum = -1;
            size_t pos = line.find("Line ");
            if (pos == std::string::npos)
                pos = line.find("line ");
            if (pos != std::string::npos)
            {
                size_t p = pos + 5;
                std::string digits;
                while (p < line.size() && std::isdigit(static_cast<unsigned char>(line[p])))
                    digits.push_back(line[p++]);
                if (!digits.empty())
                {
                    try
                    {
                        lineNum = std::stoi(digits) - 1;
                    }
                    catch (...)
                    {
                    }
                }
            }
            if (lineNum < 0)
            {
                size_t c1 = line.find(':');
                if (c1 != std::string::npos)
                {
                    size_t c2 = line.find(':', c1 + 1);
                    if (c2 != std::string::npos)
                    {
                        std::string numStr = line.substr(c1 + 1, c2 - c1 - 1);
                        try
                        {
                            lineNum = std::stoi(numStr) - 1;
                        }
                        catch (...)
                        {
                        }
                    }
                }
            }
            if (lineNum >= 0 && out.find(lineNum) == out.end())
                out[lineNum] = line;
        }
    }

    void NotebookView::pollCellLint()
    {
        if (lintInFlight_ && lintFuture_.valid())
        {
            if (lintFuture_.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready)
            {
                CellLintResult res = lintFuture_.get();
                lintInFlight_ = false;
                for (size_t i = 0; i < doc_.cells.size() && i < editors_.size(); ++i)
                {
                    if (doc_.cells[i].id == res.cellId && doc_.cells[i].source == res.source)
                    {
                        editors_[i].lintErrors = std::move(res.errors);
                        editors_[i].lintDirty = false;
                        break;
                    }
                }
            }
            return;
        }

        if (activeCell_ < 0 || activeCell_ >= static_cast<int>(doc_.cells.size()) || activeCell_ >= static_cast<int>(editors_.size()))
            return;
        auto &cell = doc_.cells[activeCell_];
        auto &ed = editors_[activeCell_];
        if (cell.type != CellType::Code || !ed.lintDirty)
            return;

        uint64_t now = SDL_GetTicks();
        if (now - ed.lastEditMs < 450)
            return;

        ed.lintDirty = false;
        std::string cellId = cell.id;
        std::string src = cell.source;
        if (src.empty())
        {
            ed.lintErrors.clear();
            return;
        }

        lintInFlight_ = true;
        lintFuture_ = std::async(std::launch::async, [cellId, src]() -> CellLintResult
        {
            CellLintResult res;
            res.cellId = cellId;
            res.source = src;
#ifndef _WIN32
            std::string tmpPath = "/tmp/xell_nb_lint_" + cellId + ".xel";
            {
                std::ofstream f(tmpPath, std::ios::trunc);
                f << src;
            }
            std::string cmd = "xell --check-symbols \"" + tmpPath + "\" 2>&1 >/dev/null";
            // Check relative build binary if PATH xell isn't available
            if (std::filesystem::exists("./build/xell"))
                cmd = "./build/xell --check-symbols \"" + tmpPath + "\" 2>&1 >/dev/null";
            else if (std::filesystem::exists("../build/xell"))
                cmd = "../build/xell --check-symbols \"" + tmpPath + "\" 2>&1 >/dev/null";

            FILE *pipe = ::popen(cmd.c_str(), "r");
            std::string outText;
            if (pipe)
            {
                char buf[512];
                while (std::fgets(buf, sizeof(buf), pipe))
                    outText += buf;
                ::pclose(pipe);
            }
            std::error_code ec;
            std::filesystem::remove(tmpPath, ec);

            std::istringstream iss(outText);
            std::string line;
            while (std::getline(iss, line))
            {
                if (line.empty())
                    continue;
                int lineNum = -1;
                size_t pos = line.find("Line ");
                if (pos == std::string::npos)
                    pos = line.find("line ");
                if (pos != std::string::npos)
                {
                    size_t p = pos + 5;
                    std::string digits;
                    while (p < line.size() && std::isdigit(static_cast<unsigned char>(line[p])))
                        digits.push_back(line[p++]);
                    if (!digits.empty())
                    {
                        try { lineNum = std::stoi(digits) - 1; } catch (...) {}
                    }
                }
                if (lineNum < 0)
                {
                    size_t c1 = line.find(':');
                    if (c1 != std::string::npos)
                    {
                        size_t c2 = line.find(':', c1 + 1);
                        if (c2 != std::string::npos)
                        {
                            try { lineNum = std::stoi(line.substr(c1 + 1, c2 - c1 - 1)) - 1; } catch (...) {}
                        }
                    }
                }
                if (lineNum >= 0 && res.errors.find(lineNum) == res.errors.end())
                    res.errors[lineNum] = line;
            }
#endif
            return res;
        });
    }

    bool NotebookView::handleMouseDown(int absX, int absY, int button, int clicks)
    {
        if (button != SDL_BUTTON_LEFT || !lastBodyRect_.contains(absX, absY))
            return false;

        int btnId = UIButtonRegistry::hitTest(buttonHits_, absX, absY);
        if (btnId >= 0)
        {
            handleButtonAction(btnId);
            return true;
        }

        for (const auto &hit : mdCopyHits_)
        {
            if (hit.rect.contains(absX, absY))
            {
                SDL_SetClipboardText(hit.code.c_str());
                mdCopiedBlockIdx_ = hit.blockIndex;
                mdCopiedUntilMs_ = SDL_GetTicks() + 1400;
                return true;
            }
        }

        if (toolbarRect_.contains(absX, absY))
            return true;

        const bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        for (size_t i = 0; i < cellHits_.size(); ++i)
        {
            int ci = cellHits_[i].cellIndex;
            if (ci < 0 || ci >= static_cast<int>(doc_.cells.size()))
                continue;
            if (cellHits_[i].cardRect.contains(absX, absY))
            {
                activeCell_ = ci;
                caretResetMs_ = SDL_GetTicks();
                if (!cellHits_[i].isCode && !cellHits_[i].isEditing && clicks >= 2)
                {
                    doc_.cells[ci].editingMarkdown = true;
                }
                else if (cellHits_[i].isEditing && cellHits_[i].bodyRect.contains(absX, absY))
                {
                    auto &ed = editors_[ci];
                    BufferPos pos = positionFromMouse(ci, absX, absY);
                    if (clicks >= 2)
                    {
                        std::string line = ed.buffer.getLine(pos.row);
                        int l = pos.col, r = pos.col;
                        auto isWord = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
                        while (l > 0 && isWord(line[l - 1])) --l;
                        while (r < static_cast<int>(line.size()) && isWord(line[r])) ++r;
                        ed.selAnchor = {pos.row, l};
                        ed.cursor = {pos.row, r};
                        ed.hasSelection = (r > l);
                        ed.draggingSelection = false;
                    }
                    else
                    {
                        if (!shift)
                        {
                            ed.selAnchor = pos;
                            ed.hasSelection = false;
                        }
                        else
                        {
                            if (!ed.hasSelection)
                                ed.selAnchor = ed.cursor;
                            ed.hasSelection = (pos != ed.selAnchor);
                        }
                        ed.cursor = pos;
                        ed.draggingSelection = true;
                    }
                }
                return true;
            }
        }
        return true;
    }

    bool NotebookView::handleMouseMove(int absX, int absY)
    {
        if (activeCell_ < 0 || activeCell_ >= static_cast<int>(editors_.size()))
            return false;
        auto &ed = editors_[activeCell_];
        if (!ed.draggingSelection)
            return false;
        ed.cursor = positionFromMouse(activeCell_, absX, absY);
        ed.hasSelection = (ed.cursor != ed.selAnchor);
        return true;
    }

    bool NotebookView::handleMouseUp(int button)
    {
        if (button != SDL_BUTTON_LEFT)
            return false;
        bool wasDragging = false;
        for (auto &ed : editors_)
        {
            if (ed.draggingSelection)
            {
                ed.draggingSelection = false;
                wasDragging = true;
            }
        }
        return wasDragging;
    }

    bool NotebookView::handleMouseWheel(int deltaY)
    {
        scrollY_ = std::clamp(scrollY_ - deltaY * 40, 0, maxScrollY_);
        return true;
    }

    void NotebookView::clampCursor(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(editors_.size()))
            return;
        auto &ed = editors_[idx];
        ed.cursor.row = std::clamp(ed.cursor.row, 0, std::max(0, ed.buffer.lineCount() - 1));
        int len = static_cast<int>(ed.buffer.getLine(ed.cursor.row).size());
        ed.cursor.col = std::clamp(ed.cursor.col, 0, len);
    }

    bool NotebookView::handleKeyDown(SDL_Keycode key, SDL_Keymod mod)
    {
        const bool ctrl = (mod & SDL_KMOD_CTRL) != 0;
        const bool shift = (mod & SDL_KMOD_SHIFT) != 0;

        if (waitingForInput_)
        {
            if (ctrl && key == SDLK_C)
            {
                stopExecution();
                return true;
            }
            if (ctrl && key == SDLK_V)
            {
                if (char *clip = SDL_GetClipboardText())
                {
                    std::string txt(clip);
                    SDL_free(clip);
                    for (char &ch : txt)
                        if (ch == '\r' || ch == '\n')
                            ch = ' ';
                    stdinInputBuffer_.insert(static_cast<size_t>(stdinCursor_), txt);
                    stdinCursor_ += static_cast<int>(txt.size());
                    caretResetMs_ = SDL_GetTicks();
                }
                return true;
            }
            if (key == SDLK_RETURN || key == SDLK_KP_ENTER)
            {
                std::string sent = stdinInputBuffer_;
                for (auto &c : doc_.cells)
                {
                    if (c.id == waitingCellId_)
                    {
                        std::string echo = (inputPrompt_.empty() ? "> " : inputPrompt_ + " ") + sent;
                        c.outputs.push_back({"stdout", echo});
                        break;
                    }
                }
                waitingForInput_ = false;
                waitingCellId_.clear();
                inputPrompt_.clear();
                stdinInputBuffer_.clear();
                stdinCursor_ = 0;
                kernel_.sendInputReply(sent);
                return true;
            }
            if (key == SDLK_BACKSPACE)
            {
                if (stdinCursor_ > 0 && !stdinInputBuffer_.empty())
                {
                    stdinInputBuffer_.erase(static_cast<size_t>(stdinCursor_ - 1), 1);
                    --stdinCursor_;
                    caretResetMs_ = SDL_GetTicks();
                }
                return true;
            }
            if (key == SDLK_DELETE)
            {
                if (stdinCursor_ < static_cast<int>(stdinInputBuffer_.size()))
                {
                    stdinInputBuffer_.erase(static_cast<size_t>(stdinCursor_), 1);
                    caretResetMs_ = SDL_GetTicks();
                }
                return true;
            }
            if (key == SDLK_LEFT)
            {
                if (stdinCursor_ > 0)
                    --stdinCursor_;
                caretResetMs_ = SDL_GetTicks();
                return true;
            }
            if (key == SDLK_RIGHT)
            {
                if (stdinCursor_ < static_cast<int>(stdinInputBuffer_.size()))
                    ++stdinCursor_;
                caretResetMs_ = SDL_GetTicks();
                return true;
            }
            if (key == SDLK_HOME)
            {
                stdinCursor_ = 0;
                caretResetMs_ = SDL_GetTicks();
                return true;
            }
            if (key == SDLK_END)
            {
                stdinCursor_ = static_cast<int>(stdinInputBuffer_.size());
                caretResetMs_ = SDL_GetTicks();
                return true;
            }
            return true;
        }

        if (ctrl && key == SDLK_S)
        {
            save();
            return true;
        }

        if (activeCell_ < 0 || activeCell_ >= static_cast<int>(doc_.cells.size()))
            return false;

        auto &cell = doc_.cells[activeCell_];
        auto &ed = editors_[activeCell_];

        if ((shift || ctrl) && (key == SDLK_RETURN || key == SDLK_KP_ENTER))
        {
            runCell(activeCell_);
            if (shift)
            {
                if (activeCell_ + 1 < static_cast<int>(doc_.cells.size()))
                    activeCell_++;
                else
                    insertCell(activeCell_ + 1, CellType::Code);
            }
            return true;
        }

        const bool isEditing = (cell.type == CellType::Code || cell.editingMarkdown);
        if (!isEditing)
        {
            if (key == SDLK_UP && activeCell_ > 0)
            {
                activeCell_--;
                return true;
            }
            if (key == SDLK_DOWN && activeCell_ + 1 < static_cast<int>(doc_.cells.size()))
            {
                activeCell_++;
                return true;
            }
            if (key == SDLK_RETURN || key == SDLK_KP_ENTER)
            {
                cell.editingMarkdown = true;
                return true;
            }
            return false;
        }

        caretResetMs_ = SDL_GetTicks();

        if (ctrl && key == SDLK_A)
        {
            int lastRow = std::max(0, ed.buffer.lineCount() - 1);
            int lastCol = static_cast<int>(ed.buffer.getLine(lastRow).size());
            ed.selAnchor = {0, 0};
            ed.cursor = {lastRow, lastCol};
            ed.hasSelection = (lastRow > 0 || lastCol > 0);
            return true;
        }

        if (ctrl && key == SDLK_V)
        {
            if (ed.hasSelection)
                deleteSelection(activeCell_);
            char *clip = SDL_GetClipboardText();
            if (clip && *clip)
            {
                std::string text(clip);
                ed.buffer.insertText(ed.cursor, text);
                for (char ch : text)
                {
                    if (ch == '\n')
                    {
                        ed.cursor.row++;
                        ed.cursor.col = 0;
                    }
                    else
                        ed.cursor.col++;
                }
                syncCellSourceFromEditor(activeCell_);
            }
            if (clip)
                SDL_free(clip);
            return true;
        }

        if (ctrl && key == SDLK_C)
        {
            syncCellSourceFromEditor(activeCell_);
            std::string txt = ed.hasSelection ? selectedText(activeCell_) : cell.source;
            SDL_SetClipboardText(txt.c_str());
            return true;
        }

        if (ctrl && key == SDLK_X)
        {
            syncCellSourceFromEditor(activeCell_);
            if (ed.hasSelection)
            {
                SDL_SetClipboardText(selectedText(activeCell_).c_str());
                deleteSelection(activeCell_);
            }
            else
            {
                SDL_SetClipboardText(cell.source.c_str());
            }
            return true;
        }

        auto prepMove = [&]()
        {
            if (shift)
            {
                if (!ed.hasSelection)
                    ed.selAnchor = ed.cursor;
            }
            else
            {
                ed.hasSelection = false;
            }
        };
        auto finishMove = [&]()
        {
            if (shift)
                ed.hasSelection = (ed.cursor != ed.selAnchor);
        };

        switch (key)
        {
        case SDLK_LEFT:
            prepMove();
            if (ctrl)
            {
                ed.cursor = ed.buffer.wordStart(ed.cursor);
            }
            else if (ed.cursor.col > 0)
                ed.cursor.col--;
            else if (ed.cursor.row > 0)
            {
                ed.cursor.row--;
                ed.cursor.col = static_cast<int>(ed.buffer.getLine(ed.cursor.row).size());
            }
            finishMove();
            return true;
        case SDLK_RIGHT:
        {
            prepMove();
            if (ctrl)
            {
                ed.cursor = ed.buffer.wordEnd(ed.cursor);
            }
            else
            {
                int len = static_cast<int>(ed.buffer.getLine(ed.cursor.row).size());
                if (ed.cursor.col < len)
                    ed.cursor.col++;
                else if (ed.cursor.row + 1 < ed.buffer.lineCount())
                {
                    ed.cursor.row++;
                    ed.cursor.col = 0;
                }
            }
            finishMove();
            return true;
        }
        case SDLK_UP:
            if (ed.cursor.row > 0)
            {
                prepMove();
                ed.cursor.row--;
                clampCursor(activeCell_);
                finishMove();
            }
            else if (!shift && activeCell_ > 0)
            {
                ed.hasSelection = false;
                activeCell_--;
            }
            return true;
        case SDLK_DOWN:
            if (ed.cursor.row + 1 < ed.buffer.lineCount())
            {
                prepMove();
                ed.cursor.row++;
                clampCursor(activeCell_);
                finishMove();
            }
            else if (!shift && activeCell_ + 1 < static_cast<int>(doc_.cells.size()))
            {
                ed.hasSelection = false;
                activeCell_++;
            }
            return true;
        case SDLK_HOME:
            prepMove();
            ed.cursor.col = 0;
            finishMove();
            return true;
        case SDLK_END:
            prepMove();
            ed.cursor.col = static_cast<int>(ed.buffer.getLine(ed.cursor.row).size());
            finishMove();
            return true;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        {
            if (ed.hasSelection)
                deleteSelection(activeCell_);
            int indent = ed.buffer.getIndentLevel(ed.cursor.row);
            if (ed.buffer.lineEndsWithColon(ed.cursor.row))
                indent += 4;
            ed.buffer.insertNewline(ed.cursor);
            ed.cursor.row++;
            ed.cursor.col = 0;
            if (indent > 0)
            {
                std::string pad(indent, ' ');
                ed.buffer.insertText(ed.cursor, pad);
                ed.cursor.col = indent;
            }
            syncCellSourceFromEditor(activeCell_);
            return true;
        }
        case SDLK_TAB:
            if (ed.hasSelection)
                deleteSelection(activeCell_);
            ed.buffer.insertText(ed.cursor, "    ");
            ed.cursor.col += 4;
            syncCellSourceFromEditor(activeCell_);
            return true;
        case SDLK_BACKSPACE:
            if (ed.hasSelection)
            {
                deleteSelection(activeCell_);
                return true;
            }
            if (ed.cursor.col > 0)
            {
                ed.buffer.deleteCharBefore(ed.cursor);
                ed.cursor.col--;
                syncCellSourceFromEditor(activeCell_);
            }
            else if (ed.cursor.row > 0)
            {
                int prevLen = static_cast<int>(ed.buffer.getLine(ed.cursor.row - 1).size());
                ed.buffer.deleteCharBefore(ed.cursor);
                ed.cursor.row--;
                ed.cursor.col = prevLen;
                syncCellSourceFromEditor(activeCell_);
            }
            return true;
        case SDLK_DELETE:
            if (ed.hasSelection)
            {
                deleteSelection(activeCell_);
                return true;
            }
            ed.buffer.deleteCharAt(ed.cursor);
            syncCellSourceFromEditor(activeCell_);
            return true;
        default:
            return false;
        }
    }

    bool NotebookView::handleTextInput(const char *utf8)
    {
        if (!utf8 || !*utf8)
            return false;
        if (waitingForInput_)
        {
            std::string txt(utf8);
            stdinInputBuffer_.insert(static_cast<size_t>(stdinCursor_), txt);
            stdinCursor_ += static_cast<int>(txt.size());
            caretResetMs_ = SDL_GetTicks();
            return true;
        }
        if (activeCell_ < 0 || activeCell_ >= static_cast<int>(doc_.cells.size()))
            return false;
        auto &cell = doc_.cells[activeCell_];
        if (cell.type == CellType::Markdown && !cell.editingMarkdown)
            return false;

        auto &ed = editors_[activeCell_];
        if (ed.hasSelection)
            deleteSelection(activeCell_);
        std::string txt(utf8);
        ed.buffer.insertText(ed.cursor, txt);
        ed.cursor.col += static_cast<int>(txt.size());
        caretResetMs_ = SDL_GetTicks();
        syncCellSourceFromEditor(activeCell_);
        return true;
    }

    NotebookView::DesiredCursor NotebookView::desiredCursor(int absX, int absY) const
    {
        if (UIButtonRegistry::isHoveringEnabled(buttonHits_, absX, absY))
            return DesiredCursor::Hand;
        for (const auto &hit : mdCopyHits_)
        {
            if (hit.rect.contains(absX, absY))
                return DesiredCursor::Hand;
        }
        for (const auto &ch : cellHits_)
        {
            if (ch.isEditing && ch.bodyRect.contains(absX, absY))
                return DesiredCursor::IBeam;
        }
        return DesiredCursor::Arrow;
    }
} // namespace xterm
