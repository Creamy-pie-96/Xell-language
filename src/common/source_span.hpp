#pragma once

// =============================================================================
// SourceSpan & SourceMapTable — Source location tracking across modules
// =============================================================================

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace xell
{

    struct SourceSpan
    {
        uint32_t fileId = 0;
        int line = 0;
        int col = 0;
        int endLine = 0;
        int endCol = 0;

        bool isValid() const noexcept { return line > 0; }
    };

    struct SourceFileInfo
    {
        uint32_t fileId = 0;
        std::string filePath;
        std::string grammarId = "default";
    };

    class SourceMapTable
    {
    public:
        SourceMapTable()
        {
            // fileId 0 is reserved for unknown / REPL / inline snippets
            files_.push_back(SourceFileInfo{0, "<unknown>", "default"});
        }

        void clear()
        {
            std::lock_guard<std::mutex> lk(mtx_);
            files_.clear();
            pathToId_.clear();
            files_.push_back(SourceFileInfo{0, "<unknown>", "default"});
        }

        uint32_t registerFile(const std::string &filePath, const std::string &grammarId = "default")
        {
            std::lock_guard<std::mutex> lk(mtx_);
            std::string key = filePath + "|" + grammarId;
            auto it = pathToId_.find(key);
            if (it != pathToId_.end())
                return it->second;

            uint32_t id = static_cast<uint32_t>(files_.size());
            files_.push_back(SourceFileInfo{id, filePath, grammarId});
            pathToId_[key] = id;
            return id;
        }

        SourceFileInfo get(uint32_t fileId) const
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (fileId < files_.size())
                return files_[fileId];
            return files_[0];
        }

        std::string filePath(uint32_t fileId) const
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (fileId < files_.size())
                return files_[fileId].filePath;
            return "<unknown>";
        }

        std::string grammarId(uint32_t fileId) const
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (fileId < files_.size())
                return files_[fileId].grammarId;
            return "default";
        }

        std::string formatLocation(const SourceSpan &span) const
        {
            std::lock_guard<std::mutex> lk(mtx_);
            const std::string &path = (span.fileId < files_.size()) ? files_[span.fileId].filePath : files_[0].filePath;
            std::string out = path + ":" + std::to_string(span.line);
            if (span.col > 0)
                out += ":" + std::to_string(span.col);
            return out;
        }

    private:
        mutable std::mutex mtx_;
        std::vector<SourceFileInfo> files_;
        std::unordered_map<std::string, uint32_t> pathToId_;
    };

} // namespace xell
