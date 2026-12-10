#pragma once

// =============================================================================
// text_buffer.hpp — Text storage for the Xell Terminal IDE editor
// =============================================================================
// Facade over a Persistent Copy-on-Write SumTree / Rope (sum_tree.hpp):
//   - Line-indexed access (getLine, lineCount, lineLength) in O(log N)
//   - Character-level editing (insertAt, deleteAt, deleteRange) in O(log N)
//   - O(1) Undo/Redo stack storing immutable root snapshots
//   - Immutable TextSnapshot for lock-free background LSP, Save, & Git diff
//   - Multi-metric summaries { byteLen, lineCount, utf16Len }
//   - UTF-8 aware (stores raw UTF-8 bytes)
// =============================================================================

#include "sum_tree.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace xterm
{
    using BufferChangeListener = std::function<void(int startRow, int oldLineCount, int newLineCount)>;

    struct BufferPos;

    struct BufferEditDelta
    {
        uint32_t startByte = 0;
        uint32_t oldEndByte = 0;
        uint32_t newEndByte = 0;
        int startRow = 0;
        int startCol = 0;
        int oldEndRow = 0;
        int oldEndCol = 0;
        int newEndRow = 0;
        int newEndCol = 0;
        bool isFullReload = false;
    };
    using BufferEditDeltaListener = std::function<void(const BufferEditDelta &)>;

    // ─── Cursor position in the buffer ───────────────────────────────────────

    struct BufferPos
    {
        int row = 0; // 0-based line index
        int col = 0; // 0-based column (byte offset within the line)

        bool operator==(const BufferPos &o) const { return row == o.row && col == o.col; }
        bool operator!=(const BufferPos &o) const { return !(*this == o); }
        bool operator<(const BufferPos &o) const
        {
            return row < o.row || (row == o.row && col < o.col);
        }
        bool operator<=(const BufferPos &o) const { return *this == o || *this < o; }
        bool operator>(const BufferPos &o) const { return o < *this; }
        bool operator>=(const BufferPos &o) const { return o <= *this; }
    };

    // ─── O(1) Persistent Undo/Redo command ───────────────────────────────────

    struct EditCommand
    {
        TextSnapshot prevSnapshot;
        TextSnapshot nextSnapshot;
        BufferPos cursorBefore;
        BufferPos cursorAfter;
        int changeStartRow = 0;
        int changeOldLineCount = 1;
        int changeNewLineCount = 1;
        BufferEditDelta forwardDelta;
    };

    // ─── Text Buffer ─────────────────────────────────────────────────────────

    class TextBuffer
    {
    public:
        TextBuffer() = default;

        // ── Immutable Snapshot Access (Thread-Safe) ─────────────────────
        TextSnapshot snapshot() const { return snapshot_; }

        // ── Change Listeners ────────────────────────────────────────────
        int addChangeListener(BufferChangeListener listener)
        {
            int id = nextListenerId_++;
            changeListeners_[id] = std::move(listener);
            return id;
        }

        void removeChangeListener(int id)
        {
            changeListeners_.erase(id);
        }

        int addEditDeltaListener(BufferEditDeltaListener listener)
        {
            int id = nextDeltaListenerId_++;
            deltaListeners_[id] = std::move(listener);
            return id;
        }

        void removeEditDeltaListener(int id)
        {
            deltaListeners_.erase(id);
        }

        uint32_t byteOffsetOf(int row, int col) const
        {
            return static_cast<uint32_t>(snapshot_.posToByte(row, col));
        }

        uint32_t utf16ToByteOffset(int row, int utf16Col) const
        {
            return static_cast<uint32_t>(snapshot_.utf16PosToByte(row, utf16Col));
        }

        std::pair<int, int> byteOffsetToUtf16(size_t byteOffset) const
        {
            return snapshot_.byteToUtf16Pos(byteOffset);
        }

        // ── File I/O ────────────────────────────────────────────────────

        bool loadFromFile(const std::string &path)
        {
            std::ifstream f(path, std::ios::binary);
            if (!f.is_open())
                return false;

            int oldTotal = lineCount();
            std::string normalized;
            std::string line;
            bool first = true;
            while (std::getline(f, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (!first)
                    normalized.push_back('\n');
                normalized.append(line);
                first = false;
            }

            snapshot_ = TextSnapshot::fromString(normalized, version_ + 1);
            filePath_ = path;
            modified_ = false;
            undoStack_.clear();
            redoStack_.clear();
            savedUndoSize_ = 0;
            notifyChange(0, oldTotal, lineCount());
            notifyDelta({0, 0, 0, 0, 0, 0, 0, 0, 0, true});
            return true;
        }

        void loadFromString(const std::string &content, const std::string &virtualPath)
        {
            int oldTotal = lineCount();
            std::string normalized;
            normalized.reserve(content.size());

            size_t start = 0;
            bool first = true;
            while (start <= content.size())
            {
                size_t nl = content.find('\n', start);
                if (nl == std::string::npos)
                {
                    if (start < content.size())
                    {
                        if (!first)
                            normalized.push_back('\n');
                        normalized.append(content, start, content.size() - start);
                    }
                    break;
                }
                size_t len = nl - start;
                if (len > 0 && content[start + len - 1] == '\r')
                    len--;
                if (!first)
                    normalized.push_back('\n');
                normalized.append(content, start, len);
                first = false;
                start = nl + 1;
                if (start == content.size())
                    break;
            }

            snapshot_ = TextSnapshot::fromString(normalized, version_ + 1);
            filePath_ = virtualPath;
            modified_ = false;
            undoStack_.clear();
            redoStack_.clear();
            savedUndoSize_ = 0;
            notifyChange(0, oldTotal, lineCount());
            notifyDelta({0, 0, 0, 0, 0, 0, 0, 0, 0, true});
        }

        bool saveToFile(const std::string &path = "") const
        {
            return saveSnapshotToFile(snapshot_, path.empty() ? filePath_ : path);
        }

        static bool saveSnapshotToFile(const TextSnapshot &snap, const std::string &savePath)
        {
            if (savePath.empty())
                return false;

            std::ofstream f(savePath, std::ios::binary);
            if (!f.is_open())
                return false;

            snap.forEachChunk([&f](std::string_view chunk)
                              { f.write(chunk.data(), static_cast<std::streamsize>(chunk.size())); });
            return f.good();
        }

        void markSaved()
        {
            modified_ = false;
            savedUndoSize_ = undoStack_.size();
        }

        // ── Line access ─────────────────────────────────────────────────

        int lineCount() const { return snapshot_.lineCount(); }

        std::string getLine(int row) const
        {
            return snapshot_.getLine(row);
        }

        int lineLength(int row) const
        {
            return snapshot_.lineLength(row);
        }

        std::vector<std::string> lines() const
        {
            int count = lineCount();
            std::vector<std::string> result;
            result.reserve(static_cast<size_t>(count));
            for (int i = 0; i < count; ++i)
                result.push_back(getLine(i));
            return result;
        }

        // ── Character editing ───────────────────────────────────────────

        void insertChar(BufferPos pos, char ch)
        {
            insertText(pos, std::string(1, ch));
        }

        void insertText(BufferPos pos, const std::string &text)
        {
            if (text.empty())
                return;

            clampPos(pos);
            BufferPos endPos = calcEndPos(pos, text);
            uint32_t startByte = byteOffsetOf(pos.row, pos.col);
            uint32_t newEndByte = startByte + static_cast<uint32_t>(text.size());

            int insertedNewlines = countNewlines(text);
            TextSnapshot prev = snapshot_;
            TextSnapshot next = prev.insertBytes(startByte, text, version_ + 1);

            BufferEditDelta delta{
                startByte, startByte, newEndByte,
                pos.row, pos.col, pos.row, pos.col,
                endPos.row, endPos.col, false};

            EditCommand cmd;
            cmd.prevSnapshot = prev;
            cmd.nextSnapshot = next;
            cmd.cursorBefore = pos;
            cmd.cursorAfter = endPos;
            cmd.changeStartRow = pos.row;
            cmd.changeOldLineCount = 1;
            cmd.changeNewLineCount = 1 + insertedNewlines;
            cmd.forwardDelta = delta;

            snapshot_ = std::move(next);
            pushUndo(std::move(cmd));
            modified_ = true;

            notifyChange(pos.row, 1, 1 + insertedNewlines);
            notifyDelta(delta);
        }

        void deleteCharBefore(BufferPos pos)
        {
            clampPos(pos);
            if (pos.col > 0)
            {
                BufferPos from = {pos.row, pos.col - 1};
                deleteRange(from, pos);
            }
            else if (pos.row > 0)
            {
                BufferPos from = {pos.row - 1, lineLength(pos.row - 1)};
                deleteRange(from, pos);
            }
        }

        void deleteCharAt(BufferPos pos)
        {
            clampPos(pos);
            if (pos.col < lineLength(pos.row))
            {
                BufferPos to = {pos.row, pos.col + 1};
                deleteRange(pos, to);
            }
            else if (pos.row + 1 < lineCount())
            {
                BufferPos to = {pos.row + 1, 0};
                deleteRange(pos, to);
            }
        }

        void deleteRange(BufferPos from, BufferPos to)
        {
            clampPos(from);
            clampPos(to);
            if (to < from)
                std::swap(from, to);
            if (from == to)
                return;

            uint32_t startByte = byteOffsetOf(from.row, from.col);
            uint32_t oldEndByte = byteOffsetOf(to.row, to.col);
            int oldLineSpan = to.row - from.row + 1;

            TextSnapshot prev = snapshot_;
            TextSnapshot next = prev.deleteBytes(startByte, oldEndByte, version_ + 1);

            BufferEditDelta delta{
                startByte, oldEndByte, startByte,
                from.row, from.col, to.row, to.col,
                from.row, from.col, false};

            EditCommand cmd;
            cmd.prevSnapshot = prev;
            cmd.nextSnapshot = next;
            cmd.cursorBefore = to;
            cmd.cursorAfter = from;
            cmd.changeStartRow = from.row;
            cmd.changeOldLineCount = oldLineSpan;
            cmd.changeNewLineCount = 1;
            cmd.forwardDelta = delta;

            snapshot_ = std::move(next);
            pushUndo(std::move(cmd));
            modified_ = true;

            notifyChange(from.row, oldLineSpan, 1);
            notifyDelta(delta);
        }

        void insertNewline(BufferPos pos)
        {
            insertText(pos, "\n");
        }

        void deleteLine(int row)
        {
            if (row < 0 || row >= lineCount())
                return;

            if (lineCount() == 1)
            {
                deleteRange({0, 0}, {0, lineLength(0)});
                return;
            }

            BufferPos from, to;
            if (row + 1 < lineCount())
            {
                from = {row, 0};
                to = {row + 1, 0};
            }
            else
            {
                from = {row - 1, lineLength(row - 1)};
                to = {row, lineLength(row)};
            }
            deleteRange(from, to);
        }

        void replaceRange(BufferPos from, BufferPos to, const std::string &newText)
        {
            clampPos(from);
            clampPos(to);
            if (to < from)
                std::swap(from, to);
            if (from == to && newText.empty())
                return;

            uint32_t startByte = byteOffsetOf(from.row, from.col);
            uint32_t oldEndByte = byteOffsetOf(to.row, to.col);
            uint32_t newEndByte = startByte + static_cast<uint32_t>(newText.size());
            BufferPos newEnd = calcEndPos(from, newText);

            int oldLineSpan = to.row - from.row + 1;
            int newLineSpan = 1 + countNewlines(newText);

            TextSnapshot prev = snapshot_;
            TextSnapshot mid = (startByte < oldEndByte)
                                   ? prev.deleteBytes(startByte, oldEndByte, version_ + 1)
                                   : prev;
            TextSnapshot next = newText.empty()
                                    ? mid
                                    : mid.insertBytes(startByte, newText, version_ + 1);

            BufferEditDelta delta{
                startByte, oldEndByte, newEndByte,
                from.row, from.col, to.row, to.col,
                newEnd.row, newEnd.col, false};

            EditCommand cmd;
            cmd.prevSnapshot = prev;
            cmd.nextSnapshot = next;
            cmd.cursorBefore = to;
            cmd.cursorAfter = newEnd;
            cmd.changeStartRow = from.row;
            cmd.changeOldLineCount = oldLineSpan;
            cmd.changeNewLineCount = newLineSpan;
            cmd.forwardDelta = delta;

            snapshot_ = std::move(next);
            pushUndo(std::move(cmd));
            modified_ = true;

            notifyChange(from.row, oldLineSpan, newLineSpan);
            notifyDelta(delta);
        }

        // ── O(1) Undo / Redo ────────────────────────────────────────────

        bool canUndo() const { return !undoStack_.empty(); }
        bool canRedo() const { return !redoStack_.empty(); }

        BufferPos undo()
        {
            if (undoStack_.empty())
                return {0, 0};

            EditCommand cmd = std::move(undoStack_.back());
            undoStack_.pop_back();

            snapshot_ = TextSnapshot(cmd.prevSnapshot.root(), version_ + 1);
            redoStack_.push_back(cmd);
            modified_ = (undoStack_.size() != savedUndoSize_);

            notifyChange(cmd.changeStartRow, cmd.changeNewLineCount, cmd.changeOldLineCount);
            BufferEditDelta inv{
                cmd.forwardDelta.startByte,
                cmd.forwardDelta.newEndByte,
                cmd.forwardDelta.oldEndByte,
                cmd.forwardDelta.startRow,
                cmd.forwardDelta.startCol,
                cmd.forwardDelta.newEndRow,
                cmd.forwardDelta.newEndCol,
                cmd.forwardDelta.oldEndRow,
                cmd.forwardDelta.oldEndCol,
                false};
            notifyDelta(inv);

            return cmd.cursorBefore;
        }

        BufferPos redo()
        {
            if (redoStack_.empty())
                return {0, 0};

            EditCommand cmd = std::move(redoStack_.back());
            redoStack_.pop_back();

            snapshot_ = TextSnapshot(cmd.nextSnapshot.root(), version_ + 1);
            undoStack_.push_back(cmd);
            modified_ = (undoStack_.size() != savedUndoSize_);

            notifyChange(cmd.changeStartRow, cmd.changeOldLineCount, cmd.changeNewLineCount);
            notifyDelta(cmd.forwardDelta);

            return cmd.cursorAfter;
        }

        // ── Text extraction ─────────────────────────────────────────────

        std::string extractText(BufferPos from, BufferPos to) const
        {
            clampPosConst(from);
            clampPosConst(to);
            if (to < from)
                std::swap(from, to);

            size_t startByte = snapshot_.posToByte(from.row, from.col);
            size_t endByte = snapshot_.posToByte(to.row, to.col);
            return snapshot_.extractByteRange(startByte, endByte);
        }

        std::string getText() const
        {
            return snapshot_.getText();
        }

        // ── Word navigation helpers ─────────────────────────────────────

        static int charClass(char ch)
        {
            if (ch == ' ' || ch == '\t')
                return 0;
            if (isWordChar(ch))
                return 1;
            return 2;
        }

        BufferPos wordStart(BufferPos pos) const
        {
            clampPosConst(pos);
            if (pos.col == 0)
            {
                if (pos.row > 0)
                    return {pos.row - 1, lineLength(pos.row - 1)};
                return pos;
            }

            std::string line = getLine(pos.row);
            int c = std::min(pos.col, static_cast<int>(line.size()));

            while (c > 0 && charClass(line[c - 1]) == 0)
                c--;

            if (c > 0)
            {
                int cls = charClass(line[c - 1]);
                while (c > 0 && charClass(line[c - 1]) == cls)
                    c--;
            }

            return {pos.row, c};
        }

        BufferPos wordEnd(BufferPos pos) const
        {
            clampPosConst(pos);
            std::string line = getLine(pos.row);
            int len = static_cast<int>(line.size());
            int c = pos.col;

            if (c >= len)
            {
                if (pos.row + 1 < lineCount())
                    return {pos.row + 1, 0};
                return pos;
            }

            while (c < len && charClass(line[c]) == 0)
                c++;

            if (c < len)
            {
                int cls = charClass(line[c]);
                while (c < len && charClass(line[c]) == cls)
                    c++;
            }

            return {pos.row, c};
        }

        // ── Indentation helpers ─────────────────────────────────────────

        int getIndentLevel(int row) const
        {
            if (row < 0 || row >= lineCount())
                return 0;
            std::string line = getLine(row);
            int indent = 0;
            for (char ch : line)
            {
                if (ch == ' ')
                    indent++;
                else if (ch == '\t')
                    indent += tabSize_;
                else
                    break;
            }
            return indent;
        }

        std::string makeIndent(int spaces) const
        {
            return std::string(spaces, ' ');
        }

        bool lineEndsWithColon(int row) const
        {
            if (row < 0 || row >= lineCount())
                return false;
            std::string line = getLine(row);
            for (int i = static_cast<int>(line.size()) - 1; i >= 0; i--)
            {
                if (line[i] == ' ' || line[i] == '\t')
                    continue;
                return line[i] == ':';
            }
            return false;
        }

        // ── Properties ──────────────────────────────────────────────────

        bool isModified() const { return modified_; }
        uint64_t version() const { return version_; }
        const std::string &filePath() const { return filePath_; }
        void setFilePath(const std::string &path) { filePath_ = path; }
        int tabSize() const { return tabSize_; }
        void setTabSize(int size) { tabSize_ = size; }

        std::string fileName() const
        {
            if (filePath_.empty())
                return "Untitled";
            return std::filesystem::path(filePath_).filename().string();
        }

    private:
        TextSnapshot snapshot_;
        std::string filePath_;
        bool modified_ = false;
        int tabSize_ = 4;

        std::vector<EditCommand> undoStack_;
        std::vector<EditCommand> redoStack_;
        size_t savedUndoSize_ = 0;
        uint64_t version_ = 0;

        int nextListenerId_ = 1;
        std::unordered_map<int, BufferChangeListener> changeListeners_;
        int nextDeltaListenerId_ = 1;
        std::unordered_map<int, BufferEditDeltaListener> deltaListeners_;

        void notifyDelta(const BufferEditDelta &delta)
        {
            auto copy = deltaListeners_;
            for (const auto &[id, fn] : copy)
            {
                if (fn)
                    fn(delta);
            }
        }

        void notifyChange(int startRow, int oldLineCount, int newLineCount)
        {
            version_++;
            auto listenersCopy = changeListeners_;
            for (const auto &[id, fn] : listenersCopy)
            {
                if (fn)
                    fn(startRow, oldLineCount, newLineCount);
            }
        }

        static int countNewlines(const std::string &text)
        {
            int count = 0;
            for (char ch : text)
            {
                if (ch == '\n')
                    ++count;
            }
            return count;
        }

        BufferPos calcEndPos(BufferPos start, const std::string &text) const
        {
            int row = start.row;
            int col = start.col;
            for (char ch : text)
            {
                if (ch == '\n')
                {
                    row++;
                    col = 0;
                }
                else
                {
                    col++;
                }
            }
            return {row, col};
        }

        void clampPos(BufferPos &pos) const
        {
            clampPosConst(pos);
        }

        void clampPosConst(BufferPos &pos) const
        {
            int count = lineCount();
            if (pos.row < 0)
                pos.row = 0;
            if (pos.row >= count)
                pos.row = count - 1;
            int len = lineLength(pos.row);
            if (pos.col < 0)
                pos.col = 0;
            if (pos.col > len)
                pos.col = len;
        }

        void pushUndo(EditCommand cmd)
        {
            if (undoStack_.size() < savedUndoSize_)
                savedUndoSize_ = std::numeric_limits<size_t>::max();
            undoStack_.push_back(std::move(cmd));
            redoStack_.clear();
        }

        static bool isWordChar(char ch)
        {
            return (ch >= 'a' && ch <= 'z') ||
                   (ch >= 'A' && ch <= 'Z') ||
                   (ch >= '0' && ch <= '9') ||
                   ch == '_';
        }
    };

} // namespace xterm
