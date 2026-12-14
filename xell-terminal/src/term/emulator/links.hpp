#pragma once

// =============================================================================
// term/emulator/links.hpp — OSC 8 hyperlink registry
// =============================================================================
// Cells store a small integer link id; this table maps ids to URIs.
// =============================================================================

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace xterm::term
{

    class LinkTable
    {
    public:
        /// Returns a non-zero id for (uri, explicit id param), or 0 if full.
        uint32_t intern(const std::string &uri, const std::string &idParam)
        {
            std::string key = idParam + '\x1f' + uri;
            auto it = byKey_.find(key);
            if (it != byKey_.end())
                return it->second;
            if (uris_.size() >= kMaxLinks)
                return 0;
            uris_.push_back(uri);
            uint32_t id = static_cast<uint32_t>(uris_.size()); // 1-based
            byKey_.emplace(std::move(key), id);
            return id;
        }

        /// URI for an id, or empty.
        const std::string &uri(uint32_t id) const
        {
            static const std::string empty;
            if (id == 0 || id > uris_.size())
                return empty;
            return uris_[id - 1];
        }

        void clear()
        {
            uris_.clear();
            byKey_.clear();
        }

    private:
        static constexpr size_t kMaxLinks = 65536;
        std::vector<std::string> uris_;
        std::unordered_map<std::string, uint32_t> byKey_;
    };

} // namespace xterm::term
