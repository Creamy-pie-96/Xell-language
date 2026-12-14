#include "pet_navigator.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <utility>

namespace xell::pets
{
    void PetNavigator::setSprite(float spriteH, float topMargin)
    {
        spriteH_ = std::max(16.0f, spriteH);
        topMargin_ = std::max(0.0f, topMargin);
    }

    void PetNavigator::setSurfaces(const xterm::SurfaceRect *rects, std::size_t count, float viewportW, float viewportH)
    {
        // The host reports the layout every frame; only rebuild when something really moved.
        std::uint64_t h = 1469598103934665603ULL;
        auto mix = [&h](std::uint64_t v) { h = (h ^ v) * 1099511628211ULL; };
        auto q = [](float f) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(f * 2.0f))); };
        mix(q(viewportW));
        mix(q(viewportH));
        mix(q(spriteH_));
        mix(q(topMargin_));
        mix(q(crowdRadius_));
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto &r = rects[i];
            if (r.kind == xterm::SurfaceKind::Obstacle)
                continue; // the caret cell etc. are physics-only; they must not churn the graph
            mix(static_cast<std::uint64_t>(r.id));
            mix(q(r.x));
            mix(q(r.y));
            mix(q(r.w));
            mix(q(r.h));
            mix(static_cast<std::uint64_t>(r.kind));
        }
        if (h == layoutHash_ && !surfaces_.empty())
            return;
        layoutHash_ = h;

        surfaces_.clear();
        surfaces_.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto &r = rects[i];
            if (r.kind == xterm::SurfaceKind::Obstacle)
                continue;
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
        rebuildDerived();
    }

    // Layout-change only: multi-anchor headroom + cached 4-way hop neighbours.
    void PetNavigator::rebuildDerived()
    {
        // Solid "ceilings": anything that is not a stack-of-text line. (Code lines sit on top of
        // each other by design, so counting them would zero every line's headroom.)
        std::vector<int> ceilings;
        ceilings.reserve(16);
        for (std::size_t i = 0; i < surfaces_.size(); ++i)
            if (surfaces_[i].kind != xterm::SurfaceKind::CodeLineWalkable)
                ceilings.push_back(static_cast<int>(i));

        for (std::size_t i = 0; i < surfaces_.size(); ++i)
        {
            NavSurface &s = surfaces_[i];
            // Walkable anywhere inside the UI. Hops are what the top edge limits (PetEnvironment).
            s.usable = s.y > 0.0f && s.y <= vh_;

            int n = 1;
            if (s.w > 250.0f)
                n = std::clamp(static_cast<int>(std::ceil(s.w / 200.0f)), 3, NavSurface::kMaxAnchors);
            s.anchorCount = n;
            float bestHead = -1.0f;
            for (int k = 0; k < n; ++k)
            {
                const float frac = n == 1 ? 0.5f : 0.15f + 0.70f * static_cast<float>(k) / static_cast<float>(n - 1);
                const float px = s.x + s.w * frac;
                float ceil = topMargin_;
                for (int ci : ceilings)
                {
                    if (ci == static_cast<int>(i))
                        continue;
                    const NavSurface &o = surfaces_[static_cast<std::size_t>(ci)];
                    const float bottom = o.y + o.h;
                    if (bottom <= s.y - 1.0f && px >= o.x && px <= o.right())
                        ceil = std::max(ceil, bottom);
                }
                const float head = std::max(0.0f, s.y - ceil);
                s.anchorX[static_cast<std::size_t>(k)] = px;
                s.anchorHead[static_cast<std::size_t>(k)] = head;
                if (head > bestHead + 0.5f)
                {
                    bestHead = head;
                    s.bestAnchorX = px;
                    s.headroom = head;
                }
            }
        }

        // Crowd density: stacked code lines are many surfaces but one 'place'. Counting each
        // surface's close neighbours lets the picker treat a stack as roughly one vote.
        for (std::size_t i = 0; i < surfaces_.size(); ++i)
        {
            NavSurface &a = surfaces_[i];
            a.density = 0;
            for (std::size_t j = 0; j < surfaces_.size(); ++j)
            {
                if (i == j)
                    continue;
                const NavSurface &b = surfaces_[j];
                const float gap = std::max(0.0f, std::max(b.x - a.right(), a.x - b.right()));
                const float dy = b.y - a.y;
                if (gap * gap + dy * dy <= crowdRadius_ * crowdRadius_)
                    ++a.density;
            }
        }

        // 4-way hop neighbours, using the most capable species' reach as the cap.
        constexpr float kReachRise = 340.0f, kReachGap = 500.0f;
        for (std::size_t i = 0; i < surfaces_.size(); ++i)
        {
            NavSurface &a = surfaces_[i];
            a.neighbor = {-1, -1, -1, -1};
            std::array<float, 4> bestCost{1.0e9f, 1.0e9f, 1.0e9f, 1.0e9f};
            for (std::size_t j = 0; j < surfaces_.size(); ++j)
            {
                if (i == j)
                    continue;
                const NavSurface &b = surfaces_[j];
                if (!b.usable || b.w < 24.0f)
                    continue;
                const float gap = std::max(0.0f, std::max(b.x - a.right(), a.x - b.right()));
                const float rise = a.y - b.y;
                if (gap > kReachGap || rise > kReachRise)
                    continue;
                const bool up = b.y < a.y - 8.0f;
                const bool left = (b.x + b.w * 0.5f) < (a.x + a.w * 0.5f);
                const std::size_t d = (up ? 0u : 2u) + (left ? 0u : 1u);
                const float cost = gap + 0.6f * std::abs(b.y - a.y);
                if (cost < bestCost[d])
                {
                    bestCost[d] = cost;
                    a.neighbor[d] = static_cast<int>(j);
                }
            }
        }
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
        // Fewest hops over everything this pet can reach. (The 4-way neighbour graph alone made
        // routes go line by line through stacked code: many tiny hops, pets mostly in the air.)
        return planRouteImpl(start, goal, j, out, false);
    }

    bool PetNavigator::planRouteImpl(int start, int goal, const JumpAbility &j, std::vector<SurfaceId> &out,
                                     bool neighborsOnly) const
    {
        out.clear();
        const std::size_t n = surfaces_.size();
        std::vector<int> prev(n, -1), depth(n, -1);
        std::deque<int> q;
        depth[static_cast<std::size_t>(start)] = 0;
        q.push_back(start);
        auto visit = [&](int i, int jx) -> bool
        {
            const std::size_t ju = static_cast<std::size_t>(jx);
            if (depth[ju] != -1 || !reachable(surfaces_[static_cast<std::size_t>(i)], surfaces_[ju], j))
                return false;
            depth[ju] = depth[static_cast<std::size_t>(i)] + 1;
            prev[ju] = i;
            if (jx == goal)
            {
                for (int k = goal; k != -1; k = prev[static_cast<std::size_t>(k)])
                    out.push_back(surfaces_[static_cast<std::size_t>(k)].id);
                std::reverse(out.begin(), out.end());
                return true;
            }
            q.push_back(jx);
            return false;
        };
        while (!q.empty())
        {
            const int i = q.front();
            q.pop_front();
            if (depth[static_cast<std::size_t>(i)] >= kMaxHops)
                continue;
            if (neighborsOnly)
            {
                for (int nb : surfaces_[static_cast<std::size_t>(i)].neighbor)
                    if (nb >= 0 && visit(i, nb))
                        return true;
            }
            else
            {
                for (std::size_t jx = 0; jx < n; ++jx)
                    if (visit(i, static_cast<int>(jx)))
                        return true;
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

    bool PetNavigator::occupied(const std::vector<AgentBox> &agents, const PickQuery &q, float x, float y)
    {
        const float pad = q.personalSpace * 0.5f;
        for (const AgentBox &a : agents)
        {
            if (a.id == q.self || (q.ignore != 0 && a.id == q.ignore))
                continue;
            const bool vert = std::min(y + q.body.bottom, a.bottom()) - std::max(y + q.body.top, a.top()) > 2.0f;
            if (vert && x + q.body.right + pad > a.left() && x + q.body.left - pad < a.right())
                return true;
        }
        return false;
    }

    const NavSurface *PetNavigator::pickPreferred(const PickQuery &q, std::minstd_rand &rng) const
    {
        float x = 0.0f;
        return pickPreferredAt(q, rng, x);
    }

    // Unified utility field + Boltzmann sampling. No panel types or ids are consulted:
    //   U = wH*gauss(y) + wM*ring(dist to user focus) + wO*open*headroom + wI*pulses - boredom - dist
    const NavSurface *PetNavigator::pickPreferredAt(const PickQuery &q, std::minstd_rand &rng, float &outX) const
    {
        if (!q.personality)
            return nullptr;
        const PetPersonality &P = *q.personality;
        const FieldInputs &F = q.field;

        constexpr float kTwoPi = 6.28318530718f;
        const float w1 = kTwoPi / 180.0f; // slow mood waves, golden-ratio apart so they never lock
        const float w2 = w1 * 1.618f;
        const float wMind = P.wMind * (1.0f + 0.4f * std::sin(w1 * F.timeSec + P.moodPhase));
        const float wOpen = P.wOpen * (1.0f + 0.4f * std::cos(w2 * F.timeSec + P.moodPhase));
        const float mindGate = 0.15f + 0.85f * std::clamp(F.activity, 0.0f, 1.0f);

        struct Cand
        {
            float u;
            int surf;
            float x;
        };
        thread_local std::vector<Cand> cands;
        thread_local std::vector<float> weights;
        thread_local std::vector<SurfaceId> route;
        cands.clear();

        const float T = std::max(0.05f, P.temperature);
        const float sigY2 = 2.0f * std::max(0.02f, P.sigmaY) * std::max(0.02f, P.sigmaY);
        const float sigD2 = 2.0f * std::max(8.0f, P.sigmaD) * std::max(8.0f, P.sigmaD);
        constexpr float kSigmaBoredom = 120.0f;
        constexpr float kSigmaBoredom2 = 2.0f * kSigmaBoredom * kSigmaBoredom;
        constexpr float kW0 = 250.0f;

        for (std::size_t si = 0; si < surfaces_.size(); ++si)
        {
            const NavSurface &s = surfaces_[si];
            if (!s.usable || s.w < q.minWidth)
                continue;
            if (q.hasExclude && s.id == q.exclude)
                continue;
            if (q.excludeCurrent && q.hasCurrent && s.id == q.current)
                continue;

            const float yn = std::clamp(s.y / vh_, 0.0f, 1.0f);
            const float dy = yn - P.muY;
            const float fHeight = std::exp(-(dy * dy) / sigY2);

            for (int k = 0; k < s.anchorCount; ++k)
            {
                const float ax = s.anchorX[static_cast<std::size_t>(k)];
                const float head = s.anchorHead[static_cast<std::size_t>(k)];
                const glm::vec2 p{ax, s.y};
                if (q.agents && occupied(*q.agents, q, ax, s.y))
                    continue; // another pet is there

                float fMind = 0.0f;
                if (F.hasMind)
                {
                    const float d = glm::length(p - F.mind) - P.dPref;
                    fMind = std::exp(-(d * d) / sigD2) * mindGate;
                }

                const float fOpen = (s.w / (s.w + kW0)) * std::min(1.0f, head / (1.5f * spriteH_));

                float fInt = 0.0f;
                for (int e = 0; e < F.pulseCount; ++e)
                {
                    const FieldPulse &pl = F.pulses[static_cast<std::size_t>(e)];
                    const glm::vec2 dv = p - pl.pos;
                    fInt += pl.amp * std::exp(-glm::dot(dv, dv) / (2.0f * pl.sigma * pl.sigma));
                }
                fInt = std::min(1.0f, fInt);

                float bored = 0.0f;
                for (int e = 0; e < F.restCount; ++e)
                {
                    const FieldRest &r = F.rests[static_cast<std::size_t>(e)];
                    const glm::vec2 dv = p - r.pos;
                    bored += r.weight * std::exp(-glm::dot(dv, dv) / kSigmaBoredom2);
                }
                bored = std::min(1.5f, bored);

                float fFocus = 0.0f;
                if (q.hasFocus)
                {
                    const glm::vec2 dv = p - q.focus;
                    const float sg = std::max(8.0f, q.focusSigma);
                    fFocus = std::exp(-glm::dot(dv, dv) / (2.0f * sg * sg));
                }

                float u = P.wHeight * fHeight + wMind * fMind + wOpen * fOpen + P.wInteract * fInt +
                          P.wFocus * fFocus - P.wBoredom * bored - glm::length(p - q.from) * 0.0008f;
                // One vote per place, not per line: u += T*ln(1/(1+n)) == weight * 1/(1+n).
                u -= P.crowdAversion * T * std::log1p(static_cast<float>(s.density));
                if (q.avoidRadius > 0.0f && glm::length(p - q.avoid) < q.avoidRadius)
                    u -= 2.0f;
                // What it remembers: loved spots pull, spots it was shooed from push.
                if (q.places && q.placeWeight != 0.0f)
                    u += q.placeWeight * q.places->valueAt({ax / std::max(1.0f, vw_), s.y / std::max(1.0f, vh_)});
                // Who is there: friends pull, rivals push.
                if (q.liking && q.agents && q.likingWeight != 0.0f)
                {
                    const float sl2 = 2.0f * q.likingSigma * q.likingSigma;
                    for (const AgentBox &a : *q.agents)
                    {
                        if (a.id == q.self || a.species >= kSpeciesCount)
                            continue;
                        const glm::vec2 dv = p - glm::vec2(a.x, a.y);
                        u += q.likingWeight * (*q.liking)[a.species] * std::exp(-glm::dot(dv, dv) / sl2);
                    }
                }
                cands.push_back({u, static_cast<int>(si), ax});
            }
        }
        if (cands.empty())
            return nullptr;

        float umax = cands[0].u;
        for (const Cand &c : cands)
            umax = std::max(umax, c.u);
        weights.assign(cands.size(), 0.0f);
        for (std::size_t i = 0; i < cands.size(); ++i)
            weights[i] = std::exp((cands[i].u - umax) / T);

        for (int tries = 0; tries < 8; ++tries)
        {
            float total = 0.0f;
            for (float w : weights)
                total += w;
            if (total <= 0.0f)
                break;
            std::uniform_real_distribution<float> dist(0.0f, total);
            float r = dist(rng);
            std::size_t pick = weights.size() - 1;
            for (std::size_t i = 0; i < weights.size(); ++i)
            {
                r -= weights[i];
                if (r <= 0.0f && weights[i] > 0.0f)
                {
                    pick = i;
                    break;
                }
            }
            if (weights[pick] <= 0.0f)
                break;
            const NavSurface &s = surfaces_[static_cast<std::size_t>(cands[pick].surf)];
            if (!q.requireRoute || !q.hasCurrent || planRoute(q.current, s.id, q.jump, route))
            {
                std::uniform_real_distribution<float> jit(-24.0f, 24.0f);
                outX = clampX(s, cands[pick].x + jit(rng), 16.0f);
                if (q.agents && occupied(*q.agents, q, outX, s.y))
                    outX = cands[pick].x; // the jitter walked into someone: the anchor itself is free
                return &s;
            }
            // unreachable for this pet: drop every candidate on that surface and resample
            for (std::size_t i = 0; i < cands.size(); ++i)
                if (cands[i].surf == cands[pick].surf)
                    weights[i] = 0.0f;
        }
        return nullptr;
    }
} // namespace xell::pets
