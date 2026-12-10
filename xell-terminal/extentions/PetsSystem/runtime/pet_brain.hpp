#pragma once
// Layer 3: priority tiers + utility arbitration + per-behaviour state machines.

#include "pet_animator.hpp"
#include "pet_cursor.hpp"
#include "pet_cursor_zones.hpp"
#include "pet_environment.hpp"
#include "pet_locomotion.hpp"
#include "pet_memory.hpp"
#include "pet_navigator.hpp"
#include "pet_renderer.hpp"
#include "pet_types.hpp"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <random>
#include <vector>

namespace xell::pets
{
    class SocialDirector;

    enum class StimulusType : std::uint8_t
    {
        FileSaved,
        BuildStarted,
        BuildPassed,
        BuildParty,
        BuildFailed,
        BuildComfort,
        DiagnosticAssigned,
        BreakpointHit,
        DebugContinued,
        SurfaceShifted
    };

    struct Stimulus
    {
        StimulusType type = StimulusType::FileSaved;
        glm::vec2 pos{0.0f};
        double when = 0.0;
    };

    struct PetComponent
    {
        PetSpecies species = PetSpecies::Cat;
        PetPersonality personality{};
        PetMemory memory{};

        // --- current behaviour ---
        Behaviour behaviour = Behaviour::None;
        Behaviour nextHint = Behaviour::None; // preferred next behaviour (set by social scripts)
        bool hintInPlace = false;
        float timer = 0.0f;
        float elapsed = 0.0f;
        float phaseTime = 0.0f;
        float reconsiderTimer = 0.0f;
        float caretCheckCooldown = 0.0f;
        int phase = 0;
        int counter = 0;
        glm::vec2 anchor{0.0f};
        double partyStart = 0.0;
        bool patrolRight = true;
        float purrTimer = 0.0f;

        // --- locomotion ---
        MoveIntent move{};
        LocomotionState loco{};
        LocomotionResult lastLoco{};
        bool attachedToCursor = false;

        // --- perception scratch ---
        CursorZoneState zone{};
        GestureResult gesture{};
        float cursorSpeed = 0.0f;

        // --- head / yaw ---
        bool lookOverride = false;
        glm::vec2 lookPoint{0.0f};
        float lookWeight = 0.9f;
        float lookSmoothed = 0.0f;
        glm::vec2 lastLookTarget{0.0f};
        bool yawOverride = false;
        float yawTarget = 0.0f;

        // --- animation ---
        const char *restClip = "idle";
        bool restLoop = true;
        const char *currentClip = nullptr;
        const char *overlayClip = nullptr;
        float overlayTimer = 0.0f;

        std::vector<Stimulus> inbox;
        std::minstd_rand rng{};

        PetAnimator animator;
        PetRenderTarget renderTarget;
    };

    // Everything a brain tick may read or write outside its own components.
    struct BrainWorld
    {
        entt::registry &registry;
        PetEnvironment &env;
        const PetNavigator &nav;
        const CursorTracker &cursor;
        SessionMemory &session;
        SocialDirector &social;
        std::vector<xterm::SurfaceImpulse> &impulses;
        std::vector<entt::entity> &hardLandings;
        double now = 0.0;
        float displaySizePx = 96.0f;
    };

    namespace brain
    {
        void tick(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt);

        bool accepts(const PetComponent &pet, Behaviour b);
        bool tryTransition(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, Behaviour b);
        void transition(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, Behaviour b);

        // helpers shared with the social director
        void setRest(PetComponent &pet, const char *clip, bool loop, bool restart = false);
        void playOverlay(PetComponent &pet, const char *clip, float seconds);
        void moveStay(PetComponent &pet);
        void moveWalk(PetComponent &pet, float x, bool run);
        void moveGoTo(PetComponent &pet, SurfaceId surface, float x, bool run, bool glide = false);
        void moveJump(PetComponent &pet, glm::vec2 p, bool glide = false);
        void lookAt(PetComponent &pet, glm::vec2 p, float weight);
        void faceTowards(PetComponent &pet, const PetPhysicsState &self, float otherX);
        float randf(PetComponent &pet, float a, float b);
        JumpAbility jumpAbility(const PetPersonality &p);
        glm::vec2 headPos(const BrainWorld &w, const PetPhysicsState &phys);
        bool isSleeping(const PetComponent &pet);
        float impulseScale(const BrainWorld &w);
        PickQuery makePick(const PetComponent &pet, const PetPhysicsState &phys);
    } // namespace brain
} // namespace xell::pets
