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

#include <cmath>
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
        SurfaceShifted,
        SocialInvite, // another pet asks to do something together (from, social)
        Poked         // another pet poked this one (from)
    };

    // Pet-to-pet interactions. Chosen by the initiator's own utility (pickGoal), joined or
    // refused by the partner's own utility (its inbox). SocialDirector only runs the scripts.
    enum class SocialKind : std::uint8_t
    {
        None = 0,
        Nuzzle,  // happy + happy
        Poke,    // lively + playful vs tired / asleep
        CurlUp,  // tired: nap beside a sleeping friend
        Tag,     // lively + lively
        StepAway // grumpy and someone is too close
    };
    const char *socialKindName(SocialKind k);

    struct SocialProposal
    {
        SocialKind kind = SocialKind::None;
        entt::entity partner = entt::null;
        float utility = 0.0f;
    };

    struct Stimulus
    {
        StimulusType type = StimulusType::FileSaved;
        glm::vec2 pos{0.0f};
        double when = 0.0;
        entt::entity from = entt::null;
        SocialKind social = SocialKind::None;
    };

    // What the pet shows right now. Set by the brain every tick; EmoteSystem only draws it.
    struct Expression
    {
        EmoteKind kind = EmoteKind::None;
        entt::entity target = entt::null; // shared emote with this pet (hearts between, Zzz together)
    };

    // Procedural squash / lean applied when compositing the sprite (purring, breathing).
    struct BodyPose
    {
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float leanDeg = 0.0f; // + = clockwise, pivots on the feet
    };

    struct PetComponent
    {
        PetSpecies species = PetSpecies::Cat;
        PetPersonality personality{};
        PetMemory memory{};
        std::uint32_t agentId = 0; // id in PetEnvironment's agent list (set by the controller)
        PetBounds bounds{};        // measured once per species, cached by the controller
        glm::vec2 headUV{0.5f, 0.4f}; // head bone in sprite space (0..1), refreshed each animation frame
        bool headKnown = false;

        // --- what it shows (brain -> EmoteSystem) ---
        Expression expression{};
        std::uint32_t burstSeq = 0; // bumps for each one-shot emote (huff, spark, hum)
        EmoteKind burstKind = EmoteKind::None;
        entt::entity burstTarget = entt::null;

        // --- social: what pickGoal chose / which invitation it accepted ---
        SocialProposal pendingSocial{};
        entt::entity joinFrom = entt::null;
        SocialKind joinKind = SocialKind::None;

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
        float purrBlend = 0.0f; // 0..1: how much the petting pleasure shows right now
        float purrPhase = 0.0f;
        float breathePhase = 0.0f;
        float wagPhase = 0.0f;
        float flutterPhase = 0.0f;
        float wingPhase = 0.0f;
        float tiltSmoothed = 0.0f; // -1..1: which side of the pet the hand is on
        float leanSmoothed = 0.0f;
        BodyPose body{};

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
        const SocialTuning *socialTuning = nullptr; // nullptr = built-in defaults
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
        // A hop that lands back on the surface it started from (cheers, tricks, evasions).
        void moveHop(PetComponent &pet, float landX, float height, bool glide = false);
        // A hop onto another surface (only that surface may catch it).
        void moveHopTo(PetComponent &pet, SurfaceId surface, float x, bool glide = false);
        void lookAt(PetComponent &pet, glm::vec2 p, float weight);
        void faceTowards(PetComponent &pet, const PetPhysicsState &self, float otherX);
        float randf(PetComponent &pet, float a, float b);
        JumpAbility jumpAbility(const PetPersonality &p);
        glm::vec2 headPos(const BrainWorld &w, const PetPhysicsState &phys);
        bool isSleeping(const PetComponent &pet);
        const SocialTuning &socialTuning(const BrainWorld &w);
        // petPleasure scaled by mood (a happy pet enjoys it more), 0..1
        float petPleasure(const PetComponent &pet);
        // A one-shot emote (huff, spark, hum); target = the pet it is about, if any.
        void burst(PetComponent &pet, EmoteKind kind, entt::entity target = entt::null);
        // Remembered places: where the pet stands in window-normalised coordinates.
        glm::vec2 placeUV(const BrainWorld &w, const PetPhysicsState &phys);
        void rememberPlace(const BrainWorld &w, PetComponent &pet, const PetPhysicsState &phys, float amount);
        inline float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }
        float impulseScale(const BrainWorld &w);
        PickQuery makePick(const BrainWorld &w, const PetComponent &pet, const PetPhysicsState &phys);
        BodyBox bodyBox(const PetComponent &pet, const PetPhysicsState &phys);
        HopRoom hopRoom(const BrainWorld &w, const PetComponent &pet, const PetPhysicsState &phys);
        // An in-place hop when there's room for it here; otherwise a happy call instead (the
        // hop is never even tried, so the behaviour's phases still advance).
        void hopInPlace(const BrainWorld &w, PetComponent &pet, const PetPhysicsState &phys, float height,
                        bool glide = false);
        // Stable non-zero id of a pet in PetEnvironment's agent list.
        inline std::uint32_t agentIdOf(entt::entity e)
        {
            return e == entt::null ? 0u : static_cast<std::uint32_t>(entt::to_integral(e)) + 1u;
        }
    } // namespace brain
} // namespace xell::pets
