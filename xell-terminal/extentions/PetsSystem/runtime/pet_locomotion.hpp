#pragma once
// Turns a high-level MoveIntent ("go to surface S at x", "hop to point") into
// PetEnvironment calls, multi-hop jumps, glide, and Jelly-UI impulses.

#include "pet_environment.hpp"
#include "pet_navigator.hpp"
#include "pet_types.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace xell::pets
{
    enum class MoveMode : std::uint8_t
    {
        Stay,
        Walk, // along the current surface only
        GoTo, // to a surface (multi-hop route)
        Jump  // a single hop toward a point
    };

    struct MoveIntent
    {
        MoveMode mode = MoveMode::Stay;
        glm::vec2 point{0.0f};
        SurfaceId surface{};
        bool run = false;
        bool glide = false;
        float arriveTol = 12.0f;
        std::uint32_t serial = 0; // bumped whenever the intent meaningfully changes
    };

    struct LocomotionState
    {
        std::uint32_t serial = 0xffffffffu;
        std::vector<SurfaceId> route;
        float replanTimer = 0.0f;
        bool jumpIssued = false;
        bool sawAirborne = false;
        bool hasJumpFrom = false;
        bool ownJump = false; // airborne because we jumped (not because the floor vanished)
        SurfaceId jumpFrom{};
        int failedJumps = 0;
        float jumpCooldown = 0.0f;
        float stepTimer = 0.0f;
        float landingCooldown = 0.0f;
        float stuckTimer = 0.0f;
        float lastX = 0.0f;
    };

    struct LocomotionResult
    {
        bool arrived = false;
        bool failed = false;
        bool walking = false;
        bool running = false;
        bool airborne = false;
        bool tookOff = false;
        bool landed = false;
        bool hardLanding = false;
        float landingSpeed = 0.0f;
    };

    struct LocomotionEnv
    {
        PetEnvironment &env;
        const PetNavigator &nav;
        std::vector<xterm::SurfaceImpulse> &impulses;
        float impulseScale = 1.0f;
    };

    LocomotionResult stepLocomotion(LocomotionState &st, const MoveIntent &in, PetPhysicsState &phys,
                                    const PetPersonality &p, const JumpAbility &jump, LocomotionEnv &le, float dt);
} // namespace xell::pets
