#pragma once

// =============================================================================
// sum_tree.hpp — Persistent Copy-on-Write SumTree / Rope for TextBuffer
// =============================================================================
// Immutable, reference-counted (std::shared_ptr<const Node>) balanced binary
// rope with ~512-byte UTF-8-aligned leaf chunks and cached multi-metric
// summaries { byteLen, lineCount, utf16Len } in every node.
//
// Properties:
//   - TextSnapshot is a lightweight immutable handle (shared_ptr + version)
//     safe to pass across threads with zero mutexes and zero copies.
//   - O(log N) insert, delete, line lookup, (row, col) <-> byteOffset,
//     and (row, utf16Col) <-> byteOffset.
//   - O(log N) chunkAtByte() for zero-copy Tree-sitter TSInput streaming.
//   - O(1) Undo/Redo by storing previous root snapshots.
// =============================================================================

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace xterm
{
    struct TextSummary
    {
        size_t byteLen = 0;   // Total UTF-8 bytes in subtree
        size_t lineCount = 0; // Number of '\n' bytes in subtree
        size_t utf16Len = 0;  // Total UTF-16 code units in subtree

        TextSummary operator+(const TextSummary &o) const
        {
            return {
                byteLen + o.byteLen,
                lineCount + o.lineCount,
                utf16Len + o.utf16Len};
        }

        static TextSummary fromText(std::string_view sv)
        {
            TextSummary s;
            s.byteLen = sv.size();
            for (unsigned char b : sv)
            {
                if (b == '\n')
                {
                    s.lineCount++;
                    s.utf16Len++;
                }
                else if ((b & 0xC0) != 0x80)
                {
                    // Leading byte (ASCII or multi-byte start)
                    s.utf16Len += (b >= 0xF0) ? 2 : 1;
                }
            }
            return s;
        }
    };

    struct SumTreeNode
    {
        static constexpr size_t kMaxLeafBytes = 512;

        std::shared_ptr<const SumTreeNode> left;
        std::shared_ptr<const SumTreeNode> right;
        std::string text; // Non-empty only in leaf nodes
        TextSummary summary;
        uint8_t height = 1;

        bool isLeaf() const { return !left && !right; }

        static std::shared_ptr<const SumTreeNode> makeLeaf(std::string s)
        {
            auto n = std::make_shared<SumTreeNode>();
            n->summary = TextSummary::fromText(s);
            n->text = std::move(s);
            n->height = 1;
            return n;
        }

        static std::shared_ptr<const SumTreeNode> makeBranch(
            std::shared_ptr<const SumTreeNode> l,
            std::shared_ptr<const SumTreeNode> r)
        {
            if (!l)
                return r;
            if (!r)
                return l;
            auto n = std::make_shared<SumTreeNode>();
            n->left = std::move(l);
            n->right = std::move(r);
            n->summary = n->left->summary + n->right->summary;
            n->height = static_cast<uint8_t>(
                std::max(n->left->height, n->right->height) + 1);
            return n;
        }
    };

    namespace sum_tree_detail
    {
        using NodePtr = std::shared_ptr<const SumTreeNode>;

        inline int heightOf(const NodePtr &n)
        {
            return n ? static_cast<int>(n->height) : 0;
        }

        inline int balanceFactor(const NodePtr &n)
        {
            return n ? heightOf(n->left) - heightOf(n->right) : 0;
        }

        inline NodePtr rotateRight(const NodePtr &y)
        {
            auto x = y->left;
            auto t2 = x->right;
            return SumTreeNode::makeBranch(
                x->left,
                SumTreeNode::makeBranch(t2, y->right));
        }

        inline NodePtr rotateLeft(const NodePtr &x)
        {
            auto y = x->right;
            auto t2 = y->left;
            return SumTreeNode::makeBranch(
                SumTreeNode::makeBranch(x->left, t2),
                y->right);
        }

        inline NodePtr balance(const NodePtr &n)
        {
            if (!n || n->isLeaf())
                return n;
            int bf = balanceFactor(n);
            if (bf > 1)
            {
                if (balanceFactor(n->left) < 0)
                {
                    return rotateRight(
                        SumTreeNode::makeBranch(rotateLeft(n->left), n->right));
                }
                return rotateRight(n);
            }
            if (bf < -1)
            {
                if (balanceFactor(n->right) > 0)
                {
                    return rotateLeft(
                        SumTreeNode::makeBranch(n->left, rotateRight(n->right)));
                }
                return rotateLeft(n);
            }
            return n;
        }

        // Concatenate two balanced trees, coalescing small adjacent leaves at the seam.
        inline NodePtr concat(const NodePtr &a, const NodePtr &b)
        {
            if (!a || a->summary.byteLen == 0)
                return b;
            if (!b || b->summary.byteLen == 0)
                return a;

            if (a->isLeaf() && b->isLeaf() &&
                a->text.size() + b->text.size() <= SumTreeNode::kMaxLeafBytes)
            {
                std::string merged;
                merged.reserve(a->text.size() + b->text.size());
                merged.append(a->text);
                merged.append(b->text);
                return SumTreeNode::makeLeaf(std::move(merged));
            }

            int ha = heightOf(a);
            int hb = heightOf(b);

            if (ha > hb + 1)
            {
                return balance(SumTreeNode::makeBranch(a->left, concat(a->right, b)));
            }
            if (hb > ha + 1)
            {
                return balance(SumTreeNode::makeBranch(concat(a, b->left), b->right));
            }
            return SumTreeNode::makeBranch(a, b);
        }

        // Split tree into [0, byteOffset) and [byteOffset, end).
        inline std::pair<NodePtr, NodePtr> split(const NodePtr &n, size_t byteOffset)
        {
            if (!n || byteOffset == 0)
                return {nullptr, n};
            if (byteOffset >= n->summary.byteLen)
                return {n, nullptr};

            if (n->isLeaf())
            {
                return {
                    SumTreeNode::makeLeaf(n->text.substr(0, byteOffset)),
                    SumTreeNode::makeLeaf(n->text.substr(byteOffset))};
            }

            size_t leftBytes = n->left->summary.byteLen;
            if (byteOffset < leftBytes)
            {
                auto [ll, lr] = split(n->left, byteOffset);
                return {ll, concat(lr, n->right)};
            }
            if (byteOffset > leftBytes)
            {
                auto [rl, rr] = split(n->right, byteOffset - leftBytes);
                return {concat(n->left, rl), rr};
            }
            return {n->left, n->right};
        }

        // Build balanced tree from a UTF-8 string view, respecting UTF-8 boundaries.
        inline NodePtr fromString(std::string_view sv)
        {
            if (sv.empty())
                return nullptr;

            std::vector<NodePtr> leaves;
            size_t pos = 0;
            while (pos < sv.size())
            {
                size_t end = std::min(pos + SumTreeNode::kMaxLeafBytes, sv.size());
                // Avoid splitting inside a multi-byte UTF-8 character if possible
                if (end < sv.size())
                {
                    size_t adjusted = end;
                    while (adjusted > pos &&
                           (static_cast<unsigned char>(sv[adjusted]) & 0xC0) == 0x80)
                    {
                        --adjusted;
                    }
                    if (adjusted > pos)
                        end = adjusted;
                }
                leaves.push_back(
                    SumTreeNode::makeLeaf(std::string(sv.substr(pos, end - pos))));
                pos = end;
            }

            // Bottom-up balanced reduction
            while (leaves.size() > 1)
            {
                std::vector<NodePtr> next;
                next.reserve((leaves.size() + 1) / 2);
                for (size_t i = 0; i < leaves.size(); i += 2)
                {
                    if (i + 1 < leaves.size())
                        next.push_back(SumTreeNode::makeBranch(leaves[i], leaves[i + 1]));
                    else
                        next.push_back(leaves[i]);
                }
                leaves = std::move(next);
            }
            return leaves[0];
        }

        // Find the byte offset immediately after the k-th '\n' (1-based: k >= 1).
        // Precondition: k <= n->summary.lineCount.
        inline size_t byteAfterNewline(const NodePtr &n, size_t k, size_t *utf16Out = nullptr)
        {
            if (utf16Out)
                *utf16Out = 0;
            if (!n || k == 0)
                return 0;

            NodePtr cur = n;
            size_t byteAcc = 0;
            size_t utf16Acc = 0;
            size_t rem = k;

            while (cur && !cur->isLeaf())
            {
                if (cur->left->summary.lineCount >= rem)
                {
                    cur = cur->left;
                }
                else
                {
                    rem -= cur->left->summary.lineCount;
                    byteAcc += cur->left->summary.byteLen;
                    utf16Acc += cur->left->summary.utf16Len;
                    cur = cur->right;
                }
            }

            if (cur)
            {
                for (size_t i = 0; i < cur->text.size(); ++i)
                {
                    unsigned char b = static_cast<unsigned char>(cur->text[i]);
                    if ((b & 0xC0) != 0x80)
                        utf16Acc += (b >= 0xF0) ? 2 : 1;
                    if (b == '\n')
                    {
                        --rem;
                        if (rem == 0)
                        {
                            if (utf16Out)
                                *utf16Out = utf16Acc;
                            return byteAcc + i + 1;
                        }
                    }
                }
            }

            if (utf16Out)
                *utf16Out = utf16Acc;
            return byteAcc;
        }
    } // namespace sum_tree_detail

    // ─── Immutable Thread-Safe TextSnapshot ──────────────────────────────────

    class TextSnapshot
    {
    public:
        using NodePtr = std::shared_ptr<const SumTreeNode>;

        TextSnapshot() = default;
        TextSnapshot(NodePtr root, uint64_t version)
            : root_(std::move(root)), version_(version) {}

        static TextSnapshot fromString(std::string_view sv, uint64_t version = 0)
        {
            return TextSnapshot(sum_tree_detail::fromString(sv), version);
        }

        const NodePtr &root() const { return root_; }
        uint64_t version() const { return version_; }

        TextSummary summary() const
        {
            return root_ ? root_->summary : TextSummary{};
        }

        size_t byteLength() const { return root_ ? root_->summary.byteLen : 0; }
        int lineCount() const
        {
            return root_ ? static_cast<int>(root_->summary.lineCount + 1) : 1;
        }
        size_t utf16Length() const { return root_ ? root_->summary.utf16Len : 0; }

        // Byte range [startByte, endByte) of 0-based `row` (excluding '\n').
        std::pair<size_t, size_t> lineByteRange(int row) const
        {
            int total = lineCount();
            if (row < 0)
                row = 0;
            if (row >= total)
                row = total - 1;

            size_t startByte = (row == 0)
                                   ? 0
                                   : sum_tree_detail::byteAfterNewline(root_, static_cast<size_t>(row));
            size_t endByte = (row + 1 >= total)
                                 ? byteLength()
                                 : sum_tree_detail::byteAfterNewline(root_, static_cast<size_t>(row + 1)) - 1;
            return {startByte, endByte};
        }

        int lineLength(int row) const
        {
            if (row < 0 || row >= lineCount())
                return 0;
            auto [s, e] = lineByteRange(row);
            return static_cast<int>(e - s);
        }

        std::string getLine(int row) const
        {
            if (row < 0 || row >= lineCount())
                return {};
            auto [s, e] = lineByteRange(row);
            return extractByteRange(s, e);
        }

        // Convert (row, col) where col is byte offset within line -> document byte offset.
        size_t posToByte(int row, int col) const
        {
            int total = lineCount();
            if (row < 0)
                return 0;
            if (row >= total)
                return byteLength();
            auto [s, e] = lineByteRange(row);
            size_t lineLen = e - s;
            size_t clampedCol = (col <= 0) ? 0 : std::min(static_cast<size_t>(col), lineLen);
            return s + clampedCol;
        }

        // Convert document byte offset -> (row, col).
        std::pair<int, int> byteToPos(size_t byteOffset) const
        {
            size_t totalBytes = byteLength();
            if (byteOffset > totalBytes)
                byteOffset = totalBytes;
            if (!root_ || byteOffset == 0)
                return {0, 0};

            // Count '\n' in [0, byteOffset)
            NodePtr cur = root_;
            size_t rem = byteOffset;
            size_t newlines = 0;
            while (cur && !cur->isLeaf())
            {
                if (rem <= cur->left->summary.byteLen)
                {
                    cur = cur->left;
                }
                else
                {
                    newlines += cur->left->summary.lineCount;
                    rem -= cur->left->summary.byteLen;
                    cur = cur->right;
                }
            }
            if (cur)
            {
                for (size_t i = 0; i < rem && i < cur->text.size(); ++i)
                {
                    if (cur->text[i] == '\n')
                        ++newlines;
                }
            }

            int row = static_cast<int>(newlines);
            size_t lineStart = (row == 0)
                                   ? 0
                                   : sum_tree_detail::byteAfterNewline(root_, static_cast<size_t>(row));
            return {row, static_cast<int>(byteOffset - lineStart)};
        }

        // Convert (row, utf16Col) -> document byte offset in O(log N).
        size_t utf16PosToByte(int row, int utf16Col) const
        {
            int total = lineCount();
            if (row < 0)
                return 0;
            if (row >= total)
                return byteLength();

            size_t lineStartUtf16 = 0;
            size_t lineStartByte = (row == 0)
                                       ? 0
                                       : sum_tree_detail::byteAfterNewline(root_, static_cast<size_t>(row), &lineStartUtf16);
            if (utf16Col <= 0)
                return lineStartByte;

            size_t lineEndByte = (row + 1 >= total)
                                     ? byteLength()
                                     : sum_tree_detail::byteAfterNewline(root_, static_cast<size_t>(row + 1)) - 1;

            size_t targetUtf16 = lineStartUtf16 + static_cast<size_t>(utf16Col);
            if (!root_ || targetUtf16 >= root_->summary.utf16Len)
                return lineEndByte;

            NodePtr cur = root_;
            size_t byteAcc = 0;
            size_t remUtf16 = targetUtf16;
            while (cur && !cur->isLeaf())
            {
                if (cur->left->summary.utf16Len >= remUtf16)
                {
                    cur = cur->left;
                }
                else
                {
                    remUtf16 -= cur->left->summary.utf16Len;
                    byteAcc += cur->left->summary.byteLen;
                    cur = cur->right;
                }
            }

            if (cur)
            {
                size_t u16 = 0;
                for (size_t i = 0; i < cur->text.size(); ++i)
                {
                    unsigned char b = static_cast<unsigned char>(cur->text[i]);
                    if ((b & 0xC0) != 0x80)
                    {
                        if (u16 >= remUtf16)
                            return std::min(byteAcc + i, lineEndByte);
                        u16 += (b >= 0xF0) ? 2 : 1;
                    }
                }
                return std::min(byteAcc + cur->text.size(), lineEndByte);
            }
            return std::min(byteAcc, lineEndByte);
        }

        // Convert document byte offset -> (row, utf16Col) in O(log N).
        std::pair<int, int> byteToUtf16Pos(size_t byteOffset) const
        {
            auto [row, _] = byteToPos(byteOffset);
            size_t lineStartUtf16 = 0;
            if (row > 0)
                sum_tree_detail::byteAfterNewline(root_, static_cast<size_t>(row), &lineStartUtf16);

            size_t targetUtf16 = utf16AtByte(byteOffset);
            return {row, static_cast<int>(targetUtf16 - lineStartUtf16)};
        }

        size_t utf16AtByte(size_t byteOffset) const
        {
            if (!root_ || byteOffset == 0)
                return 0;
            if (byteOffset >= byteLength())
                return utf16Length();

            NodePtr cur = root_;
            size_t rem = byteOffset;
            size_t u16Acc = 0;
            while (cur && !cur->isLeaf())
            {
                if (rem <= cur->left->summary.byteLen)
                {
                    cur = cur->left;
                }
                else
                {
                    u16Acc += cur->left->summary.utf16Len;
                    rem -= cur->left->summary.byteLen;
                    cur = cur->right;
                }
            }
            if (cur)
            {
                for (size_t i = 0; i < rem && i < cur->text.size(); ++i)
                {
                    unsigned char b = static_cast<unsigned char>(cur->text[i]);
                    if ((b & 0xC0) != 0x80)
                        u16Acc += (b >= 0xF0) ? 2 : 1;
                }
            }
            return u16Acc;
        }

        // Extract [startByte, endByte) as a contiguous std::string.
        std::string extractByteRange(size_t startByte, size_t endByte) const
        {
            if (!root_ || startByte >= endByte || startByte >= byteLength())
                return {};
            endByte = std::min(endByte, byteLength());
            std::string out;
            out.reserve(endByte - startByte);
            collectRange(root_, 0, startByte, endByte, out);
            return out;
        }

        std::string getText() const
        {
            return extractByteRange(0, byteLength());
        }

        // Return a contiguous slice starting at `byteIndex` inside the leaf
        // containing `byteIndex` in O(log N) time. Used by Tree-sitter TSInput.
        // Returns {nullptr, 0} if byteIndex >= byteLength().
        std::pair<const char *, uint32_t> chunkAtByte(size_t byteIndex) const
        {
            if (!root_ || byteIndex >= root_->summary.byteLen)
                return {nullptr, 0};

            NodePtr cur = root_;
            size_t rem = byteIndex;
            while (cur && !cur->isLeaf())
            {
                if (rem < cur->left->summary.byteLen)
                {
                    cur = cur->left;
                }
                else
                {
                    rem -= cur->left->summary.byteLen;
                    cur = cur->right;
                }
            }

            if (!cur || rem >= cur->text.size())
                return {nullptr, 0};
            return {cur->text.data() + rem,
                    static_cast<uint32_t>(cur->text.size() - rem)};
        }

        // Functional persistent edits returning a new TextSnapshot.
        TextSnapshot insertBytes(size_t byteOffset, std::string_view text, uint64_t nextVersion) const
        {
            if (text.empty())
                return *this;
            auto [l, r] = sum_tree_detail::split(root_, byteOffset);
            auto mid = sum_tree_detail::fromString(text);
            auto newRoot = sum_tree_detail::concat(sum_tree_detail::concat(l, mid), r);
            return TextSnapshot(std::move(newRoot), nextVersion);
        }

        TextSnapshot deleteBytes(size_t startByte, size_t endByte, uint64_t nextVersion) const
        {
            if (startByte >= endByte || startByte >= byteLength())
                return *this;
            endByte = std::min(endByte, byteLength());
            auto [l, midR] = sum_tree_detail::split(root_, startByte);
            auto [_, r] = sum_tree_detail::split(midR, endByte - startByte);
            auto newRoot = sum_tree_detail::concat(l, r);
            return TextSnapshot(std::move(newRoot), nextVersion);
        }

        // Stream all chunks in order (for zero-copy file saving / hashing).
        template <typename Fn>
        void forEachChunk(Fn &&fn) const
        {
            if (root_)
                visitChunks(root_, fn);
        }

    private:
        NodePtr root_;
        uint64_t version_ = 0;

        static void collectRange(const NodePtr &n, size_t nodeStart,
                                 size_t startByte, size_t endByte, std::string &out)
        {
            size_t nodeEnd = nodeStart + n->summary.byteLen;
            if (nodeEnd <= startByte || nodeStart >= endByte)
                return;
            if (n->isLeaf())
            {
                size_t localStart = (startByte > nodeStart) ? (startByte - nodeStart) : 0;
                size_t localEnd = std::min(endByte - nodeStart, n->text.size());
                if (localEnd > localStart)
                    out.append(n->text, localStart, localEnd - localStart);
                return;
            }
            if (n->left)
                collectRange(n->left, nodeStart, startByte, endByte, out);
            if (n->right)
                collectRange(n->right, nodeStart + (n->left ? n->left->summary.byteLen : 0),
                             startByte, endByte, out);
        }

        template <typename Fn>
        static void visitChunks(const NodePtr &n, Fn &&fn)
        {
            if (n->isLeaf())
            {
                fn(std::string_view(n->text));
                return;
            }
            if (n->left)
                visitChunks(n->left, fn);
            if (n->right)
                visitChunks(n->right, fn);
        }
    };

} // namespace xterm
