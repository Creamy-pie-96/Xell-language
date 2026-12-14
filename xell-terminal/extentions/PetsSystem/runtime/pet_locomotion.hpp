#pragma once
// Turns a high-level MoveIntent ("go to surface S at x", "hop") into PetEnvironment
// calls: multi-hop routes, planned hops with a landing filter, obstacle handling,
// glide, and Jelly-UI impulses.

#include "pet_environment.hpp"
#include "pet_memory.hpp"
#include "pet_navigator.hpp"
#include "pet_types.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <random>
#include <vector>

namespace xell::pets
{
    enum class MoveMode : std::uint8_t
    {
        Stay,
        Walk, // along the current surface only
        GoTo, // to a surface (multi-hop route)
        Hop   // a single planned hop: in place (lands on the home surface) or onto `surface`
    };

    struct MoveIntent
    {
        MoveMode mode = MoveMode::Stay;
        glm::vec2 point{0.0f};
        SurfaceId surface{};
        bool hopToSurface = false; // Hop: land on `surface` instead of the home surface
        float hopHeight = 0.0f;    // Hop in place: arc height (px)
        bool run = false;
        bool glide = false;
        float arriveTol = 12.0f;
        std::uint32_t serial = 0; // bumped whenever the intent meaningfully changes
    };

    // What a pet does about something in its way.
    enum class BlockAction : std::uint8_t
    {
        Wait = 0,
        HopOver = 1,
        Detour = 2,
        None = 3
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

        // obstacle in the way
        BlockAction block = BlockAction::None;
        float blockTimer = 0.0f;
        float blockDir = 0.0f;
        float blockFarX = 0.0f;
        SurfaceId blockTarget{};
        bool waitFailed = false;
        bool landedOnDest = false; // our hop put us on the GoTo destination (accept where we landed)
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
        bool waiting = false; // stopped for something in the way
        float landingSpeed = 0.0f;
    };

    struct LocomotionEnv
    {
        PetEnvironment &env;
        const PetNavigator &nav;
        std::vector<xterm::SurfaceImpulse> &impulses;
        float impulseScale = 1.0f;
        PetMemory *memory = nullptr;     // learned obstacle handling
        std::minstd_rand *rng = nullptr;
        std::uint32_t self = 0;          // this pet's agent id
        std::uint32_t ignore = 0;        // agent we may overlap (social partner)
        BodyBox body{};                  // this pet's box at its current yaw
        bool allowSeparation = true;     // step out of another pet's personal space when idle
    };

    HopSpec hopSpecFor(const PetPersonality &p);

    LocomotionResult stepLocomotion(LocomotionState &st, const MoveIntent &in, PetPhysicsState &phys,
                                    const PetPersonality &p, const JumpAbility &jump, LocomotionEnv &le, float dt);
} // namespace xell::pets
