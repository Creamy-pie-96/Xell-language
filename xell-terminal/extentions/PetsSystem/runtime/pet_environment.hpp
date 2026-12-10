#pragma once

#include "ui/extension_overlay.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace xell::pets
{
    struct PetPhysicsState
    {
        float x = 220.0f;
        float y = 200.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        bool onGround = false;
        bool facingRight = true;
        float yawDeg = 0.0f; // smoothly interpolated: 0=face user, +-68=walk/run

        std::uint64_t currentSurfaceId = 0;
        int currentSurfaceIdx = -1;
        std::array<std::uint64_t, 4> neighborIds{0, 0, 0, 0};
    };

    class PetEnvironment
    {
    public:
        void setSurfaces(const xterm::SurfaceRect *rects, std::size_t count, float viewportW, float viewportH);

        /// Shift pet with its tracked surface if that surface moved since last layout update,
        /// and refresh its 4 nearest neighbor surface IDs.
        void syncWithMovedSurfaces(PetPhysicsState &state) const;
        void updateNeighbors(PetPhysicsState &state) const;

        void step(PetPhysicsState &state, float dtSeconds, float moveTargetX, float moveTargetY,
                  bool wantMove, bool wantRun, bool wantJump, float walkSpeed = 110.0f, float runSpeed = 240.0f);

        /// Compute ballistic (vx, vy) to land on (targetX, targetY).
        void launchJumpToward(PetPhysicsState &state, float targetX, float targetY) const;

        bool hasSurfaceBelow(float x, float y, float maxDist = 24.0f) const;
        bool isInsideObstacle(float x, float y, float radius = 14.0f) const;
        const xterm::SurfaceRect *getSurfaceById(std::uint64_t id) const;
        const xterm::SurfaceRect *getSurface(int idx) const;
        const xterm::SurfaceRect *pickRandomNeighbor(const PetPhysicsState &state) const;
        const xterm::SurfaceRect *pickRandomWalkableSurface() const;

        float viewportWidth() const { return viewportW_; }
        float viewportHeight() const { return viewportH_; }

    private:
        std::vector<xterm::SurfaceRect> walkables_;
        std::vector<xterm::SurfaceRect> obstacles_;
        std::unordered_map<std::uint64_t, xterm::SurfaceRect> prevById_;
        std::unordered_map<std::uint64_t, std::size_t> idToWalkableIdx_;
        float viewportW_ = 1280.0f;
        float viewportH_ = 720.0f;
    };
} // namespace xell::pets
