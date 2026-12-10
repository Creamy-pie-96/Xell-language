#include "pet_environment.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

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
        if (state.onGround && state.currentSurfaceId != 0)
        {
            auto prevIt = prevById_.find(state.currentSurfaceId);
            auto curIt = idToWalkableIdx_.find(state.currentSurfaceId);
            if (prevIt != prevById_.end() && curIt != idToWalkableIdx_.end())
            {
                const auto &oldS = prevIt->second;
                const auto &newS = walkables_[curIt->second];
                float dx = newS.x - oldS.x;
                if (std::abs(dx) < 400.0f && std::abs(newS.y - oldS.y) < 400.0f)
                {
                    state.x = std::clamp(state.x + dx, newS.x + 8.0f, std::max(newS.x + 8.0f, newS.x + newS.w - 8.0f));
                    state.y = newS.y;
                    state.vy = 0.0f;
                    state.onGround = true;
                    state.currentSurfaceIdx = static_cast<int>(curIt->second);
                }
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

    const xterm::SurfaceRect *PetEnvironment::pickRandomNeighbor(const PetPhysicsState &state) const
    {
        std::vector<const xterm::SurfaceRect *> valid;
        for (std::uint64_t nid : state.neighborIds)
        {
            if (const auto *s = getSurfaceById(nid))
                valid.push_back(s);
        }
        if (valid.empty())
            return pickRandomWalkableSurface();
        return valid[std::rand() % valid.size()];
    }

    const xterm::SurfaceRect *PetEnvironment::pickRandomWalkableSurface() const
    {
        if (walkables_.empty())
            return nullptr;
        return &walkables_[std::rand() % walkables_.size()];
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

    void PetEnvironment::launchJumpToward(PetPhysicsState &state, float targetX, float targetY) const
    {
        constexpr float g = 920.0f;
        float arcHeight = std::max(44.0f, (state.y - targetY) + 52.0f);
        float vy = -std::sqrt(2.0f * g * arcHeight);
        float disc = std::max(0.0f, vy * vy + 2.0f * g * (targetY - state.y));
        float flightTime = (-vy + std::sqrt(disc)) / g;
        float vx = (targetX - state.x) / std::max(0.22f, flightTime);
        state.vx = std::clamp(vx, -420.0f, 420.0f);
        state.vy = vy;
        state.facingRight = (state.vx >= 0.0f);
        state.onGround = false;
        state.currentSurfaceIdx = -1;
        state.currentSurfaceId = 0;
    }

    void PetEnvironment::step(PetPhysicsState &state, float dtSeconds, float moveTargetX, float moveTargetY,
                              bool wantMove, bool wantRun, bool wantJump, float walkSpeed, float runSpeed)
    {
        const float dt = std::min(dtSeconds, 0.05f);
        const float speed = wantRun ? runSpeed : walkSpeed;
        constexpr float kGravity = 920.0f;
        constexpr float kJumpVel = -420.0f;

        if (wantMove)
        {
            float dx = moveTargetX - state.x;
            if (std::abs(dx) > 6.0f)
            {
                state.vx = (dx > 0.0f ? 1.0f : -1.0f) * speed;
                state.facingRight = (dx > 0.0f);
            }
            else
            {
                state.vx = 0.0f;
            }
        }
        else
        {
            state.vx *= 0.8f;
            if (std::abs(state.vx) < 2.0f)
                state.vx = 0.0f;
        }

        if (state.onGround && (wantJump || (wantMove && moveTargetY < state.y - 36.0f && std::abs(moveTargetX - state.x) < 120.0f)))
        {
            state.vy = kJumpVel;
            state.onGround = false;
            state.currentSurfaceIdx = -1;
            state.currentSurfaceId = 0;
        }

        if (state.onGround && std::abs(state.vx) > 5.0f &&
            isInsideObstacle(state.x + (state.vx > 0.0f ? 18.0f : -18.0f), state.y))
        {
            state.vy = kJumpVel * 0.78f;
            state.onGround = false;
            state.currentSurfaceIdx = -1;
            state.currentSurfaceId = 0;
        }

        float prevY = state.y;
        state.x += state.vx * dt;
        state.vy += kGravity * dt;
        state.y += state.vy * dt;
        state.x = std::clamp(state.x, 20.0f, viewportW_ - 20.0f);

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
            }
        }

        if (state.y > viewportH_ - 6.0f)
        {
            state.y = viewportH_ - 6.0f;
            state.vy = 0.0f;
            state.onGround = true;
        }
    }
} // namespace xell::pets
