#pragma once

// =============================================================================
// term/grid/scrollback.hpp — Bounded history of lines that left the screen
// =============================================================================
// Lines are addressed two ways:
//   - local index  0..size()-1  (0 = oldest kept line)
//   - absolute id  = dropped() + local index
// Absolute ids never change for a given line while it is kept, so a viewport
// or selection pinned to an absolute id does not drift when new output arrives.
// =============================================================================

#include "line.hpp"
#include <cstdint>
#include <deque>

namespace xterm::term
{

    class Scrollback
    {
    public:
        explicit Scrollback(int capacity = 10000) : capacity_(capacity < 0 ? 0 : capacity) {}

        void push(Line &&line)
        {
            if (capacity_ == 0)
            {
                ++dropped_;
                return;
            }
            lines_.push_back(std::move(line));
            while (static_cast<int>(lines_.size()) > capacity_)
            {
                lines_.pop_front();
                ++dropped_;
            }
        }

        /// Remove and return the newest line (used when the screen grows taller).
        Line popNewest()
        {
            Line l = std::move(lines_.back());
            lines_.pop_back();
            return l;
        }

        void clear()
        {
            dropped_ += lines_.size();
            lines_.clear();
        }

        void setCapacity(int cap)
        {
            capacity_ = cap < 0 ? 0 : cap;
            while (static_cast<int>(lines_.size()) > capacity_)
            {
                lines_.pop_front();
                ++dropped_;
            }
        }

        int capacity() const { return capacity_; }
        int size() const { return static_cast<int>(lines_.size()); }
        bool empty() const { return lines_.empty(); }
        uint64_t dropped() const { return dropped_; }

        const Line &at(int localIndex) const { return lines_[static_cast<size_t>(localIndex)]; }
        Line &at(int localIndex) { return lines_[static_cast<size_t>(localIndex)]; }

        /// Direct access for reflow (which rebuilds the whole history).
        std::deque<Line> &raw() { return lines_; }

    private:
        std::deque<Line> lines_;
        int capacity_;
        uint64_t dropped_ = 0;
    };

} // namespace xterm::term
