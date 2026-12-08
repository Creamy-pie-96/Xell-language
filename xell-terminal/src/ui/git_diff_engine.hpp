#pragma once

// =============================================================================
// git_diff_engine.hpp — Fast live line-diff engine for side-by-side & gutter diff
// =============================================================================

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace xterm
{

    enum class DiffLineStatus
    {
        UNCHANGED,
        ADDED,
        MODIFIED,
        DELETED
    };

    struct LineDiffResult
    {
        std::unordered_map<int, DiffLineStatus> oldMarkers; // 1-based line -> DELETED / MODIFIED
        std::unordered_map<int, DiffLineStatus> newMarkers; // 1-based line -> ADDED / MODIFIED
        int addedCount = 0;
        int modifiedCount = 0;
        int deletedCount = 0;
    };

    namespace detail
    {
        enum class DiffOp
        {
            KEEP,
            DEL,
            INS
        };

        inline void emitDiffGroup(int oldStart, int delCount, int newStart, int insCount, LineDiffResult &res)
        {
            int paired = std::min(delCount, insCount);
            for (int k = 0; k < paired; ++k)
            {
                res.oldMarkers[oldStart + k + 1] = DiffLineStatus::MODIFIED;
                res.newMarkers[newStart + k + 1] = DiffLineStatus::MODIFIED;
                res.modifiedCount++;
            }
            for (int k = paired; k < delCount; ++k)
            {
                res.oldMarkers[oldStart + k + 1] = DiffLineStatus::DELETED;
                res.deletedCount++;
            }
            for (int k = paired; k < insCount; ++k)
            {
                res.newMarkers[newStart + k + 1] = DiffLineStatus::ADDED;
                res.addedCount++;
            }
        }
    } // namespace detail

    inline std::vector<std::string> splitLinesForDiff(const std::string &text)
    {
        std::vector<std::string> lines;
        if (text.empty())
            return lines;

        size_t start = 0;
        while (start <= text.size())
        {
            size_t nl = text.find('\n', start);
            if (nl == std::string::npos)
            {
                if (start < text.size())
                    lines.push_back(text.substr(start));
                break;
            }
            size_t len = nl - start;
            if (len > 0 && text[start + len - 1] == '\r')
                len--;
            lines.push_back(text.substr(start, len));
            start = nl + 1;
            if (start == text.size())
                break;
        }
        return lines;
    }

    inline LineDiffResult computeLiveDiff(const std::vector<std::string> &oldLines,
                                          const std::vector<std::string> &newLines)
    {
        LineDiffResult res;
        const int n = static_cast<int>(oldLines.size());
        const int m = static_cast<int>(newLines.size());

        // 1. Trim identical prefix & suffix in O(min(N, M))
        int prefix = 0;
        while (prefix < n && prefix < m && oldLines[prefix] == newLines[prefix])
            prefix++;

        int suffix = 0;
        while (suffix < (n - prefix) && suffix < (m - prefix) &&
               oldLines[n - 1 - suffix] == newLines[m - 1 - suffix])
            suffix++;

        const int midN = n - prefix - suffix;
        const int midM = m - prefix - suffix;
        if (midN == 0 && midM == 0)
            return res;

        if (midN == 0)
        {
            detail::emitDiffGroup(prefix, 0, prefix, midM, res);
            return res;
        }
        if (midM == 0)
        {
            detail::emitDiffGroup(prefix, midN, prefix, 0, res);
            return res;
        }

        // 2. Exact LCS DP for typical edit windows
        if (static_cast<long long>(midN) * static_cast<long long>(midM) <= 400000LL)
        {
            const int stride = midM + 1;
            std::vector<int> dp(static_cast<size_t>(midN + 1) * stride, 0);

            for (int i = midN - 1; i >= 0; --i)
            {
                for (int j = midM - 1; j >= 0; --j)
                {
                    if (oldLines[prefix + i] == newLines[prefix + j])
                        dp[i * stride + j] = 1 + dp[(i + 1) * stride + (j + 1)];
                    else
                        dp[i * stride + j] = std::max(dp[(i + 1) * stride + j], dp[i * stride + (j + 1)]);
                }
            }

            std::vector<detail::DiffOp> ops;
            ops.reserve(midN + midM);
            int i = 0, j = 0;
            while (i < midN && j < midM)
            {
                if (oldLines[prefix + i] == newLines[prefix + j])
                {
                    ops.push_back(detail::DiffOp::KEEP);
                    i++;
                    j++;
                }
                else if (dp[(i + 1) * stride + j] >= dp[i * stride + (j + 1)])
                {
                    ops.push_back(detail::DiffOp::DEL);
                    i++;
                }
                else
                {
                    ops.push_back(detail::DiffOp::INS);
                    j++;
                }
            }
            while (i < midN)
            {
                ops.push_back(detail::DiffOp::DEL);
                i++;
            }
            while (j < midM)
            {
                ops.push_back(detail::DiffOp::INS);
                j++;
            }

            int oldIdx = prefix;
            int newIdx = prefix;
            size_t k = 0;
            while (k < ops.size())
            {
                if (ops[k] == detail::DiffOp::KEEP)
                {
                    oldIdx++;
                    newIdx++;
                    k++;
                    continue;
                }
                int delCount = 0;
                int insCount = 0;
                while (k < ops.size() && ops[k] != detail::DiffOp::KEEP)
                {
                    if (ops[k] == detail::DiffOp::DEL)
                        delCount++;
                    else
                        insCount++;
                    k++;
                }
                detail::emitDiffGroup(oldIdx, delCount, newIdx, insCount, res);
                oldIdx += delCount;
                newIdx += insCount;
            }
            return res;
        }

        // 3. Unique-anchor (Patience) splitting for wide edit spans
        if (midN > 0 && midM > 0)
        {
            std::unordered_map<std::string, int> oldUnique;
            oldUnique.reserve(midN);
            for (int i = 0; i < midN; ++i)
            {
                auto it = oldUnique.find(oldLines[prefix + i]);
                if (it == oldUnique.end())
                    oldUnique.emplace(oldLines[prefix + i], i);
                else
                    it->second = -1;
            }

            std::unordered_map<std::string, int> newCount;
            newCount.reserve(midM);
            for (int j = 0; j < midM; ++j)
                newCount[newLines[prefix + j]]++;

            std::vector<std::pair<int, int>> anchors;
            int lastOld = -1;
            for (int j = 0; j < midM; ++j)
            {
                const std::string &s = newLines[prefix + j];
                if (newCount[s] != 1)
                    continue;
                auto it = oldUnique.find(s);
                if (it != oldUnique.end() && it->second > lastOld)
                {
                    anchors.emplace_back(it->second, j);
                    lastOld = it->second;
                }
            }

            if (!anchors.empty())
            {
                anchors.emplace_back(midN, midM);
                int prevO = 0, prevN = 0;
                for (const auto &anc : anchors)
                {
                    if (anc.first > prevO || anc.second > prevN)
                    {
                        std::vector<std::string> subO(oldLines.begin() + prefix + prevO,
                                                      oldLines.begin() + prefix + anc.first);
                        std::vector<std::string> subN(newLines.begin() + prefix + prevN,
                                                      newLines.begin() + prefix + anc.second);
                        auto subRes = computeLiveDiff(subO, subN);
                        for (const auto &kv : subRes.oldMarkers)
                            res.oldMarkers[prefix + prevO + kv.first] = kv.second;
                        for (const auto &kv : subRes.newMarkers)
                            res.newMarkers[prefix + prevN + kv.first] = kv.second;
                        res.addedCount += subRes.addedCount;
                        res.modifiedCount += subRes.modifiedCount;
                        res.deletedCount += subRes.deletedCount;
                    }
                    prevO = anc.first + 1;
                    prevN = anc.second + 1;
                }
                return res;
            }
        }

        // 4. O(N) hash-multiset fallback when no unique anchors exist
        std::unordered_map<std::string, int> newFreq;
        newFreq.reserve(midM);
        for (int j = 0; j < midM; ++j)
            newFreq[newLines[prefix + j]]++;

        std::unordered_map<std::string, int> oldFreq;
        oldFreq.reserve(midN);
        for (int i = 0; i < midN; ++i)
            oldFreq[oldLines[prefix + i]]++;

        int delCount = 0;
        for (int i = 0; i < midN; ++i)
        {
            auto it = newFreq.find(oldLines[prefix + i]);
            if (it != newFreq.end() && it->second > 0)
            {
                it->second--;
            }
            else
            {
                res.oldMarkers[prefix + i + 1] = DiffLineStatus::DELETED;
                delCount++;
            }
        }
        int insCount = 0;
        for (int j = 0; j < midM; ++j)
        {
            auto it = oldFreq.find(newLines[prefix + j]);
            if (it != oldFreq.end() && it->second > 0)
            {
                it->second--;
            }
            else
            {
                res.newMarkers[prefix + j + 1] = DiffLineStatus::ADDED;
                insCount++;
            }
        }
        res.deletedCount = delCount;
        res.addedCount = insCount;
        return res;
    }

} // namespace xterm
