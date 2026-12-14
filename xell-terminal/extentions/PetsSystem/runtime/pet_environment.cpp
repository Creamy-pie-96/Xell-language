#include "pet_environment.hpp"

#include <algorithm>
#include <cmath>

namespace xell::pets
{
    void PetEnvironment::setSurfaces(const xterm::SurfaceRect *rects, std::size_t count, float viewportW, float viewportH)
    {
        prevById_.clear();
        for (const auto &s : walkables_)
        {
            if (s.id != 0)
                prevById_[s.id] = s;
        }

        viewportW_ = std::max(viewportW, 64.0f);
        viewportH_ = std::max(viewportH, 64.0f);
        walkables_.clear();
        obstacles_.clear();
        idToWalkableIdx_.clear();

        if (rects && count > 0)
        {
            for (std::size_t i = 0; i < count; ++i)
            {
                if (rects[i].kind == xterm::SurfaceKind::Obstacle)
                {
                    obstacles_.push_back(rects[i]);
                }
                else if (rects[i].w > 24.0f)
                {
                    if (rects[i].id != 0)
                        idToWalkableIdx_[rects[i].id] = walkables_.size();
                    walkables_.push_back(rects[i]);
                }
            }
        }

        // Fallback floor at the bottom of the window
        constexpr std::uint64_t kFloorId = 0xFFFFFFFF00000001ULL;
        idToWalkableIdx_[kFloorId] = walkables_.size();
        walkables_.push_back(xterm::SurfaceRect{kFloorId, 0.0f, viewportH_ - 6.0f, viewportW_, 6.0f, xterm::SurfaceKind::PanelTop});
    }

    void PetEnvironment::syncWithMovedSurfaces(PetPhysicsState &state) const
    {
        constexpr std::uint64_t kFloor = 0xFFFFFFFF00000001ULL;
        if (state.onGround && state.currentSurfaceId != 0)
        {
            // A surface is only valid for the layout it was reported in: text scrolls away, lines are
            // deleted or re-wrapped, panels collapse. Re-resolve the footing every layout instead of
            // trusting the id the pet landed on.
            auto curIt = idToWalkableIdx_.find(state.currentSurfaceId);
            bool footingLost = curIt == idToWalkableIdx_.end();
            if (!footingLost)
            {
                const auto &newS = walkables_[curIt->second];
                auto prevIt = prevById_.find(state.currentSurfaceId);
                if (prevIt != prevById_.end())
                {
                    const auto &oldS = prevIt->second;
                    const float dx = newS.x - oldS.x;
                    // Jumped far (a different line reusing the id): not the surface the pet stood on.
                    footingLost = std::abs(dx) >= 400.0f || std::abs(newS.y - oldS.y) >= 400.0f;
                    if (!footingLost)
                        state.x += dx;
                }
                if (!footingLost)
                {
                    state.x = std::clamp(state.x, newS.x + 8.0f, std::max(newS.x + 8.0f, newS.x + newS.w - 8.0f));
                    state.y = newS.y;
                    state.vy = 0.0f;
                    state.onGround = true;
                    state.currentSurfaceIdx = static_cast<int>(curIt->second);
                }
            }
            if (footingLost && state.currentSurfaceId != kFloor)
            {
                // Nothing under the pet any more: let physics drop it onto whatever is below.
                state.onGround = false;
                state.currentSurfaceId = 0;
                state.currentSurfaceIdx = -1;
                state.vx = 0.0f;
                state.vy = 0.0f;
                state.landing = {};
            }
        }
        updateNeighbors(state);
    }

    void PetEnvironment::updateNeighbors(PetPhysicsState &state) const
    {
        state.neighborIds.fill(0);
        if (walkables_.empty())
            return;

        struct Candidate
        {
            std::uint64_t id;
            float distSq;
        };
        std::vector<Candidate> cands;
        cands.reserve(walkables_.size());

        for (const auto &s : walkables_)
        {
            if (s.id == 0 || s.id == state.currentSurfaceId)
                continue;
            float cx = std::clamp(state.x, s.x, s.x + s.w);
            float dx = cx - state.x;
            float dy = s.y - state.y;
            cands.push_back({s.id, dx * dx + dy * dy});
        }

        const std::size_t kCount = std::min<std::size_t>(4, cands.size());
        std::partial_sort(cands.begin(), cands.begin() + kCount, cands.end(),
                          [](const Candidate &a, const Candidate &b) { return a.distSq < b.distSq; });
        for (std::size_t i = 0; i < kCount; ++i)
            state.neighborIds[i] = cands[i].id;
    }

    const xterm::SurfaceRect *PetEnvironment::getSurfaceById(std::uint64_t id) const
    {
        if (id == 0)
            return nullptr;
        auto it = idToWalkableIdx_.find(id);
        if (it == idToWalkableIdx_.end())
            return nullptr;
        return &walkables_[it->second];
    }

    const xterm::SurfaceRect *PetEnvironment::getSurface(int idx) const
    {
        if (idx < 0 || idx >= static_cast<int>(walkables_.size()))
            return nullptr;
        return &walkables_[idx];
    }

    bool PetEnvironment::hasSurfaceBelow(float x, float y, float maxDist) const
    {
        for (const auto &s : walkables_)
        {
            if (x >= s.x && x <= s.x + s.w && s.y >= y - 4.0f && s.y <= y + maxDist)
                return true;
        }
        return false;
    }

    bool PetEnvironment::isInsideObstacle(float x, float y, float radius) const
    {
        for (const auto &o : obstacles_)
        {
            if (x + radius > o.x && x - radius < o.x + o.w &&
                y > o.y && y - radius * 2.0f < o.y + o.h)
            {
                return true;
            }
        }
        return false;
    }

    float PetEnvironment::clampToBounds(float x, const BodyBox &body) const
    {
        const float lo = boundsLeft() - body.left;
        const float hi = std::max(lo, boundsRight() - body.right);
        return std::clamp(x, lo, hi);
    }

    namespace
    {
        constexpr std::uint64_t kFloorId = 0xFFFFFFFF00000001ULL;

        // Vertical spans overlap by more than a sliver.
        bool spansOverlap(float aTop, float aBottom, float bTop, float bBottom)
        {
            return std::min(aBottom, bBottom) - std::max(aTop, bTop) > 2.0f;
        }
    } // namespace

    HopRoom PetEnvironment::hopRoom(const PetPhysicsState &state, const BodyBox &body, float hopPx, float minArcPx,
                                    float sideDistPx) const
    {
        HopRoom r;
        r.inPlace = maxArc(state.y, state.y, 0.0f) >= std::max(minArcPx, std::min(hopPx, minArcPx * 2.0f));
        for (const auto &s : walkables_)
        {
            if (s.id == kFloorId || s.y <= state.y + 4.0f)
                continue;
            if (s.x + s.w > state.x + body.left && s.x < state.x + body.right)
            {
                r.down = true;
                break;
            }
        }
        r.left = state.x + body.left - sideDistPx >= boundsLeft();
        r.right = state.x + body.right + sideDistPx <= boundsRight();
        return r;
    }

    bool PetEnvironment::overlapsAgent(float x, float y, const BodyBox &body, float personalSpace, std::uint32_t self,
                                       std::uint32_t ignore) const
    {
        const float pad = personalSpace * 0.5f;
        for (const auto &a : agents_)
        {
            if (a.id == self || (ignore != 0 && a.id == ignore))
                continue;
            if (!spansOverlap(y + body.top, y + body.bottom, a.top(), a.bottom()))
                continue;
            if (x + body.right + pad > a.left() && x + body.left - pad < a.right())
                return true;
        }
        return false;
    }

    float PetEnvironment::freeLandingX(const xterm::SurfaceRect &s, float x, const BodyBox &body, float personalSpace,
                                       std::uint32_t self, std::uint32_t ignore) const
    {
        const float lo = std::max(s.x + 8.0f, boundsLeft() - body.left);
        const float hi = std::min(s.x + s.w - 8.0f, boundsRight() - body.right);
        if (hi < lo)
            return x;
        x = std::clamp(x, lo, hi);
        constexpr float kStep = 8.0f;
        for (float off = 0.0f; off <= s.w; off += kStep)
        {
            for (float sgn : {1.0f, -1.0f})
            {
                const float cx = x + sgn * off;
                if (cx >= lo && cx <= hi && !overlapsAgent(cx, s.y, body, personalSpace, self, ignore))
                    return cx;
                if (off == 0.0f)
                    break;
            }
        }
        return x; // nowhere free: separation sorts it out after landing
    }

    float PetEnvironment::maxArc(float fromY, float targetY, float clearancePx) const
    {
        // The sprite may only go above the ceiling when the hop's own target is up there
        // (e.g. the title bar), and then only just high enough to land on it.
        const float apexLimit = targetY < fromY ? std::min(ceilingY_, targetY - clearancePx) : ceilingY_;
        return fromY - apexLimit;
    }

    bool PetEnvironment::launchHop(PetPhysicsState &state, float targetX, float targetY, std::uint64_t landOn,
                                   const HopSpec &spec) const
    {
        const bool inPlace = landOn != 0 && state.onGround && landOn == state.currentSurfaceId;
        const float rise = state.y - targetY; // > 0: target is higher
        const float desired = inPlace ? spec.arcPx : (rise > 0.0f ? rise + spec.arcPx : spec.dropArcPx);
        float arc = std::min(desired, maxArc(state.y, targetY, spec.clearancePx));
        if (rise > 0.0f && arc < rise + spec.clearancePx)
            return false; // can't get up there without leaving the UI
        if (inPlace && arc < spec.minArcPx)
            return false; // no room for a hop here (e.g. right under the top edge)
        arc = std::max(0.0f, arc);

        const float vy = -std::sqrt(2.0f * kGravity * arc);
        const float disc = std::max(0.0f, vy * vy + 2.0f * kGravity * (targetY - state.y));
        const float flightTime = (-vy + std::sqrt(disc)) / kGravity;
        if (flightTime < 1.0e-3f)
            return false;

        state.vx = std::clamp((targetX - state.x) / flightTime, -spec.maxVx, spec.maxVx);
        state.vy = vy;
        if (std::abs(state.vx) > 1.0f)
            state.facingRight = state.vx > 0.0f;
        state.onGround = false;
        state.currentSurfaceIdx = -1;
        state.currentSurfaceId = 0;
        state.landing = {landOn, targetY + 12.0f, state.y - arc};
        return true;
    }

    void PetEnvironment::step(PetPhysicsState &state, float dtSeconds, const StepInput &in) const
    {
        const float dt = std::min(dtSeconds, 0.05f);
        const float speed = in.run ? in.runSpeed : in.walkSpeed;

        if (in.move && state.onGround)
        {
            const float dx = in.targetX - state.x;
            if (std::abs(dx) > 0.5f)
            {
                // Never step past the target (that made pets shuffle back and forth around it).
                state.vx = std::abs(dx) > speed * dt ? (dx > 0.0f ? speed : -speed) : dx / std::max(dt, 1.0e-4f);
                if (std::abs(dx) > 6.0f) // tiny corrections don't turn the body around
                    state.facingRight = (dx > 0.0f);
            }
            else
                state.vx = 0.0f;
        }
        else if (state.onGround)
        {
            // Friction only on the ground: a hop keeps the horizontal speed it was planned with.
            state.vx *= 0.8f;
            if (std::abs(state.vx) < 2.0f)
                state.vx = 0.0f;
        }

        LandingFilter &lf = state.landing;
        const float prevY = state.y;
        state.x += state.vx * dt;
        // Exact for constant gravity, so a hop peaks where launchHop planned it at any frame rate.
        const float vy0 = state.vy;
        state.vy += kGravity * dt;
        state.y += 0.5f * (vy0 + state.vy) * dt;
        state.x = clampToBounds(state.x, in.body);

        // Top of the UI: rising never takes the sprite past it (a planned hop onto a surface up
        // there is allowed exactly as high as it was planned). A pet already up there is left alone.
        const float limit = lf.onlyId != 0 ? std::min(ceilingY_, lf.apexY) : ceilingY_;
        if (state.y < limit && prevY >= limit && state.vy < 0.0f)
        {
            state.y = limit;
            state.vy = 0.0f;
        }

        state.onGround = false;
        state.currentSurfaceIdx = -1;
        state.currentSurfaceId = 0;

        if (state.vy >= 0.0f)
        {
            float bestY = viewportH_ + 100.0f;
            int bestIdx = -1;
            for (int i = 0; i < static_cast<int>(walkables_.size()); ++i)
            {
                const auto &s = walkables_[i];
                if (lf.onlyId != 0 && s.id != lf.onlyId && s.id != kFloorId)
                    continue; // planned hop: drop through everything but the target
                if (state.x >= s.x && state.x <= s.x + s.w)
                {
                    if (prevY <= s.y + 8.0f && state.y >= s.y - 2.0f && s.y < bestY)
                    {
                        bestY = s.y;
                        bestIdx = i;
                    }
                }
            }

            if (bestIdx >= 0)
            {
                state.y = bestY;
                state.vy = 0.0f;
                state.onGround = true;
                state.currentSurfaceIdx = bestIdx;
                state.currentSurfaceId = walkables_[bestIdx].id;
                lf = {};
            }
        }

        // Safety valve: fell past the target without landing (or it vanished) -> plain physics
        // catches the pet. Only while falling: an up-hop starts below its target.
        if (!state.onGround && lf.onlyId != 0 &&
            ((state.vy > 0.0f && state.y > lf.releaseY) || !getSurfaceById(lf.onlyId)))
            lf = {};

        if (state.y > viewportH_ - 6.0f)
        {
            state.y = viewportH_ - 6.0f;
            state.vy = 0.0f;
            state.onGround = true;
            lf = {};
        }
    }

    ObstacleHit PetEnvironment::obstacleAhead(const PetPhysicsState &state, float dir, const BodyBox &body, float lookahead,
                                              std::uint32_t self, std::uint32_t ignore) const
    {
        ObstacleHit best;
        best.distance = lookahead;
        if (std::abs(dir) < 0.5f)
            return {};
        const float lead = state.x + (dir > 0.0f ? body.right : body.left);
        const float myTop = state.y + body.top, myBottom = state.y + body.bottom;

        auto consider = [&](float nearX, float farX, bool agent, std::uint32_t id) {
            const float d = (nearX - lead) * dir;
            if (d < -body.halfWidth() || d > best.distance) // behind us, or too far
                return;
            best = {true, agent, id, nearX, farX, std::max(0.0f, d)};
        };

        for (const auto &o : obstacles_)
        {
            if (!spansOverlap(myTop, myBottom, o.y, o.y + o.h))
                continue;
            if ((o.x + o.w * 0.5f - state.x) * dir <= 0.0f)
                continue;
            consider(dir > 0.0f ? o.x : o.x + o.w, dir > 0.0f ? o.x + o.w : o.x, false, 0);
        }
        // Other pets: their real boxes, on any surface (a pet on the line above overlaps us too).
        for (const auto &a : agents_)
        {
            if (a.id == self || (ignore != 0 && a.id == ignore) || !a.onGround)
                continue;
            if (!spansOverlap(myTop, myBottom, a.top(), a.bottom()) || (a.x - state.x) * dir <= 0.0f)
                continue;
            consider(dir > 0.0f ? a.left() : a.right(), dir > 0.0f ? a.right() : a.left(), true, a.id);
        }
        return best.hit ? best : ObstacleHit{};
    }

    float PetEnvironment::separationDir(const PetPhysicsState &state, const BodyBox &body, float personalSpace,
                                        std::uint32_t self, std::uint32_t ignore) const
    {
        const float myTop = state.y + body.top, myBottom = state.y + body.bottom;
        const float myL = state.x + body.left, myR = state.x + body.right;
        float pushL = 0.0f, pushR = 0.0f;
        for (const auto &a : agents_)
        {
            if (a.id == self || (ignore != 0 && a.id == ignore) || !a.onGround)
                continue;
            if (!spansOverlap(myTop, myBottom, a.top(), a.bottom()))
                continue;
            const float gap = std::max(a.left() - myR, myL - a.right()); // < 0: boxes overlap
            if (gap >= personalSpace * 0.5f)
                continue;
            // exactly on top of each other: the lower id steps left, so the pair always splits
            const float away = a.x != state.x ? (state.x > a.x ? 1.0f : -1.0f) : (self < a.id ? -1.0f : 1.0f);
            (away > 0.0f ? pushR : pushL) += personalSpace * 0.5f - gap;
        }
        // Net push in px; a single neighbour is cleared by exactly the missing gap. Squeezed from
        // both sides, stepping can't fix it (the others shuffle too): only a clear imbalance moves it.
        const float net = pushR - pushL;
        if (pushL > 0.0f && pushR > 0.0f && std::abs(net) < personalSpace * 0.25f)
            return 0.0f;
        return net;
    }
} // namespace xell::pets
