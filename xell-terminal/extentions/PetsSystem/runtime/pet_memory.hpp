#pragma once
// Layer 1 memory (session + per pet) and Layer 2 drives (homeostasis).

#include "pet_types.hpp"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <unordered_map>

namespace xell::pets
{
    struct DiagnosticMemory
    {
        bool active = false;
        glm::vec2 pos{0.0f};
        float ttl = 0.0f;
        entt::entity claimedBy = entt::null; // only this pet investigates
    };

    // A decaying point of interest (build, diagnostic, save, breakpoint, output burst).
    struct EventPulse
    {
        glm::vec2 pos{0.0f};
        float amp = 0.0f;
        float age = 0.0f;
        float tau = 6.0f;
        float sigma = 160.0f;
        bool alive = false;
    };

    // Shared by all pets: what the user / IDE has been doing.
    struct SessionMemory
    {
        // builds
        int buildFailStreak = 0;
        bool buildRunning = false;
        float buildElapsed = 0.0f;
        float sinceBuildEnded = 1.0e9f;

        DiagnosticMemory diagnostic;

        // debugger
        bool breakpointActive = false;
        glm::vec2 breakpointPos{0.0f};
        float breakpointElapsed = 0.0f;

        // typing / deep coding flow (needs CaretMoved + TextEdited from the IDE)
        bool caretKnown = false;
        glm::vec2 caretPos{0.0f};
        float sinceTyping = 1.0e9f;
        float typingRate = 0.0f; // ~edits per second (EMA)
        float flowSeconds = 0.0f;
        bool inFlow = false;

        // user's "mind": EMA of where they actually work + how active they are (0..1)
        bool mindKnown = false;
        glm::vec2 mindPos{0.0f};
        float activityEnergy = 0.0f;
        float sinceMouseInput = 1.0e9f;

        // fixed ring of decaying event pulses (no heap)
        std::array<EventPulse, kMaxPulses> pulses{};
        int pulseHead = 0;

        float idleSinceInput = 0.0f;
        float sinceFileSaved = 1.0e9f;
        bool quietMode = false;

        void update(float dt);
        void noteCaret(glm::vec2 caret);
        void noteTyping(glm::vec2 caret);
        void noteMouse();
        void addPulse(glm::vec2 pos, float amp, float tau, float sigma = 160.0f);
    };

    // Places a pet remembers: a coarse grid over the window in normalised coordinates (so layout
    // changes don't invalidate it). Good experiences deposit +, bad ones -, everything fades.
    struct PlaceMap
    {
        static constexpr int kW = 24;
        static constexpr int kH = 14;
        std::array<float, kW * kH> v{};

        void deposit(glm::vec2 uv, float amount, float sigma); // gaussian splat, uv in 0..1
        float valueAt(glm::vec2 uv) const;                     // bilinear, -1..1
        void decay(float dt, float halfLifeSec);
    };

    // Where a pet recently lingered (boredom repulsion).
    struct RestSpot
    {
        glm::vec2 pos{0.0f};
        double lastTime = 0.0;
        float dwell = 0.0f; // seconds spent here
        bool valid = false;
    };

    // Per pet. Survives toggling a species off and on again (stashed by the controller).
    struct PetMemory
    {
        // drives (0..1)
        float energy = 1.0f;
        float socialDrive = 0.3f;
        float affection = 0.3f;
        float annoyance = 0.0f;
        float focusRespect = 0.0f;
        float mischief = 0.2f;
        float treatCraving = 0.5f;
        float teaseLevel = 0.0f;

        // timers (seconds)
        float avoidCursorTimer = 0.0f;
        float socialCooldown = 5.0f;

        // mood (-1..1): valence = happy / grumpy, arousal = lively / tired. Perception only:
        // it feeds the utilities, it never picks an action by itself.
        float valence = 0.1f;
        float arousal = 0.2f;
        float moodKick = 0.0f; // recent felt events (+ petting, - shoo), fades
        float humTimer = 8.0f;
        float huffTimer = 8.0f;

        // how much it likes each species (-1..1); its own entry is unused
        std::array<float, kSpeciesCount> liking{};
        bool likingSeeded = false;
        entt::entity curledWith = entt::null; // napping beside this pet (shared Zzz)

        PlaceMap places;

        // brief glances (sympathy, diagnostics elsewhere, save twitch)
        float glanceTimer = 0.0f;
        glm::vec2 glancePoint{0.0f};
        entt::entity glanceEntity = entt::null;

        // recent rest spots (fixed ring)
        std::array<RestSpot, kMaxRestSpots> rest{};
        int restHead = 0;
        float stillTimer = 0.0f;

        // how 'done' the pet is with each idle goal (0 fresh .. 1 bored of it); see brain::pickGoal
        std::array<float, 8> goalSatiation{};

        // learned handling of things in the way: wait / hop over / detour (seeded from personality)
        std::array<float, 3> obstacleAffinity{0.0f, 0.0f, 0.0f};
        bool obstacleSeeded = false;
        std::array<int, 3> obstacleTries{0, 0, 0};
        std::array<int, 3> obstacleWins{0, 0, 0};

        void seedObstacleAffinity(const PetPersonality &p);
        // reward 0..1; moves the affinity toward it at the personality's learn rate
        void learnObstacle(int action, float reward, float rate);

        void noteRest(glm::vec2 p, bool stationary, double now, float dt);
        void kick(float valenceDelta);
        void seedLiking(const PetPersonality &p);
        void adjustLiking(PetSpecies other, float delta);
        float likingOf(PetSpecies other) const { return liking[static_cast<std::size_t>(other)]; }
        void glanceAt(glm::vec2 p, float seconds);
        void glanceAt(entt::entity e, float seconds);
    };

    struct DriveInputs
    {
        bool moving = false;
        bool sleeping = false;
        bool petted = false;
        bool teased = false;
        float teaseIntensity = 0.0f;
        float idleSinceInput = 0.0f;
        bool inFlow = false;
        float placeValue = 0.0f;  // remembered value of where it stands (-1..1)
        float userActivity = 0.0f; // 0..1
        bool companyNear = false;  // another pet close by
    };

    void updateDrives(PetMemory &m, const PetPersonality &p, const DriveInputs &in, float dt);
} // namespace xell::pets
