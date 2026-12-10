#include "pet_memory.hpp"

#include <algorithm>
#include <cmath>

namespace xell::pets
{
    namespace
    {
        constexpr float kTypingDecay = 0.35f; // per second; increment == decay -> rate ~= edits/sec
        constexpr float kFlowRate = 1.2f;     // edits/sec that counts as "typing steadily"
        constexpr float kFlowEnterSec = 10.0f;
        constexpr float kFlowExitIdleSec = 4.0f;

        float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
    } // namespace

    void SessionMemory::update(float dt)
    {
        idleSinceInput += dt;
        sinceFileSaved += dt;
        sinceTyping += dt;

        if (buildRunning)
            buildElapsed += dt;
        else
            sinceBuildEnded += dt;

        if (breakpointActive)
            breakpointElapsed += dt;

        if (diagnostic.active)
        {
            diagnostic.ttl -= dt;
            if (diagnostic.ttl <= 0.0f)
            {
                diagnostic.active = false;
                diagnostic.claimedBy = entt::null;
            }
        }

        typingRate *= std::exp(-kTypingDecay * dt);
        if (typingRate > kFlowRate && sinceTyping < 1.5f)
            flowSeconds += dt;
        else
            flowSeconds = std::max(0.0f, flowSeconds - 2.0f * dt);

        if (flowSeconds >= kFlowEnterSec)
            inFlow = true;
        if (sinceTyping > kFlowExitIdleSec)
            inFlow = false;
    }

    void SessionMemory::noteCaret(glm::vec2 caret)
    {
        caretKnown = true;
        caretPos = caret;
        idleSinceInput = 0.0f;
    }

    void SessionMemory::noteTyping(glm::vec2 caret)
    {
        noteCaret(caret);
        typingRate += kTypingDecay;
        sinceTyping = 0.0f;
    }

    void PetMemory::noteSleepOn(SurfaceId id, float dt)
    {
        float &t = sleepSeconds[id];
        t += dt;
        if (!hasFavorite || (id != favoriteSurface && t > sleepSeconds[favoriteSurface]))
        {
            favoriteSurface = id;
            hasFavorite = true;
        }
    }

    void PetMemory::glanceAt(glm::vec2 p, float seconds)
    {
        glancePoint = p;
        glanceEntity = entt::null;
        glanceTimer = seconds;
    }

    void PetMemory::glanceAt(entt::entity e, float seconds)
    {
        glanceEntity = e;
        glanceTimer = seconds;
    }

    void updateDrives(PetMemory &m, const PetPersonality &p, const DriveInputs &in, float dt)
    {
        m.energy += (in.moving ? -0.025f : in.sleeping ? 0.09f : 0.03f) * dt;
        if (in.petted)
            m.energy += 0.06f * dt;

        m.socialDrive += 0.03f * (0.5f + p.sociability) * dt;

        if (in.petted)
            m.affection += 0.12f * dt;
        m.affection += (0.3f - m.affection) * 0.002f * dt; // very slow drift back to baseline

        m.annoyance -= (in.petted ? 0.2f : 0.05f) * dt;

        m.focusRespect += (in.inFlow ? 0.25f : -0.1f) * dt;

        float mis = 0.0f;
        if (in.idleSinceInput > 15.0f)
            mis += 0.008f; // slowly gets ideas when you're away
        if (in.teased)
            mis += 0.15f * in.teaseIntensity;
        if (in.petted)
            mis -= 0.1f;
        if (in.inFlow)
            mis -= 0.05f;
        m.mischief += mis * (mis > 0.0f ? p.mischiefGain : 1.0f) * dt;

        m.treatCraving += 0.01f * dt;
        m.teaseLevel = in.teased ? std::max(m.teaseLevel, in.teaseIntensity) : m.teaseLevel - 0.25f * dt;

        m.avoidCursorTimer = std::max(0.0f, m.avoidCursorTimer - dt);
        m.socialCooldown = std::max(0.0f, m.socialCooldown - dt);
        m.glanceTimer = std::max(0.0f, m.glanceTimer - dt);

        m.energy = clamp01(m.energy);
        m.socialDrive = clamp01(m.socialDrive);
        m.affection = clamp01(m.affection);
        m.annoyance = clamp01(m.annoyance);
        m.focusRespect = clamp01(m.focusRespect);
        m.mischief = clamp01(m.mischief);
        m.treatCraving = clamp01(m.treatCraving);
        m.teaseLevel = clamp01(m.teaseLevel);
    }
} // namespace xell::pets
