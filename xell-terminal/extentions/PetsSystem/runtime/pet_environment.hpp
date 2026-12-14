#pragma once

#include "ui/extension_overlay.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace xell::pets
{
    // Which surfaces may catch a pet that is in the air.
    //   onlyId == 0 : any surface (an unplanned fall: plain physics).
    //   onlyId != 0 : only that surface; the pet drops through everything else (planned hop).
    // Safety valve: once the pet falls below releaseY (it missed), or the surface vanishes,
    // the filter is dropped and normal physics catches it.
    struct LandingFilter
    {
        std::uint64_t onlyId = 0;
        float releaseY = 0.0f;
        float apexY = 0.0f; // highest feet y this hop was planned for
    };

    // Visible body extents around the feet, in px. x is relative to the feet x, y to the feet y
    // (top < 0 is above the feet).
    struct BodyBox
    {
        float left = -24.0f;
        float right = 24.0f;
        float top = -72.0f;
        float bottom = 0.0f;
        float halfWidth() const { return std::max(-left, right); }
        BodyBox mirrored() const { return {-right, -left, top, bottom}; }
    };

    // Measured once per species from the model's silhouette (alpha of the rendered sprite):
    // facing the user, and turned to walk right. Cached by the controller.
    struct PetBounds
    {
        BodyBox front{};
        BodyBox side{}; // facing right; mirrored when facing left
        bool measured = false;

        /// Box for the current body yaw (0 = facing the user, +-68 = walking), blended in between.
        BodyBox oriented(float yawDeg, float sideYawDeg = 68.0f) const
        {
            const BodyBox s = yawDeg >= 0.0f ? side : side.mirrored();
            const float t = std::clamp(std::abs(yawDeg) / std::max(1.0f, sideYawDeg), 0.0f, 1.0f);
            auto mix = [t](float a, float b) { return a + (b - a) * t; };
            return {mix(front.left, s.left), mix(front.right, s.right), mix(front.top, s.top), mix(front.bottom, s.bottom)};
        }
    };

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

        LandingFilter landing{};
    };

    // Another pet: who it is, and the box it occupies (rebuilt by the controller every tick).
    struct AgentBox
    {
        std::uint32_t id = 0;
        std::uint8_t species = 0; // PetSpecies
        float x = 0.0f;           // feet
        float y = 0.0f;
        BodyBox box{};            // already oriented to its current yaw
        bool onGround = false;
        std::uint64_t surfaceId = 0;

        float left() const { return x + box.left; }
        float right() const { return x + box.right; }
        float top() const { return y + box.top; }
        float bottom() const { return y + box.bottom; }
    };

    // What the UI edges and the layout leave room for, right where the pet stands.
    // Behaviours consult this when *choosing* what to do, so they never pick a move that
    // would leave the UI (rather than having it cut short afterwards).
    struct HopRoom
    {
        bool inPlace = false; // an in-place hop of the asked height fits under the top edge
        bool down = false;    // there is a surface below to hop down to (none on the bottom panel)
        bool left = false;    // room to spring sideways without leaving the UI
        bool right = false;
    };

    struct ObstacleHit
    {
        bool hit = false;
        bool agent = false;
        std::uint32_t agentId = 0;
        float nearX = 0.0f; // obstacle edge facing the walker
        float farX = 0.0f;  // edge on the other side
        float distance = 0.0f;
    };

    // How a hop is shaped. All of it comes from the pet's personality.
    struct HopSpec
    {
        float arcPx = 30.0f;      // in-place: hop height; travel: extra arc above the higher end
        float minArcPx = 10.0f;   // an in-place hop lower than this is not worth doing
        float maxVx = 420.0f;
        float dropArcPx = 18.0f;  // pop-off height of a hop down to a lower surface
        float clearancePx = 6.0f; // feet must clear the target by this much on an up-hop
    };

    struct StepInput
    {
        float targetX = 0.0f;
        bool move = false;
        bool run = false;
        float walkSpeed = 110.0f;
        float runSpeed = 240.0f;
        BodyBox body{};
    };

    class PetEnvironment
    {
    public:
        static constexpr float kGravity = 920.0f;

        void setSurfaces(const xterm::SurfaceRect *rects, std::size_t count, float viewportW, float viewportH);

        /// Shift pet with its tracked surface if that surface moved since last layout update,
        /// and refresh its 4 nearest neighbor surface IDs.
        void syncWithMovedSurfaces(PetPhysicsState &state) const;
        void updateNeighbors(PetPhysicsState &state) const;

        void step(PetPhysicsState &state, float dtSeconds, const StepInput &in) const;

        /// Ballistic hop to (targetX, targetY) that only `landOn` may catch (0 = any).
        /// The arc never takes the sprite past the top of the UI; returns false (and does
        /// nothing) when the hop can't be done inside the UI.
        bool launchHop(PetPhysicsState &state, float targetX, float targetY, std::uint64_t landOn,
                       const HopSpec &spec) const;
        /// Highest arc a hop from feet-y `fromY` to `targetY` may have inside the UI.
        float maxArc(float fromY, float targetY, float clearancePx) const;

        bool hasSurfaceBelow(float x, float y, float maxDist = 24.0f) const;
        bool isInsideObstacle(float x, float y, float radius = 14.0f) const;
        const xterm::SurfaceRect *getSurfaceById(std::uint64_t id) const;
        const xterm::SurfaceRect *getSurface(int idx) const;

        /// Lowest y (feet) a pet may rise to on its own: UI top + top margin + sprite height.
        void setCeiling(float y) { ceilingY_ = y; }
        float ceiling() const { return ceilingY_; }

        // UI edges a pet's body must stay inside (the whole overlay viewport).
        float boundsLeft() const { return 0.0f; }
        float boundsRight() const { return viewportW_; }
        float boundsBottom() const { return viewportH_; }
        float clampToBounds(float x, const BodyBox &body) const;

        HopRoom hopRoom(const PetPhysicsState &state, const BodyBox &body, float hopPx, float minArcPx,
                        float sideDistPx) const;
        /// Nearest x on surface `s` where the body fits without overlapping another pet.
        float freeLandingX(const xterm::SurfaceRect &s, float x, const BodyBox &body, float personalSpace,
                           std::uint32_t self, std::uint32_t ignore) const;
        /// Would this body, standing at (x, y), overlap another pet (boxes grown by personalSpace/2)?
        bool overlapsAgent(float x, float y, const BodyBox &body, float personalSpace, std::uint32_t self,
                           std::uint32_t ignore) const;

        // ---- other pets ----
        void setAgents(std::vector<AgentBox> agents) { agents_ = std::move(agents); }
        const std::vector<AgentBox> &agents() const { return agents_; }

        /// First caret-like obstacle or pet ahead of a walker within `lookahead` px of its leading edge.
        ObstacleHit obstacleAhead(const PetPhysicsState &state, float dir, const BodyBox &body, float lookahead,
                                  std::uint32_t self, std::uint32_t ignore) const;
        /// Signed px to move to clear other pets' boxes from our personal space (any surface: boxes, not
        /// lines); 0 when clear. Several neighbours sum, so a squeezed pet settles between them.
        float separationDir(const PetPhysicsState &state, const BodyBox &body, float personalSpace,
                            std::uint32_t self, std::uint32_t ignore) const;

        float viewportWidth() const { return viewportW_; }
        float viewportHeight() const { return viewportH_; }

    private:
        std::vector<xterm::SurfaceRect> walkables_;
        std::vector<xterm::SurfaceRect> obstacles_;
        std::vector<AgentBox> agents_;
        std::unordered_map<std::uint64_t, xterm::SurfaceRect> prevById_;
        std::unordered_map<std::uint64_t, std::size_t> idToWalkableIdx_;
        float ceilingY_ = 0.0f;
        float viewportW_ = 1280.0f;
        float viewportH_ = 720.0f;
    };
} // namespace xell::pets
