#pragma once
// Layer 1 memory (session + per pet) and Layer 2 drives (homeostasis).

#include "pet_types.hpp"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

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

        float idleSinceInput = 0.0f;
        float sinceFileSaved = 1.0e9f;
        bool quietMode = false;

        void update(float dt);
        void noteCaret(glm::vec2 caret);
        void noteTyping(glm::vec2 caret);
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

        // home bed
        std::unordered_map<SurfaceId, float> sleepSeconds;
        SurfaceId favoriteSurface{};
        bool hasFavorite = false;

        // brief glances (sympathy, diagnostics elsewhere, save twitch)
        float glanceTimer = 0.0f;
        glm::vec2 glancePoint{0.0f};
        entt::entity glanceEntity = entt::null;

        void noteSleepOn(SurfaceId id, float dt);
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
    };

    void updateDrives(PetMemory &m, const PetPersonality &p, const DriveInputs &in, float dt);
} // namespace xell::pets
