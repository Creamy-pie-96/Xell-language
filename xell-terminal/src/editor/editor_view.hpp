#pragma once

// =============================================================================
// editor_view.hpp — Editor viewport for the Xell Terminal IDE
// =============================================================================
// Maps a TextBuffer to a rectangular region of the screen. Handles:
//   - Scroll offset (vertical + horizontal)
//   - Cursor position & rendering
//   - Text selection
//   - Line numbers & gutter
//   - Syntax highlighting integration
//   - Visible range tracking
//
// Does NOT own the TextBuffer — takes a reference.
// Does NOT own the ScreenBuffer — writes cells into a provided region.
// =============================================================================

#include <string>
#include <vector>
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include "text_buffer.hpp"
#include "../terminal/types.hpp"
#include "../ui/git_diff_engine.hpp"
#include "../highlight/highlighter.hpp"
#include "../lang/treesitter_engine.hpp"
#include "../theme/theme_loader.hpp"

namespace xterm
{

    // ─── Selection state ─────────────────────────────────────────────────────

    struct Selection
    {
        BufferPos anchor; // where selection started
        BufferPos cursor; // where selection ends (cursor position)
        bool active = false;

        BufferPos start() const { return anchor < cursor ? anchor : cursor; }
        BufferPos end() const { return anchor < cursor ? cursor : anchor; }

        bool contains(BufferPos pos) const
        {
            if (!active)
                return false;
            BufferPos s = start(), e = end();
            if (pos.row < s.row || pos.row > e.row)
                return false;
            if (pos.row == s.row && pos.col < s.col)
                return false;
            if (pos.row == e.row && pos.col >= e.col)
                return false;
            return true;
        }
    };

    // ─── Rect: a screen region ───────────────────────────────────────────────

    struct Rect
    {
        int x, y, w, h; // in cell coordinates
    };

    // ─── Editor View ─────────────────────────────────────────────────────────

    class EditorView
    {
    public:
        EditorView(TextBuffer &buffer, const ThemeData &theme)
            : buffer_(buffer), theme_(theme), highlighter_(theme)
        {
            loadThemeColors();
            initCache();
            applyUITheme(ThemeRegistry::instance().active());
        }

        ~EditorView()
        {
            if (changeListenerId_ != -1)
            {
                buffer_.removeChangeListener(changeListenerId_);
            }
            if (editDeltaListenerId_ != -1)
            {
                buffer_.removeEditDeltaListener(editDeltaListenerId_);
            }
        }

        EditorView(const EditorView &) = delete;
        EditorView &operator=(const EditorView &) = delete;

        // ── Layout: set the screen region this editor occupies ───────────

        void setRect(Rect rect)
        {
            rect_ = rect;
            recalcLayout();
        }

        Rect getRect() const { return rect_; }

        void setDiffMarkers(std::unordered_map<int, DiffLineStatus> markers)
        {
            diffMarkers_ = std::move(markers);
        }
        void clearDiffMarkers() { diffMarkers_.clear(); }
        const std::unordered_map<int, DiffLineStatus> &diffMarkers() const { return diffMarkers_; }
        void setReadOnly(bool ro) { readOnly_ = ro; }
        bool isReadOnly() const { return readOnly_; }
        void setScrollTopLine(int line)
        {
            int maxTop = maxScrollTop();
            scrollTopLine_ = std::clamp(line, 0, maxTop);
            smoothScrollY_ = targetScrollY_ = static_cast<float>(scrollTopLine_);
        }

        void applyUITheme(const UITheme &t)
        {
            bgColor_ = t.surfaces.editorBg.withAlpha(255);
            fgColor_ = t.text.primary;
            gutterBg_ = t.editor.gutterBg.withAlpha(255);
            gutterFg_ = t.editor.gutterText;
            gutterActiveFg_ = t.editor.gutterActiveText;
            lineHighlightBg_ = Color::lerp(t.surfaces.editorBg.withAlpha(255), Color::white(), 0.04f);
            selectionBg_ = Color::lerp(t.surfaces.editorBg.withAlpha(255), t.text.accent, 0.25f);
            cursorColor_ = t.editor.cursor;
            syntaxColors_ = t.syntax;
            highlighter_.applySyntaxOverrides(t.syntax);
            for (auto &entry : lineCache_)
                entry.valid = false;
        }

        void attachTreeSitter(const TsLanguageHandle *lang)
        {
            if (!lang)
            {
                detachTreeSitter();
                return;
            }
            if (!tsDoc_)
                tsDoc_ = std::make_unique<TsDocument>();
            if (!tsDoc_->attach(lang, buffer_.snapshot()))
            {
                tsDoc_.reset();
                return;
            }
            if (editDeltaListenerId_ == -1)
            {
                editDeltaListenerId_ = buffer_.addEditDeltaListener(
                    [this](const BufferEditDelta &d)
                    {
                        if (!tsDoc_ || !tsDoc_->isAttached())
                            return;
                        if (d.isFullReload)
                        {
                            tsDoc_->reparseFull(buffer_.snapshot());
                        }
                        else
                        {
                            tsDoc_->applyEdit(
                                d.startByte, d.oldEndByte, d.newEndByte,
                                {static_cast<uint32_t>(d.startRow), static_cast<uint32_t>(d.startCol)},
                                {static_cast<uint32_t>(d.oldEndRow), static_cast<uint32_t>(d.oldEndCol)},
                                {static_cast<uint32_t>(d.newEndRow), static_cast<uint32_t>(d.newEndCol)},
                                buffer_.snapshot());
                        }
                        for (auto &entry : lineCache_)
                            entry.valid = false;
                    });
            }
            for (auto &entry : lineCache_)
                entry.valid = false;
        }

        void detachTreeSitter()
        {
            if (tsDoc_)
            {
                tsDoc_->detach();
                tsDoc_.reset();
            }
            for (auto &entry : lineCache_)
                entry.valid = false;
        }

        const TsDocument *treeSitterDoc() const { return tsDoc_.get(); }

        const std::vector<ColoredSpan> &lineSyntaxSpans(int bufferRow) const
        {
            return getLineSpans(bufferRow);
        }

        // ── Cursor ──────────────────────────────────────────────────────

        BufferPos cursor() const { return cursor_; }

        void setCursor(BufferPos pos)
        {
            clampCursor(pos);
            cursor_ = pos;
            selection_.cursor = pos;
            ensureCursorVisible();
        }

        void moveCursorUp(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            if (cursor_.row > 0)
            {
                int targetCol = utf8ByteToCol(buffer_.getLine(cursor_.row), cursor_.col);
                cursor_.row--;
                cursor_.col = utf8ColToByte(buffer_.getLine(cursor_.row), targetCol);
            }
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorDown(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            if (cursor_.row < buffer_.lineCount() - 1)
            {
                int targetCol = utf8ByteToCol(buffer_.getLine(cursor_.row), cursor_.col);
                cursor_.row++;
                cursor_.col = utf8ColToByte(buffer_.getLine(cursor_.row), targetCol);
            }
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorLeft(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            if (cursor_.col > 0)
            {
                cursor_.col = utf8PrevChar(buffer_.getLine(cursor_.row), cursor_.col);
            }
            else if (cursor_.row > 0)
            {
                cursor_.row--;
                cursor_.col = buffer_.lineLength(cursor_.row);
            }
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorRight(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            if (cursor_.col < buffer_.lineLength(cursor_.row))
            {
                cursor_.col = utf8NextChar(buffer_.getLine(cursor_.row), cursor_.col);
            }
            else if (cursor_.row < buffer_.lineCount() - 1)
            {
                cursor_.row++;
                cursor_.col = 0;
            }
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorWordLeft(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            cursor_ = buffer_.wordStart(cursor_);
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorWordRight(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            cursor_ = buffer_.wordEnd(cursor_);
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorHome(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();

            // Smart home: first non-whitespace, then column 0
            const auto &line = buffer_.getLine(cursor_.row);
            int firstNonWs = 0;
            while (firstNonWs < (int)line.size() && (line[firstNonWs] == ' ' || line[firstNonWs] == '\t'))
                firstNonWs++;

            if (cursor_.col == firstNonWs)
                cursor_.col = 0;
            else
                cursor_.col = firstNonWs;

            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorEnd(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            cursor_.col = buffer_.lineLength(cursor_.row);
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorToStart(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            cursor_ = {0, 0};
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void moveCursorToEnd(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            cursor_.row = buffer_.lineCount() - 1;
            cursor_.col = buffer_.lineLength(cursor_.row);
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
            ensureCursorVisible();
        }

        void pageUp(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            int visibleLines = codeAreaHeight();
            cursor_.row = std::max(0, cursor_.row - visibleLines);
            cursor_.col = std::min(cursor_.col, buffer_.lineLength(cursor_.row));
            scrollTopLine_ = std::max(0, scrollTopLine_ - visibleLines);
            smoothScrollY_ = targetScrollY_ = static_cast<float>(scrollTopLine_);
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
        }

        void pageDown(bool select = false)
        {
            if (select && !selection_.active)
                startSelection();
            int visibleLines = codeAreaHeight();
            cursor_.row = std::min(buffer_.lineCount() - 1, cursor_.row + visibleLines);
            cursor_.col = std::min(cursor_.col, buffer_.lineLength(cursor_.row));
            scrollTopLine_ += visibleLines;
            clampScroll();
            smoothScrollY_ = targetScrollY_ = static_cast<float>(scrollTopLine_);
            if (select)
                selection_.cursor = cursor_;
            else
                selection_.active = false;
        }

        // ── Selection ───────────────────────────────────────────────────

        Selection &selection() { return selection_; }
        const Selection &selection() const { return selection_; }

        void selectAll()
        {
            selection_.active = true;
            selection_.anchor = {0, 0};
            cursor_.row = buffer_.lineCount() - 1;
            cursor_.col = buffer_.lineLength(cursor_.row);
            selection_.cursor = cursor_;
        }

        void clearSelection() { selection_.active = false; }

        std::string getSelectedText() const
        {
            if (!selection_.active)
                return "";
            return buffer_.extractText(selection_.start(), selection_.end());
        }

        void deleteSelected()
        {
            if (!selection_.active)
                return;
            auto s = selection_.start();
            buffer_.deleteRange(selection_.start(), selection_.end());
            cursor_ = s;
            selection_.active = false;
        }

        // ── Editing commands ────────────────────────────────────────────

        void insertChar(char ch)
        {
            if (selection_.active)
                deleteSelected();
            buffer_.insertChar(cursor_, ch);
            cursor_.col++;
            ensureCursorVisible();
        }

        void insertText(const std::string &text)
        {
            if (selection_.active)
                deleteSelected();
            buffer_.insertText(cursor_, text);
            // Advance cursor past inserted text
            for (char ch : text)
            {
                if (ch == '\n')
                {
                    cursor_.row++;
                    cursor_.col = 0;
                }
                else
                {
                    cursor_.col++;
                }
            }
            ensureCursorVisible();
        }

        void insertNewline()
        {
            if (selection_.active)
                deleteSelected();

            // Auto-indent: use Tree-sitter enclosingRange + delimiter heuristics when attached,
            // otherwise use Xell ':' / ';' block heuristics.
            int currentIndent = buffer_.getIndentLevel(cursor_.row);
            bool addIndent = false;
            bool dedentAfterTerminator = false;

            auto trim = [](const std::string &s) -> std::string
            {
                size_t start = s.find_first_not_of(" \t\r\n");
                if (start == std::string::npos)
                    return "";
                size_t end = s.find_last_not_of(" \t\r\n");
                return s.substr(start, end - start + 1);
            };
            std::string currentLine = buffer_.getLine(cursor_.row);
            std::string trimmed = trim(currentLine);

            if (tsDoc_ && tsDoc_->isAttached())
            {
                TSPoint encStart{}, encEnd{};
                bool hasEnc = tsDoc_->enclosingRange(
                    static_cast<uint32_t>(cursor_.row),
                    static_cast<uint32_t>(cursor_.col),
                    encStart, encEnd);
                if (!trimmed.empty())
                {
                    char lastCh = trimmed.back();
                    if (lastCh == '{' || lastCh == '(' || lastCh == '[' || lastCh == ':')
                        addIndent = true;
                    else if (trimmed == ";")
                        dedentAfterTerminator = true;
                    else if (hasEnc && encStart.row < static_cast<uint32_t>(cursor_.row) &&
                             (trimmed == "}" || trimmed == ")" || trimmed == "]"))
                        dedentAfterTerminator = true;
                }
            }
            else
            {
                addIndent = buffer_.lineEndsWithColon(cursor_.row);
                dedentAfterTerminator = (trimmed == ";");
            }

            buffer_.insertNewline(cursor_);
            cursor_.row++;
            cursor_.col = 0;

            // Insert indentation
            int indent = currentIndent + (addIndent ? buffer_.tabSize() : 0);
            if (dedentAfterTerminator)
                indent = std::max(0, currentIndent - buffer_.tabSize());
            if (indent > 0)
            {
                std::string indentStr = buffer_.makeIndent(indent);
                buffer_.insertText(cursor_, indentStr);
                cursor_.col = indent;
            }

            ensureCursorVisible();
        }

        void backspace()
        {
            if (selection_.active)
            {
                deleteSelected();
                return;
            }
            if (cursor_.col > 0)
            {
                int prevByte = utf8PrevChar(buffer_.getLine(cursor_.row), cursor_.col);
                buffer_.deleteRange({cursor_.row, prevByte}, cursor_);
                cursor_.col = prevByte;
            }
            else if (cursor_.row > 0)
            {
                BufferPos prevEnd = {cursor_.row - 1, buffer_.lineLength(cursor_.row - 1)};
                buffer_.deleteRange(prevEnd, cursor_);
                cursor_ = prevEnd;
            }
            ensureCursorVisible();
        }

        void deleteForward()
        {
            if (selection_.active)
            {
                deleteSelected();
                return;
            }
            int lineLen = buffer_.lineLength(cursor_.row);
            if (cursor_.col < lineLen)
            {
                int nextByte = utf8NextChar(buffer_.getLine(cursor_.row), cursor_.col);
                buffer_.deleteRange(cursor_, {cursor_.row, nextByte});
            }
            else if (cursor_.row + 1 < buffer_.lineCount())
            {
                buffer_.deleteRange(cursor_, {cursor_.row + 1, 0});
            }
            ensureCursorVisible();
        }

        void deleteLine()
        {
            buffer_.deleteLine(cursor_.row);
            if (cursor_.row >= buffer_.lineCount())
                cursor_.row = buffer_.lineCount() - 1;
            cursor_.col = std::min(cursor_.col, buffer_.lineLength(cursor_.row));
            ensureCursorVisible();
        }

        void duplicateLine()
        {
            const auto &line = buffer_.getLine(cursor_.row);
            BufferPos eol = {cursor_.row, buffer_.lineLength(cursor_.row)};
            buffer_.insertText(eol, "\n" + line);
            cursor_.row++;
            ensureCursorVisible();
        }

        void undo()
        {
            if (buffer_.canUndo())
            {
                cursor_ = buffer_.undo();
                selection_.active = false;
                ensureCursorVisible();
            }
        }

        void redo()
        {
            if (buffer_.canRedo())
            {
                cursor_ = buffer_.redo();
                selection_.active = false;
                ensureCursorVisible();
            }
        }

        void indent()
        {
            if (selection_.active)
            {
                // Indent all selected lines
                auto s = selection_.start();
                auto e = selection_.end();
                for (int r = s.row; r <= e.row; r++)
                {
                    buffer_.insertText({r, 0}, buffer_.makeIndent(buffer_.tabSize()));
                }
                selection_.anchor.col += buffer_.tabSize();
                selection_.cursor.col += buffer_.tabSize();
                cursor_.col += buffer_.tabSize();
            }
            else
            {
                std::string tab = buffer_.makeIndent(buffer_.tabSize());
                buffer_.insertText(cursor_, tab);
                cursor_.col += buffer_.tabSize();
            }
            ensureCursorVisible();
        }

        void outdent()
        {
            if (selection_.active)
            {
                auto s = selection_.start();
                auto e = selection_.end();
                int anchorRemoved = 0;
                int selCursorRemoved = 0;
                int cursorRemoved = 0;
                for (int r = s.row; r <= e.row; r++)
                {
                    const auto &line = buffer_.getLine(r);
                    int remove = 0;
                    for (int i = 0; i < buffer_.tabSize() && i < (int)line.size(); i++)
                    {
                        if (line[i] == ' ')
                            remove++;
                        else
                            break;
                    }
                    if (remove > 0)
                    {
                        buffer_.deleteRange({r, 0}, {r, remove});
                        if (r == selection_.anchor.row)
                            anchorRemoved = remove;
                        if (r == selection_.cursor.row)
                            selCursorRemoved = remove;
                        if (r == cursor_.row)
                            cursorRemoved = remove;
                    }
                }
                selection_.anchor.col = std::max(0, selection_.anchor.col - anchorRemoved);
                selection_.cursor.col = std::max(0, selection_.cursor.col - selCursorRemoved);
                cursor_.col = std::max(0, cursor_.col - cursorRemoved);
            }
            else
            {
                const auto &line = buffer_.getLine(cursor_.row);
                int remove = 0;
                for (int i = 0; i < buffer_.tabSize() && i < (int)line.size(); i++)
                {
                    if (line[i] == ' ')
                        remove++;
                    else
                        break;
                }
                if (remove > 0)
                {
                    buffer_.deleteRange({cursor_.row, 0}, {cursor_.row, remove});
                    cursor_.col = std::max(0, cursor_.col - remove);
                }
            }
            ensureCursorVisible();
        }

        // ── Scrolling ───────────────────────────────────────────────────

        int scrollTopLine() const { return scrollTopLine_; }

        void scrollTo(int line)
        {
            scrollTopLine_ = line;
            clampScroll();
            smoothScrollY_ = targetScrollY_ = static_cast<float>(scrollTopLine_);
        }

        void scrollBy(int delta)
        {
            scrollTopLine_ += delta;
            clampScroll();
            smoothScrollY_ = targetScrollY_ = static_cast<float>(scrollTopLine_);
        }

        void scrollBySmooth(float deltaY)
        {
            float maxTop = static_cast<float>(maxScrollTop());
            targetScrollY_ = std::clamp(targetScrollY_ + deltaY, 0.0f, maxTop);
        }

        bool setScrollbarVisibility(bool showV, bool showH)
        {
            bool changed = (vScrollVisible_ != showV || hScrollVisible_ != showH);
            vScrollVisible_ = showV;
            hScrollVisible_ = showH;
            return changed;
        }

        // ── Rendering to a cell grid ────────────────────────────────────

        // Render the editor view into a 2D grid of cells.
        // The grid should be rect_.w × rect_.h cells.
        // Returns the cells to be written to the screen buffer.
        struct RenderOutput
        {
            std::vector<std::vector<Cell>> cells; // [row][col]
            int cursorScreenRow = -1;
            int cursorScreenCol = -1;
        };

        void renderInto(std::vector<std::vector<Cell>> &target, int originX, int originY,
                        int &cursorScreenRow, int &cursorScreenCol) const
        {
            int gutterW = gutterWidth();
            int codeW = rect_.w - gutterW;
            bool showHBar = hasHorizontalScrollbar();
            int visibleLines = codeTextHeight();

            int maxVisibleRow = scrollTopLine_ + visibleLines;
            ensureCommentStateUpTo(maxVisibleRow);

            int targetRows = (int)target.size();

            for (int screenRow = 0; screenRow < visibleLines; screenRow++)
            {
                int destY = originY + screenRow;
                if (destY < 0 || destY >= targetRows)
                    continue;

                auto &destRow = target[destY];
                int destCols = (int)destRow.size();

                int bufferRow = scrollTopLine_ + screenRow;
                bool isCurrentLine = (bufferRow == cursor_.row);

                // ── Gutter (line numbers) ────────────────────────────────
                renderGutter(destRow, originX, gutterW, bufferRow, isCurrentLine);

                // ── Code area ────────────────────────────────────────────
                if (bufferRow < buffer_.lineCount())
                {
                    const auto &line = buffer_.getLine(bufferRow);
                    const auto &spans = getLineSpans(bufferRow);

                    // Check if this line has a git diff marker
                    DiffLineStatus diffSt = DiffLineStatus::UNCHANGED;
                    if (!diffMarkers_.empty())
                    {
                        auto dit = diffMarkers_.find(bufferRow + 1);
                        if (dit != diffMarkers_.end())
                            diffSt = dit->second;
                    }
                    auto applyDiffTint = [&](Color base) -> Color
                    {
                        if (diffSt == DiffLineStatus::ADDED)
                            return Color::lerp(base, Color::fromHex(0x3FB950FF), 0.16f);
                        if (diffSt == DiffLineStatus::MODIFIED)
                            return Color::lerp(base, Color::fromHex(0xD29922FF), 0.14f);
                        if (diffSt == DiffLineStatus::DELETED)
                            return Color::lerp(base, Color::fromHex(0xF85149FF), 0.16f);
                        return base;
                    };

                    // Check if this line has a diagnostic
                    auto diagIt = diagnosticLines_.find(bufferRow);
                    bool hasDiag = (diagIt != diagnosticLines_.end());
                    int diagSeverity = hasDiag ? diagIt->second : -1;
                    Color diagColor = (diagSeverity == 0)   ? Color{255, 80, 80}   // error: red
                                      : (diagSeverity == 1) ? Color{229, 192, 123} // warning: yellow
                                                            : Color{255, 80, 80};

                    size_t spanIdx = 0;
                    size_t byteIdx = 0;
                    int charCol = 0;
                    int nextScreenCol = 0;

                    // Decode UTF-8 codepoints sequentially and map visible columns
                    while (byteIdx < line.size() && nextScreenCol < codeW)
                    {
                        int byteStart = static_cast<int>(byteIdx);
                        char32_t cp = utf8Decode(line, byteIdx);
                        if (cp == U'\t')
                            cp = U' ';

                        if (charCol < scrollLeftCol_)
                        {
                            charCol++;
                            continue;
                        }

                        int screenCol = charCol - scrollLeftCol_;
                        int destX = originX + gutterW + screenCol;
                        if (destX >= 0 && destX < destCols)
                        {
                            auto &cell = destRow[destX];
                            cell.ch = cp;
                            cell.fg = fgColor_;
                            cell.bold = false;
                            cell.italic = false;
                            cell.underline = false;

                            // Advance span cursor using byte offset (spans are byte-indexed).
                            while (spanIdx < spans.size() && byteStart >= spans[spanIdx].endCol)
                            {
                                ++spanIdx;
                            }

                            if (spanIdx < spans.size())
                            {
                                const auto &span = spans[spanIdx];
                                if (byteStart >= span.startCol && byteStart < span.endCol)
                                {
                                    cell.fg = span.fg;
                                    cell.bold = span.bold;
                                    cell.italic = span.italic;
                                }
                            }

                            // Background: selection, current line, debug line, or default
                            if (selection_.active && selection_.contains({bufferRow, byteStart}))
                            {
                                cell.bg = selectionBg_;
                            }
                            else if (bufferRow == debugLine_)
                            {
                                cell.bg = {60, 50, 20};
                            }
                            else if (isCurrentLine)
                            {
                                cell.bg = lineHighlightBg_;
                            }
                            else
                            {
                                cell.bg = applyDiffTint(bgColor_);
                            }

                            if (hasDiag)
                            {
                                cell.underline = true;
                                cell.fg = diagColor;
                            }

                            if (tabStopLine_ >= 0 && bufferRow == tabStopLine_ &&
                                byteStart >= tabStopCol_ && byteStart < tabStopCol_ + tabStopLen_)
                            {
                                cell.bg = {60, 60, 90};
                            }

                            cell.dirty = true;
                        }

                        charCol++;
                        nextScreenCol = charCol - scrollLeftCol_;
                    }

                    // Fill trailing columns after end of line
                    int eolByte = static_cast<int>(line.size());
                    for (int screenCol = nextScreenCol; screenCol < codeW; screenCol++)
                    {
                        int destX = originX + gutterW + screenCol;
                        if (destX < 0 || destX >= destCols)
                            continue;

                        auto &cell = destRow[destX];
                        cell.ch = U' ';
                        cell.fg = fgColor_;
                        cell.bold = false;
                        cell.italic = false;
                        cell.underline = false;

                        int bufCol = eolByte + (screenCol - nextScreenCol);
                        if (selection_.active && screenCol == nextScreenCol && selection_.contains({bufferRow, eolByte}))
                            cell.bg = selectionBg_;
                        else if (bufferRow == debugLine_)
                            cell.bg = {60, 50, 20};
                        else if (isCurrentLine)
                            cell.bg = lineHighlightBg_;
                        else
                        {
                            cell.bg = applyDiffTint(bgColor_);
                        }

                        if (tabStopLine_ >= 0 && bufferRow == tabStopLine_ &&
                            bufCol >= tabStopCol_ && bufCol < tabStopCol_ + tabStopLen_)
                        {
                            cell.bg = {60, 60, 90};
                        }

                        cell.dirty = true;
                    }

                    // ── Ghost text (dim inline suggestion after cursor) ──
                    if (bufferRow == ghostLine_ && !ghostText_.empty())
                    {
                        int ghostStartCol = utf8ByteToCol(line, ghostCol_) - scrollLeftCol_;
                        Color ghostFg = {100, 100, 100}; // dim grey
                        size_t gi = 0;
                        int gCol = 0;
                        while (gi < ghostText_.size())
                        {
                            char32_t gcp = utf8Decode(ghostText_, gi);
                            int screenCol2 = gutterW + ghostStartCol + gCol;
                            if (screenCol2 >= gutterW && screenCol2 < rect_.w)
                            {
                                int destX = originX + screenCol2;
                                if (destX >= 0 && destX < destCols)
                                {
                                    auto &gc = destRow[destX];
                                    gc.ch = gcp;
                                    gc.fg = ghostFg;
                                    gc.italic = true;
                                    gc.dirty = true;
                                }
                            }
                            gCol++;
                        }
                    }

                    // ── Inlay hints (dim virtual text at end of line) ────
                    auto hintIt = inlayHints_.find(bufferRow);
                    if (hintIt != inlayHints_.end() && !hintIt->second.empty() &&
                        !(bufferRow == ghostLine_ && !ghostText_.empty()))
                    {
                        int startCol = utf8Len(line) - scrollLeftCol_ + 1;
                        Color hintFg = {115, 125, 140};
                        size_t hi = 0;
                        int hCol = 0;
                        while (hi < hintIt->second.size())
                        {
                            char32_t hcp = utf8Decode(hintIt->second, hi);
                            int screenCol2 = gutterW + startCol + hCol;
                            if (screenCol2 >= gutterW && screenCol2 < rect_.w)
                            {
                                int destX = originX + screenCol2;
                                if (destX >= 0 && destX < destCols)
                                {
                                    auto &hc = destRow[destX];
                                    hc.ch = hcp;
                                    hc.fg = hintFg;
                                    hc.italic = true;
                                    hc.dirty = true;
                                }
                            }
                            hCol++;
                        }
                    }
                }
                else
                {
                    // Past end of file — empty code area
                    for (int screenCol = 0; screenCol < codeW; screenCol++)
                    {
                        int destX = originX + gutterW + screenCol;
                        if (destX >= 0 && destX < destCols)
                        {
                            auto &cell = destRow[destX];
                            cell.ch = U' ';
                            cell.fg = fgColor_;
                            cell.bg = bgColor_;
                            cell.bold = false;
                            cell.italic = false;
                            cell.underline = false;
                            cell.dirty = true;
                        }
                    }
                }
            }

            // ── Cursor screen position ───────────────────────────────────
            int curRow = cursor_.row - scrollTopLine_;
            int cursorCharCol = utf8ByteToCol(buffer_.getLine(cursor_.row), cursor_.col);
            int curCol = cursorCharCol - scrollLeftCol_ + gutterW;
            if (curRow >= 0 && curRow < visibleLines &&
                curCol >= gutterW && curCol < rect_.w)
            {
                cursorScreenRow = curRow;
                cursorScreenCol = curCol;
            }
            else
            {
                cursorScreenRow = -1;
                cursorScreenCol = -1;
            }

            // ── Vertical scrollbar (rightmost column — cell fallback only) ──
            if (showCellScrollbar_ && showScrollbar_ && vScrollVisible_ && visibleLines > 0 && rect_.w > 0)
            {
                int scrollCol = rect_.w - 1;
                int maxTop = maxScrollTop();
                if (maxTop > 0)
                {
                    int totalSpan = visibleLines + maxTop;
                    int trackHeight = visibleLines;
                    float thumbHeightF = std::max(1.0f, static_cast<float>(trackHeight * visibleLines) / static_cast<float>(totalSpan));
                    float clampedY = std::clamp(smoothScrollY_, 0.0f, static_cast<float>(maxTop));
                    float thumbStartF = (clampedY / static_cast<float>(maxTop)) * (static_cast<float>(trackHeight) - thumbHeightF);
                    float thumbEndF = thumbStartF + thumbHeightF;

                    Color trackColor = blendColor(bgColor_, {90, 90, 100}, 0.2f);
                    Color thumbColor = blendColor(bgColor_, {150, 150, 165}, 0.45f);

                    for (int r = 0; r < visibleLines; r++)
                    {
                        int destY = originY + r;
                        int destX = originX + scrollCol;
                        if (destY >= 0 && destY < targetRows && destX >= 0 && destX < (int)target[destY].size())
                        {
                            auto &cell = target[destY][destX];
                            float cellTop = static_cast<float>(r);
                            float cellBot = static_cast<float>(r + 1);
                            float overlap = std::min(cellBot, thumbEndF) - std::max(cellTop, thumbStartF);

                            char32_t ch = U'░';
                            bool isThumb = false;
                            if (overlap > 0.2f)
                            {
                                isThumb = true;
                                bool clippedTop = (thumbStartF > cellTop + 0.25f);
                                bool clippedBot = (thumbEndF < cellBot - 0.25f);
                                if (clippedTop && !clippedBot)
                                    ch = U'▄';
                                else if (clippedBot && !clippedTop)
                                    ch = U'▀';
                                else
                                    ch = U'█';
                            }

                            cell.ch = ch;
                            cell.fg = isThumb ? thumbColor : trackColor;
                            cell.bg = bgColor_;
                            cell.dirty = true;
                        }
                    }
                }
            }

            // ── Horizontal scrollbar (dedicated bottom row when needed) ──
            if (showHBar)
            {
                int maxWidth = maxLineWidth();
                int hBarRow = rect_.h - 1;
                int trackWidth = std::max(0, codeW - 1);
                int destY = originY + hBarRow;
                if (destY >= 0 && destY < targetRows)
                {
                    auto &destRow = target[destY];
                    // Clear gutter columns on the scrollbar row
                    for (int c = 0; c < gutterW && originX + c < (int)destRow.size(); c++)
                    {
                        auto &cell = destRow[originX + c];
                        cell.ch = U' ';
                        cell.fg = gutterFg_;
                        cell.bg = gutterBg_;
                        cell.bold = false;
                        cell.italic = false;
                        cell.underline = false;
                        cell.dirty = true;
                    }

                    if (showCellScrollbar_ && hScrollVisible_ && trackWidth > 2)
                    {
                        int thumbWidth = std::max(2, trackWidth * codeW / maxWidth);
                        int maxScrollLeft = std::max(1, maxWidth - codeW);
                        float clampedX = std::clamp(smoothScrollX_, 0.0f, static_cast<float>(maxScrollLeft));
                        int thumbStart = std::min(trackWidth - thumbWidth,
                                                  static_cast<int>(std::lround(clampedX * static_cast<float>(trackWidth - thumbWidth) / static_cast<float>(maxScrollLeft))));

                        Color trackColor = blendColor(bgColor_, {90, 90, 100}, 0.2f);
                        Color thumbColor = blendColor(bgColor_, {150, 150, 165}, 0.45f);

                        for (int c = 0; c < trackWidth; c++)
                        {
                            int destX = originX + gutterW + c;
                            if (destX >= 0 && destX < (int)destRow.size())
                            {
                                auto &cell = destRow[destX];
                                bool isThumb = (c >= thumbStart && c < thumbStart + thumbWidth);
                                cell.ch = isThumb ? U'\u2501' : U'\u2500';
                                cell.fg = isThumb ? thumbColor : trackColor;
                                cell.bg = bgColor_;
                                cell.bold = false;
                                cell.italic = false;
                                cell.underline = false;
                                cell.dirty = true;
                            }
                        }
                    }
                    else
                    {
                        for (int c = 0; c < trackWidth; c++)
                        {
                            int destX = originX + gutterW + c;
                            if (destX >= 0 && destX < (int)destRow.size())
                            {
                                auto &cell = destRow[destX];
                                cell.ch = U' ';
                                cell.fg = fgColor_;
                                cell.bg = bgColor_;
                                cell.bold = false;
                                cell.italic = false;
                                cell.underline = false;
                                cell.dirty = true;
                            }
                        }
                    }

                    // Bottom-right corner cell
                    int cornerX = originX + rect_.w - 1;
                    if (cornerX >= 0 && cornerX < (int)destRow.size())
                    {
                        auto &cell = destRow[cornerX];
                        cell.ch = U' ';
                        cell.fg = fgColor_;
                        cell.bg = bgColor_;
                        cell.dirty = true;
                    }
                }
            }
        }

        RenderOutput render() const
        {
            RenderOutput out;
            out.cells.resize(rect_.h);
            for (auto &row : out.cells)
                row.resize(rect_.w);
            renderInto(out.cells, 0, 0, out.cursorScreenRow, out.cursorScreenCol);
            return out;
        }

        // ── Layout queries ──────────────────────────────────────────────

        int gutterWidth() const
        {
            if (!showLineNumbers_)
                return 0;
            int digits = 1;
            int lines = buffer_.lineCount();
            while (lines >= 10)
            {
                lines /= 10;
                digits++;
            }
            // Columns: [marker][optional pad][digits...][separator]
            // Keep marker and digits separate so 2+ digit numbers don't overwrite col 0.
            return std::max(digits + 3, 5);
        }

        void setRightReserveCols(int cols) { rightReserveCols_ = std::max(0, cols); }
        int rightReserveCols() const { return rightReserveCols_; }
        int codeAreaWidth() const { return std::max(1, rect_.w - gutterWidth() - rightReserveCols_); }
        bool hasHorizontalScrollbar() const
        {
            return showScrollbar_ && rect_.h > 1 && maxLineWidth() > codeAreaWidth();
        }
        int codeTextHeight() const
        {
            return hasHorizontalScrollbar() ? std::max(1, rect_.h - 1) : rect_.h;
        }
        int codeAreaHeight() const { return codeTextHeight(); }
        bool cursorScreenPos(int &outRow, int &outCol) const
        {
            int gw = gutterWidth();
            outRow = cursor_.row - scrollTopLine_;
            outCol = utf8ByteToCol(buffer_.getLine(cursor_.row), cursor_.col) - scrollLeftCol_ + gw;
            return outRow >= 0 && outRow < codeTextHeight() &&
                   outCol >= gw && outCol < rect_.w;
        }
        int maxScrollTop() const
        {
            int textH = codeTextHeight();
            int overscroll = std::min(std::max(1, textH - 1), std::max(5, textH / 2));
            return std::max(0, buffer_.lineCount() - textH + overscroll);
        }

        // Max line width in display columns (for horizontal scrollbar sizing)
        int maxLineWidth() const
        {
            uint64_t ver = buffer_.version();
            if (cachedMaxLineWidthVersion_ == ver)
                return cachedMaxLineWidth_;

            int maxW = 0;
            int curW = 0;
            buffer_.snapshot().forEachChunk([&](std::string_view chunk)
                                            {
                                                for (unsigned char b : chunk)
                                                {
                                                    if (b == '\n')
                                                    {
                                                        if (curW > maxW)
                                                            maxW = curW;
                                                        curW = 0;
                                                    }
                                                    else if ((b & 0xC0) != 0x80)
                                                    {
                                                        ++curW;
                                                    }
                                                }
                                            });
            if (curW > maxW)
                maxW = curW;

            cachedMaxLineWidth_ = maxW;
            cachedMaxLineWidthVersion_ = ver;
            return maxW;
        }

        int scrollLeftCol() const { return scrollLeftCol_; }

        void scrollHorizontalTo(int col)
        {
            int maxW = maxLineWidth();
            int codeW = codeAreaWidth();
            int maxScroll = std::max(0, maxW - codeW + 1);
            scrollLeftCol_ = std::clamp(col, 0, maxScroll);
            clampScroll();
            smoothScrollX_ = targetScrollX_ = static_cast<float>(scrollLeftCol_);
        }

        void scrollHorizontalBySmooth(float deltaX)
        {
            int maxW = maxLineWidth();
            int codeW = codeAreaWidth();
            float maxScrollLeft = static_cast<float>(std::max(0, maxW - codeW + 1));
            targetScrollX_ = std::clamp(targetScrollX_ + deltaX, 0.0f, maxScrollLeft);
        }

        bool hasActiveAnimation() const
        {
            return std::abs(targetScrollY_ - smoothScrollY_) >= 0.05f ||
                   std::abs(targetScrollX_ - smoothScrollX_) >= 0.05f;
        }

        bool tickSmoothScroll(float dt)
        {
            float maxTop = static_cast<float>(maxScrollTop());
            targetScrollY_ = std::clamp(targetScrollY_, 0.0f, maxTop);
            int maxW = maxLineWidth();
            int codeW = codeAreaWidth();
            float maxLeft = static_cast<float>(std::max(0, maxW - codeW + 1));
            targetScrollX_ = std::clamp(targetScrollX_, 0.0f, maxLeft);

            if (dt <= 0.0f)
                return hasActiveAnimation();

            bool moved = false;
            float alpha = 1.0f - std::exp(-18.0f * dt);

            float dy = targetScrollY_ - smoothScrollY_;
            if (std::abs(dy) >= 0.05f)
            {
                smoothScrollY_ += dy * alpha;
                if (std::abs(targetScrollY_ - smoothScrollY_) < 0.05f)
                    smoothScrollY_ = targetScrollY_;
                scrollTopLine_ = static_cast<int>(std::lround(smoothScrollY_));
                moved = true;
            }
            else if (smoothScrollY_ != targetScrollY_)
            {
                smoothScrollY_ = targetScrollY_;
                scrollTopLine_ = static_cast<int>(std::lround(smoothScrollY_));
                moved = true;
            }

            float dx = targetScrollX_ - smoothScrollX_;
            if (std::abs(dx) >= 0.05f)
            {
                smoothScrollX_ += dx * alpha;
                if (std::abs(targetScrollX_ - smoothScrollX_) < 0.05f)
                    smoothScrollX_ = targetScrollX_;
                scrollLeftCol_ = static_cast<int>(std::lround(smoothScrollX_));
                moved = true;
            }
            else if (smoothScrollX_ != targetScrollX_)
            {
                smoothScrollX_ = targetScrollX_;
                scrollLeftCol_ = static_cast<int>(std::lround(smoothScrollX_));
                moved = true;
            }

            clampScroll();
            return moved || hasActiveAnimation();
        }

        // ── Settings ────────────────────────────────────────────────────

        void setShowLineNumbers(bool show) { showLineNumbers_ = show; }
        bool showLineNumbers() const { return showLineNumbers_; }

        // ── Inline diagnostics ──────────────────────────────────────────

        // Set diagnostic markers: map of line (0-based) → severity (0=error, 1=warning)
        void setDiagnostics(const std::unordered_map<int, int> &diags)
        {
            diagnosticLines_ = diags;
        }

        void clearDiagnostics() { diagnosticLines_.clear(); }

        // ── Debug state ─────────────────────────────────────────────────

        // Set the line where execution is paused (0-based), or -1 to clear
        void setDebugLine(int line) { debugLine_ = line; }
        int debugLine() const { return debugLine_; }

        // Breakpoints: line (0-based) → type ("pause" or "snapshot")
        void toggleBreakpoint(int line, const std::string &type = "pause")
        {
            auto it = breakpoints_.find(line);
            if (it != breakpoints_.end())
                breakpoints_.erase(it);
            else
                breakpoints_[line] = type;
        }

        void addBreakpoint(int line, const std::string &type = "pause")
        {
            breakpoints_[line] = type;
        }

        void removeBreakpoint(int line)
        {
            breakpoints_.erase(line);
        }

        void clearBreakpoints() { breakpoints_.clear(); }

        const std::unordered_map<int, std::string> &breakpoints() const { return breakpoints_; }

        // ── Ghost text (autocomplete inline suggestion) ─────────────

        void setGhostText(const std::string &text, int line, int col)
        {
            ghostText_ = text;
            ghostLine_ = line;
            ghostCol_ = col;
        }

        void clearGhostText()
        {
            ghostText_.clear();
            ghostLine_ = -1;
            ghostCol_ = -1;
        }

        void setInlayHints(std::unordered_map<int, std::string> hintsByLine)
        {
            inlayHints_ = std::move(hintsByLine);
        }

        void clearInlayHints() { inlayHints_.clear(); }

        bool hasGhostText() const { return !ghostText_.empty() && ghostLine_ >= 0; }
        const std::string &ghostText() const { return ghostText_; }
        int ghostLine() const { return ghostLine_; }
        int ghostCol() const { return ghostCol_; }

        // ── Active snippet tab stop highlighting ────────────────────

        void setActiveTabStop(int line, int col, int length)
        {
            tabStopLine_ = line;
            tabStopCol_ = col;
            tabStopLen_ = length;
        }

        void clearActiveTabStop()
        {
            tabStopLine_ = -1;
            tabStopCol_ = -1;
            tabStopLen_ = 0;
        }

        // ── Mouse → buffer position mapping ─────────────────────────────

        BufferPos screenToBuffer(int screenRow, int screenCol) const
        {
            int gutterW = gutterWidth();
            int bufRow = scrollTopLine_ + screenRow;
            bufRow = std::clamp(bufRow, 0, buffer_.lineCount() - 1);

            int targetCol = std::max(0, scrollLeftCol_ + (screenCol - gutterW));
            int bufCol = utf8ColToByte(buffer_.getLine(bufRow), targetCol);

            return {bufRow, bufCol};
        }

    private:
        TextBuffer &buffer_;
        const ThemeData &theme_;
        mutable Highlighter highlighter_;
        SyntaxColors syntaxColors_;
        std::unique_ptr<TsDocument> tsDoc_;
        int editDeltaListenerId_ = -1;

        Rect rect_ = {0, 0, 80, 24};
        BufferPos cursor_ = {0, 0};
        Selection selection_;

        int scrollTopLine_ = 0;
        int scrollLeftCol_ = 0;
        float smoothScrollY_ = 0.0f;
        float targetScrollY_ = 0.0f;
        float smoothScrollX_ = 0.0f;
        float targetScrollX_ = 0.0f;
        bool showLineNumbers_ = true;
        bool showScrollbar_ = true;
        bool showCellScrollbar_ = false;
        bool vScrollVisible_ = false;
        bool hScrollVisible_ = false;

        mutable uint64_t cachedMaxLineWidthVersion_ = std::numeric_limits<uint64_t>::max();
        mutable int cachedMaxLineWidth_ = 0;

        static Color blendColor(Color a, Color b, float t)
        {
            float inv = 1.0f - t;
            return {
                static_cast<uint8_t>(std::clamp(a.r * inv + b.r * t, 0.0f, 255.0f)),
                static_cast<uint8_t>(std::clamp(a.g * inv + b.g * t, 0.0f, 255.0f)),
                static_cast<uint8_t>(std::clamp(a.b * inv + b.b * t, 0.0f, 255.0f))};
        }

        // Inline diagnostics: line → severity (0=error, 1=warning)
        std::unordered_map<int, int> diagnosticLines_;

        // Debug state: current paused line, breakpoints
        int debugLine_ = -1;                               // -1 = not debugging, else 0-based line
        std::unordered_map<int, std::string> breakpoints_; // line → type ("pause","snapshot")

        // Ghost text (autocomplete suggestion)
        std::string ghostText_;
        int ghostLine_ = -1;
        int ghostCol_ = -1;
        std::unordered_map<int, std::string> inlayHints_;

        // Active snippet tab stop highlight
        int tabStopLine_ = -1;
        int tabStopCol_ = -1;
        int tabStopLen_ = 0;

        // Theme colors
        Color bgColor_ = Color::default_bg();
        Color fgColor_ = Color::default_fg();
        Color gutterBg_ = {26, 26, 26};
        Color gutterFg_ = {85, 85, 85};
        Color gutterActiveFg_ = {204, 204, 204};
        Color lineHighlightBg_ = {30, 30, 46};
        Color selectionBg_ = {38, 79, 120};
        Color cursorColor_ = Color::white();
        std::unordered_map<int, DiffLineStatus> diffMarkers_;
        bool readOnly_ = false;

        // ── Syntax highlighting cache ───────────────────────────────────
        struct LineHighlightCache
        {
            bool valid = false;             // spans are computed
            bool commentStateValid = false; // startInComment and endInComment are computed
            bool startInComment = false;
            bool endInComment = false;
            std::vector<ColoredSpan> spans;
        };

        mutable std::vector<LineHighlightCache> lineCache_;
        mutable int firstInvalidCommentRow_ = 0;
        int changeListenerId_ = -1;

        void initCache()
        {
            lineCache_.resize(buffer_.lineCount());
            firstInvalidCommentRow_ = 0;
            changeListenerId_ = buffer_.addChangeListener([this](int startRow, int oldLineCount, int newLineCount) {
                onBufferChanged(startRow, oldLineCount, newLineCount);
            });
        }

        static bool scanLineCommentEnd(const std::string &line, bool startInComment)
        {
            bool inBC = startInComment;
            size_t pos = 0;
            while (pos < line.size())
            {
                if (inBC)
                {
                    auto endPos = line.find("<--", pos);
                    if (endPos != std::string::npos)
                    {
                        inBC = false;
                        pos = endPos + 3;
                    }
                    else
                    {
                        break;
                    }
                }
                else
                {
                    auto startPos = line.find("-->", pos);
                    if (startPos != std::string::npos)
                    {
                        inBC = true;
                        pos = startPos + 3;
                    }
                    else
                    {
                        break;
                    }
                }
            }
            return inBC;
        }

        void onBufferChanged(int startRow, int oldLineCount, int newLineCount)
        {
            startRow = std::max(0, startRow);
            firstInvalidCommentRow_ = std::min(firstInvalidCommentRow_, startRow);

            if (oldLineCount == newLineCount && oldLineCount == 1)
            {
                if (startRow < (int)lineCache_.size())
                {
                    lineCache_[startRow].valid = false;
                    lineCache_[startRow].commentStateValid = false;
                }
            }
            else if (newLineCount > oldLineCount)
            {
                int diff = newLineCount - oldLineCount;
                int insertPos = std::min((int)lineCache_.size(), startRow + 1);
                lineCache_.insert(lineCache_.begin() + insertPos, diff, LineHighlightCache{});
                for (int i = startRow; i < startRow + newLineCount && i < (int)lineCache_.size(); ++i)
                {
                    lineCache_[i].valid = false;
                    lineCache_[i].commentStateValid = false;
                }
                if (startRow + newLineCount < (int)lineCache_.size())
                {
                    lineCache_[startRow + newLineCount].commentStateValid = false;
                }
            }
            else if (oldLineCount > newLineCount)
            {
                int diff = oldLineCount - newLineCount;
                int eraseStart = std::min((int)lineCache_.size(), startRow + 1);
                int eraseEnd = std::min((int)lineCache_.size(), eraseStart + diff);
                if (eraseStart < eraseEnd)
                {
                    lineCache_.erase(lineCache_.begin() + eraseStart, lineCache_.begin() + eraseEnd);
                }
                if (startRow < (int)lineCache_.size())
                {
                    lineCache_[startRow].valid = false;
                    lineCache_[startRow].commentStateValid = false;
                }
                if (startRow + 1 < (int)lineCache_.size())
                {
                    lineCache_[startRow + 1].commentStateValid = false;
                }
            }

            if (lineCache_.size() != (size_t)buffer_.lineCount())
            {
                lineCache_.resize(buffer_.lineCount());
            }
        }

        void ensureCommentStateUpTo(int maxRow) const
        {
            if (buffer_.lineCount() == 0)
                return;
            if (lineCache_.size() != (size_t)buffer_.lineCount())
            {
                lineCache_.resize(buffer_.lineCount());
                firstInvalidCommentRow_ = 0;
            }

            if (tsDoc_ && tsDoc_->isAttached())
                return;

            int limit = std::min(maxRow, buffer_.lineCount() - 1);
            int start = std::max(0, firstInvalidCommentRow_);
            if (start == 0)
            {
                if (highlighter_.updateDialectFromSnapshot(buffer_.snapshot(), buffer_.filePath()))
                {
                    for (auto &e : lineCache_)
                        e.valid = false;
                }
            }
            if (start > limit)
                return;

            for (int i = start; i <= limit; ++i)
            {
                bool expectedStart = (i > 0) ? lineCache_[i - 1].endInComment : false;
                if (!lineCache_[i].commentStateValid || lineCache_[i].startInComment != expectedStart)
                {
                    if (lineCache_[i].startInComment != expectedStart)
                    {
                        lineCache_[i].valid = false;
                    }
                    lineCache_[i].startInComment = expectedStart;
                    bool newEnd = scanLineCommentEnd(buffer_.getLine(i), expectedStart);
                    if (lineCache_[i].commentStateValid && lineCache_[i].endInComment != newEnd)
                    {
                        if (i + 1 < (int)lineCache_.size())
                        {
                            lineCache_[i + 1].commentStateValid = false;
                        }
                    }
                    lineCache_[i].endInComment = newEnd;
                    lineCache_[i].commentStateValid = true;
                }
            }
            firstInvalidCommentRow_ = limit + 1;
        }

        void overlayMarkdownInlineSpans(const std::string &line, std::vector<ColoredSpan> &spans) const
        {
            const int len = static_cast<int>(line.size());
            if (len == 0)
                return;

            std::vector<Color> fg(len, fgColor_);
            std::vector<bool> bold(len, false);
            std::vector<bool> italic(len, false);
            for (const auto &sp : spans)
            {
                for (int i = std::max(0, sp.startCol); i < std::min(len, sp.endCol); ++i)
                {
                    fg[i] = sp.fg;
                    bold[i] = sp.bold;
                    italic[i] = sp.italic;
                }
            }

            auto paintRange = [&](int s, int e, Color c, bool b = false, bool it = false)
            {
                for (int i = std::max(0, s); i < std::min(len, e); ++i)
                {
                    fg[i] = c;
                    if (b) bold[i] = true;
                    if (it) italic[i] = true;
                }
            };

            for (int i = 0; i < len;)
            {
                // Inline code: `...`
                if (line[i] == '`')
                {
                    size_t end = line.find('`', i + 1);
                    if (end != std::string::npos)
                    {
                        paintRange(i, static_cast<int>(end) + 1, syntaxColors_.string);
                        i = static_cast<int>(end) + 1;
                        continue;
                    }
                }
                // Markdown link: [label](url)
                if (line[i] == '[')
                {
                    size_t rb = line.find("](", i + 1);
                    if (rb != std::string::npos)
                    {
                        size_t rp = line.find(')', rb + 2);
                        if (rp != std::string::npos)
                        {
                            paintRange(i, i + 1, syntaxColors_.punctuation);
                            paintRange(i + 1, static_cast<int>(rb), syntaxColors_.function);
                            paintRange(static_cast<int>(rb), static_cast<int>(rb) + 2, syntaxColors_.punctuation);
                            paintRange(static_cast<int>(rb) + 2, static_cast<int>(rp), syntaxColors_.type);
                            paintRange(static_cast<int>(rp), static_cast<int>(rp) + 1, syntaxColors_.punctuation);
                            i = static_cast<int>(rp) + 1;
                            continue;
                        }
                    }
                }
                // Bare URL: https://... or http://...
                if ((i + 8 <= len && line.compare(i, 8, "https://") == 0) ||
                    (i + 7 <= len && line.compare(i, 7, "http://") == 0))
                {
                    int end = i;
                    while (end < len && static_cast<unsigned char>(line[end]) > ' ' &&
                           line[end] != ')' && line[end] != ']' && line[end] != '>')
                        ++end;
                    paintRange(i, end, syntaxColors_.type);
                    i = end;
                    continue;
                }
                // Bold: **...**
                if (i + 1 < len && line[i] == '*' && line[i + 1] == '*')
                {
                    size_t end = line.find("**", i + 2);
                    if (end != std::string::npos)
                    {
                        paintRange(i, static_cast<int>(end) + 2, syntaxColors_.keyword, true, false);
                        i = static_cast<int>(end) + 2;
                        continue;
                    }
                }
                // Italic: *...*
                if (line[i] == '*' && (i + 1 >= len || line[i + 1] != '*'))
                {
                    size_t end = line.find('*', i + 1);
                    if (end != std::string::npos && end > static_cast<size_t>(i + 1))
                    {
                        paintRange(i, static_cast<int>(end) + 1, syntaxColors_.variable, false, true);
                        i = static_cast<int>(end) + 1;
                        continue;
                    }
                }
                ++i;
            }

            spans.clear();
            int start = 0;
            for (int i = 1; i <= len; ++i)
            {
                if (i == len ||
                    fg[i].r != fg[start].r || fg[i].g != fg[start].g ||
                    fg[i].b != fg[start].b || fg[i].a != fg[start].a ||
                    bold[i] != bold[start] || italic[i] != italic[start])
                {
                    spans.push_back({start, i, fg[start], Color(0, 0, 0, 0), bold[start], italic[start]});
                    start = i;
                }
            }
        }

        const std::vector<ColoredSpan> &getLineSpans(int bufferRow) const
        {
            static const std::vector<ColoredSpan> emptySpans;
            if (bufferRow < 0 || bufferRow >= buffer_.lineCount())
                return emptySpans;

            ensureCommentStateUpTo(bufferRow);

            auto &entry = lineCache_[bufferRow];
            if (!entry.valid)
            {
                if (tsDoc_ && tsDoc_->isAttached())
                {
                    uint32_t lineStart = buffer_.byteOffsetOf(bufferRow, 0);
                    uint32_t lineLen = static_cast<uint32_t>(buffer_.lineLength(bufferRow));
                    entry.spans = tsDoc_->highlightLine(lineStart, lineLen, syntaxColors_, fgColor_);
                    if (tsDoc_->language() && tsDoc_->language()->languageId == "markdown" && lineLen > 0)
                        overlayMarkdownInlineSpans(buffer_.getLine(bufferRow), entry.spans);
                    entry.valid = true;
                }
                else
                {
                    highlighter_.setBlockComment(entry.startInComment);
                    entry.spans = highlighter_.highlightLine(buffer_.getLine(bufferRow));
                    entry.endInComment = highlighter_.inBlockComment();
                    entry.valid = true;
                }
            }
            return entry.spans;
        }

        void loadThemeColors()
        {
            bgColor_ = getUIColor(theme_, "editor_bg", bgColor_);
            fgColor_ = getUIColor(theme_, "editor_fg", fgColor_);
            gutterBg_ = getUIColor(theme_, "gutter_bg", gutterBg_);
            gutterFg_ = getUIColor(theme_, "gutter_fg", gutterFg_);
            gutterActiveFg_ = getUIColor(theme_, "gutter_active_fg", gutterActiveFg_);
            lineHighlightBg_ = getUIColor(theme_, "line_highlight", lineHighlightBg_);
            selectionBg_ = getUIColor(theme_, "selection_bg", selectionBg_);
            cursorColor_ = getUIColor(theme_, "cursor", cursorColor_);
            for (auto &entry : lineCache_)
                entry.valid = false;
        }

        void recalcLayout()
        {
            ensureCursorVisible();
        }

        void startSelection()
        {
            selection_.active = true;
            selection_.anchor = cursor_;
            selection_.cursor = cursor_;
        }

        static int utf8PrevChar(const std::string &line, int byteOffset)
        {
            int pos = std::clamp(byteOffset, 0, (int)line.size());
            if (pos <= 0)
                return 0;
            pos--;
            while (pos > 0 && (static_cast<unsigned char>(line[pos]) & 0xC0) == 0x80)
                pos--;
            return pos;
        }

        static int utf8NextChar(const std::string &line, int byteOffset)
        {
            int len = (int)line.size();
            int pos = std::clamp(byteOffset, 0, len);
            if (pos >= len)
                return len;
            size_t si = static_cast<size_t>(pos);
            utf8Decode(line, si);
            return std::min(len, static_cast<int>(si));
        }

        static int utf8ClampBoundary(const std::string &line, int byteOffset)
        {
            int len = (int)line.size();
            int pos = std::clamp(byteOffset, 0, len);
            while (pos > 0 && pos < len && (static_cast<unsigned char>(line[pos]) & 0xC0) == 0x80)
                pos--;
            return pos;
        }

        static int utf8ByteToCol(const std::string &line, int byteOffset)
        {
            int limit = std::clamp(byteOffset, 0, (int)line.size());
            int col = 0;
            size_t si = 0;
            while (si < static_cast<size_t>(limit))
            {
                utf8Decode(line, si);
                col++;
            }
            return col;
        }

        static int utf8ColToByte(const std::string &line, int targetCol)
        {
            if (targetCol <= 0)
                return 0;
            int col = 0;
            size_t si = 0;
            while (si < line.size() && col < targetCol)
            {
                utf8Decode(line, si);
                col++;
            }
            return static_cast<int>(si);
        }

        int rightReserveCols_ = 12; // Reserve right padding for minimap + scrollbar

        void clampCursor(BufferPos &pos) const
        {
            pos.row = std::clamp(pos.row, 0, buffer_.lineCount() - 1);
            pos.col = utf8ClampBoundary(buffer_.getLine(pos.row), pos.col);
        }

        void ensureCursorVisible()
        {
            // Vertical scroll
            int textH = codeTextHeight();
            if (cursor_.row < scrollTopLine_)
                scrollTopLine_ = cursor_.row;
            if (cursor_.row >= scrollTopLine_ + textH)
                scrollTopLine_ = cursor_.row - textH + 1;

            // Horizontal scroll (display columns) with comfortable right-edge margin
            int codeW = std::max(3, codeAreaWidth());
            int cursorCharCol = utf8ByteToCol(buffer_.getLine(cursor_.row), cursor_.col);
            if (cursorCharCol < scrollLeftCol_)
                scrollLeftCol_ = cursorCharCol;
            if (cursorCharCol >= scrollLeftCol_ + codeW - 1)
                scrollLeftCol_ = std::max(0, cursorCharCol - codeW + 2);

            clampScroll();
            smoothScrollY_ = targetScrollY_ = static_cast<float>(scrollTopLine_);
            smoothScrollX_ = targetScrollX_ = static_cast<float>(scrollLeftCol_);
        }

        void clampScroll()
        {
            scrollTopLine_ = std::max(0, scrollTopLine_);
            scrollTopLine_ = std::min(scrollTopLine_, maxScrollTop());
            scrollLeftCol_ = std::max(0, scrollLeftCol_);
        }

        void renderGutter(std::vector<Cell> &row, int originX, int gutterW, int bufferRow, bool isCurrentLine) const
        {
            // Line number with right-alignment
            std::string numStr;
            if (bufferRow < buffer_.lineCount())
            {
                numStr = std::to_string(bufferRow + 1); // 1-based
            }

            // Check for diagnostic on this line
            auto diagIt = diagnosticLines_.find(bufferRow);
            bool hasDiag = (diagIt != diagnosticLines_.end());
            Color diagMarkerColor = (hasDiag && diagIt->second == 0)   ? Color{255, 80, 80}   // error red
                                    : (hasDiag && diagIt->second == 1) ? Color{229, 192, 123} // warning yellow
                                                                       : Color{255, 80, 80};

            // Check for breakpoint on this line
            auto bpIt = breakpoints_.find(bufferRow);
            bool hasBP = (bpIt != breakpoints_.end());
            bool isDebugLine = (debugLine_ == bufferRow);
            DiffLineStatus diffSt = DiffLineStatus::UNCHANGED;
            if (!diffMarkers_.empty() && bufferRow < buffer_.lineCount())
            {
                auto dit = diffMarkers_.find(bufferRow + 1);
                if (dit != diffMarkers_.end())
                    diffSt = dit->second;
            }

            int numStart = std::max(1, gutterW - 1 - (int)numStr.size()); // right-aligned before separator

            for (int col = 0; col < gutterW && originX + col < (int)row.size(); col++)
            {
                auto &cell = row[originX + col];
                cell.bg = isDebugLine ? Color{60, 50, 20} : gutterBg_; // yellow-tinted bg for debug line
                cell.bold = false;
                cell.italic = false;
                cell.underline = false;
                cell.dirty = true;

                if (col == 0)
                {
                    // Priority: debug line arrow > breakpoint > diagnostic
                    if (isDebugLine)
                    {
                        cell.ch = U'▶';           // debug execution pointer
                        cell.fg = {255, 200, 60}; // yellow arrow
                        cell.bold = true;
                    }
                    else if (hasBP)
                    {
                        bool isPause = (bpIt->second == "pause");
                        cell.ch = U'●';
                        cell.fg = isPause ? Color{160, 80, 255} : Color{80, 160, 255}; // purple=pause, blue=snapshot
                    }
                    else if (hasDiag)
                    {
                        cell.ch = U'●';
                        cell.fg = diagMarkerColor;
                    }
                    else if (diffSt != DiffLineStatus::UNCHANGED)
                    {
                        cell.ch = U'▎';
                        cell.fg = (diffSt == DiffLineStatus::ADDED)
                                      ? Color::fromHex(0x3FB950FF)
                                      : (diffSt == DiffLineStatus::MODIFIED ? Color::fromHex(0xD29922FF) : Color::fromHex(0xF85149FF));
                    }
                    else
                    {
                        cell.ch = U' ';
                        cell.fg = gutterFg_;
                    }
                }
                else if (col == gutterW - 1)
                {
                    cell.ch = U' ';
                    cell.fg = gutterFg_;
                }
                else if (col >= numStart && col < numStart + (int)numStr.size())
                {
                    // numStr is ASCII digits, safe single-byte decode
                    cell.ch = static_cast<char32_t>(static_cast<unsigned char>(numStr[col - numStart]));
                    cell.fg = isCurrentLine ? gutterActiveFg_ : (isDebugLine ? Color{255, 200, 60} : gutterFg_);
                    cell.bold = isCurrentLine || isDebugLine;
                }
                else
                {
                    cell.ch = U' ';
                    cell.fg = gutterFg_;
                }
            }
        }

        void renderGutter(std::vector<Cell> &row, int gutterW, int bufferRow, bool isCurrentLine) const
        {
            renderGutter(row, 0, gutterW, bufferRow, isCurrentLine);
        }
    };

} // namespace xterm
