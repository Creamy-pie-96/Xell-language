#include "pet_navigator.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <utility>

namespace xell::pets
{
    void PetNavigator::setSurfaces(const xterm::SurfaceRect *rects, std::size_t count, float viewportW, float viewportH)
    {
        surfaces_.clear();
        surfaces_.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto &r = rects[i];
            NavSurface s;
            s.id = static_cast<SurfaceId>(r.id);
            s.x = static_cast<float>(r.x);
            s.y = static_cast<float>(r.y);
            s.w = static_cast<float>(r.w);
            s.h = static_cast<float>(r.h);
            s.kind = r.kind;
            surfaces_.push_back(s);
        }
        vw_ = std::max(64.0f, viewportW);
        vh_ = std::max(64.0f, viewportH);
    }

    int PetNavigator::indexOf(SurfaceId id) const
    {
        for (std::size_t i = 0; i < surfaces_.size(); ++i)
            if (surfaces_[i].id == id)
                return static_cast<int>(i);
        return -1;
    }

    const NavSurface *PetNavigator::find(SurfaceId id) const
    {
        const int i = indexOf(id);
        return i >= 0 ? &surfaces_[static_cast<std::size_t>(i)] : nullptr;
    }

    float PetNavigator::clampX(const NavSurface &s, float x, float margin)
    {
        const float m = std::min(margin, s.w * 0.25f);
        return std::clamp(x, s.x + m, std::max(s.x + m, s.right() - m));
    }

    bool PetNavigator::reachable(const NavSurface &a, const NavSurface &b, const JumpAbility &j) const
    {
        if (b.w < 24.0f)
            return false;
        const float gap = std::max(0.0f, std::max(b.x - a.right(), a.x - b.right()));
        const float rise = a.y - b.y; // positive = target is higher
        return gap <= j.maxGap && rise <= j.maxRise;
    }

    bool PetNavigator::planRoute(SurfaceId from, SurfaceId to, const JumpAbility &j, std::vector<SurfaceId> &out) const
    {
        out.clear();
        const int start = indexOf(from), goal = indexOf(to);
        if (start < 0 || goal < 0)
            return false;
        if (start == goal)
        {
            out.push_back(from);
            return true;
        }

        const std::size_t n = surfaces_.size();
        std::vector<int> prev(n, -1), depth(n, -1);
        std::deque<int> q;
        depth[static_cast<std::size_t>(start)] = 0;
        q.push_back(start);
        while (!q.empty())
        {
            const int i = q.front();
            q.pop_front();
            if (depth[static_cast<std::size_t>(i)] >= kMaxHops)
                continue;
            for (std::size_t jx = 0; jx < n; ++jx)
            {
                if (depth[jx] != -1 || !reachable(surfaces_[static_cast<std::size_t>(i)], surfaces_[jx], j))
                    continue;
                depth[jx] = depth[static_cast<std::size_t>(i)] + 1;
                prev[jx] = i;
                if (static_cast<int>(jx) == goal)
                {
                    for (int k = goal; k != -1; k = prev[static_cast<std::size_t>(k)])
                        out.push_back(surfaces_[static_cast<std::size_t>(k)].id);
                    std::reverse(out.begin(), out.end());
                    return true;
                }
                q.push_back(static_cast<int>(jx));
            }
        }
        return false;
    }

    const NavSurface *PetNavigator::surfaceUnder(glm::vec2 p) const
    {
        const NavSurface *best = nullptr;
        for (const auto &s : surfaces_)
        {
            if (p.x < s.x - 12.0f || p.x > s.right() + 12.0f || s.y < p.y - 4.0f)
                continue;
            if (!best || s.y < best->y)
                best = &s;
        }
        if (best)
            return best;
        // nothing directly below: nearest surface overall
        float bestD = std::numeric_limits<float>::max();
        for (const auto &s : surfaces_)
        {
            const float d = glm::length(glm::vec2(clampX(s, p.x, 0.0f), s.y) - p);
            if (d < bestD)
            {
                bestD = d;
                best = &s;
            }
        }
        return best;
    }

    const NavSurface *PetNavigator::nearestOfKind(glm::vec2 p, xterm::SurfaceKind kind) const
    {
        const NavSurface *best = nullptr;
        float bestD = std::numeric_limits<float>::max();
        for (const auto &s : surfaces_)
        {
            if (s.kind != kind || s.w < 40.0f)
                continue;
            const float d = glm::length(glm::vec2(clampX(s, p.x, 16.0f), s.y) - p);
            if (d < bestD)
            {
                bestD = d;
                best = &s;
            }
        }
        return best;
    }

    const NavSurface *PetNavigator::ledgeAbove(glm::vec2 p, float minClear, float maxRise) const
    {
        const NavSurface *best = nullptr;
        float bestScore = std::numeric_limits<float>::max();
        for (const auto &s : surfaces_)
        {
            if (s.w < 40.0f || s.y > p.y - minClear || s.y < p.y - maxRise)
                continue;
            const float hd = std::max(0.0f, std::max(s.x - p.x, p.x - s.right()));
            if (hd > 160.0f)
                continue;
            const float score = hd + (p.y - s.y) * 0.3f;
            if (score < bestScore)
            {
                bestScore = score;
                best = &s;
            }
        }
        return best;
    }

    const NavSurface *PetNavigator::codeLineAt(glm::vec2 caret) const
    {
        const NavSurface *best = nullptr;
        float bestD = std::numeric_limits<float>::max();
        for (const auto &s : surfaces_)
        {
            if (s.kind != xterm::SurfaceKind::CodeLineWalkable)
                continue;
            if (caret.x < s.x - 8.0f || caret.x > s.right() + 8.0f)
                continue;
            const float d = std::abs(s.y - caret.y);
            if (d <= std::max(24.0f, s.h) && d < bestD)
            {
                bestD = d;
                best = &s;
            }
        }
        return best;
    }

    const NavSurface *PetNavigator::pickPreferred(const PickQuery &q, std::minstd_rand &rng) const
    {
        if (!q.personality)
            return nullptr;
        const PetPersonality &P = *q.personality;
        std::uniform_real_distribution<float> jitter(0.0f, 0.3f);

        std::vector<std::pair<float, const NavSurface *>> cands;
        cands.reserve(surfaces_.size());
        for (const auto &s : surfaces_)
        {
            if (s.w < q.minWidth)
                continue;
            if (q.hasExclude && s.id == q.exclude)
                continue;
            if (q.excludeCurrent && q.hasCurrent && s.id == q.current)
                continue;

            float score = jitter(rng);
            const float heightNorm = 1.0f - std::clamp(s.y / vh_, 0.0f, 1.0f);
            score += P.heightPreference * heightNorm;
            if (s.kind == xterm::SurfaceKind::CodeLineWalkable)
                score += P.codeLineAffinity;
            else if (s.kind == xterm::SurfaceKind::PanelTop)
                score += 0.2f + P.openSpaceAffinity * std::min(1.0f, s.w / 600.0f);

            const glm::vec2 c = s.center();
            score -= glm::length(c - q.from) * 0.0008f;
            if (q.avoidRadius > 0.0f && glm::length(c - q.avoid) < q.avoidRadius)
                score -= 2.0f;
            cands.emplace_back(score, &s);
        }
        std::sort(cands.begin(), cands.end(), [](const auto &a, const auto &b) { return a.first > b.first; });

        std::vector<SurfaceId> route;
        int tries = 0;
        for (const auto &[score, s] : cands)
        {
            if (++tries > 8)
                break;
            if (!q.requireRoute || !q.hasCurrent || planRoute(q.current, s->id, q.jump, route))
                return s;
        }
        return nullptr;
    }
} // namespace xell::pets
