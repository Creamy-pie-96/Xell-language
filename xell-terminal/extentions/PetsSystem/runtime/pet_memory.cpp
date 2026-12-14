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
        sinceMouseInput += dt;
        activityEnergy *= std::exp(-dt / 6.0f);
        for (auto &pl : pulses)
        {
            if (!pl.alive)
                continue;
            pl.age += dt;
            if (pl.age > pl.tau * 4.0f)
                pl.alive = false;
        }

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

    namespace
    {
        void feedMind(SessionMemory &s, glm::vec2 p, float energyGain)
        {
            if (!s.mindKnown)
            {
                s.mindPos = p;
                s.mindKnown = true;
            }
            else
                s.mindPos += (p - s.mindPos) * 0.25f; // EMA
            s.activityEnergy = std::min(1.0f, s.activityEnergy + energyGain);
        }
    } // namespace

    void SessionMemory::noteCaret(glm::vec2 caret)
    {
        caretKnown = true;
        caretPos = caret;
        idleSinceInput = 0.0f;
        // Streaming output moves the terminal caret too: only count it as the user's focus
        // when they are actually typing or using the mouse.
        if (sinceTyping < 0.5f || sinceMouseInput < 0.5f)
            feedMind(*this, caret, 0.08f);
    }

    void SessionMemory::noteTyping(glm::vec2 caret)
    {
        caretKnown = true;
        caretPos = caret;
        idleSinceInput = 0.0f;
        typingRate += kTypingDecay;
        sinceTyping = 0.0f;
        feedMind(*this, caret, 0.15f);
    }

    void SessionMemory::noteMouse()
    {
        sinceMouseInput = 0.0f;
    }

    void SessionMemory::addPulse(glm::vec2 pos, float amp, float tau, float sigma)
    {
        EventPulse &pl = pulses[static_cast<std::size_t>(pulseHead)];
        pl = {pos, amp, 0.0f, tau, sigma, true};
        pulseHead = (pulseHead + 1) % kMaxPulses;
    }

    void PetMemory::noteRest(glm::vec2 p, bool stationary, double now, float dt)
    {
        if (!stationary)
        {
            stillTimer = 0.0f;
            return;
        }
        stillTimer += dt;
        if (stillTimer < 1.5f)
            return;
        for (auto &r : rest)
        {
            if (r.valid && glm::length(r.pos - p) < 60.0f)
            {
                r.dwell += dt;
                r.lastTime = now;
                return;
            }
        }
        rest[static_cast<std::size_t>(restHead)] = {p, now, 0.0f, true};
        restHead = (restHead + 1) % kMaxRestSpots;
    }

    void PetMemory::seedObstacleAffinity(const PetPersonality &p)
    {
        if (obstacleSeeded)
            return;
        obstacleAffinity = {p.obstacleWait, p.obstacleHop, p.obstacleDetour};
        obstacleSeeded = true;
    }

    void PetMemory::learnObstacle(int action, float reward, float rate)
    {
        if (action < 0 || action > 2)
            return;
        const auto i = static_cast<std::size_t>(action);
        obstacleAffinity[i] += std::clamp(rate, 0.0f, 1.0f) * (clamp01(reward) - obstacleAffinity[i]);
        obstacleTries[i] += 1;
        if (reward > 0.5f)
            obstacleWins[i] += 1;
    }

    void PlaceMap::deposit(glm::vec2 uv, float amount, float sigma)
    {
        if (amount == 0.0f || sigma <= 0.0f)
            return;
        const float s2 = 2.0f * sigma * sigma;
        const int rx = static_cast<int>(std::ceil(3.0f * sigma * kW)), ry = static_cast<int>(std::ceil(3.0f * sigma * kH));
        const int cx = static_cast<int>(uv.x * kW), cy = static_cast<int>(uv.y * kH);
        for (int y = std::max(0, cy - ry); y <= std::min(kH - 1, cy + ry); ++y)
            for (int x = std::max(0, cx - rx); x <= std::min(kW - 1, cx + rx); ++x)
            {
                const glm::vec2 c{(x + 0.5f) / kW, (y + 0.5f) / kH};
                const glm::vec2 d = c - uv;
                float &cell = v[static_cast<std::size_t>(y * kW + x)];
                cell = std::clamp(cell + amount * std::exp(-glm::dot(d, d) / s2), -1.0f, 1.0f);
            }
    }

    float PlaceMap::valueAt(glm::vec2 uv) const
    {
        const float fx = std::clamp(uv.x * kW - 0.5f, 0.0f, kW - 1.0f);
        const float fy = std::clamp(uv.y * kH - 0.5f, 0.0f, kH - 1.0f);
        const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
        const int x1 = std::min(x0 + 1, kW - 1), y1 = std::min(y0 + 1, kH - 1);
        const float tx = fx - x0, ty = fy - y0;
        auto at = [&](int x, int y) { return v[static_cast<std::size_t>(y * kW + x)]; };
        return (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
    }

    void PlaceMap::decay(float dt, float halfLifeSec)
    {
        const float k = std::exp(-dt * 0.69314718f / std::max(1.0f, halfLifeSec));
        for (float &c : v)
            c *= k;
    }

    void PetMemory::kick(float valenceDelta)
    {
        moodKick = std::clamp(moodKick + valenceDelta, -1.5f, 1.5f);
    }

    void PetMemory::seedLiking(const PetPersonality &p)
    {
        if (likingSeeded)
            return;
        liking.fill(p.likingBaseline);
        likingSeeded = true;
    }

    void PetMemory::adjustLiking(PetSpecies other, float delta)
    {
        // Diminishing returns: the closer to a strong feeling, the less one more event moves it.
        float &l = liking[static_cast<std::size_t>(other)];
        l = std::clamp(l + delta * (delta > 0.0f ? 1.0f - l : 1.0f + l), -1.0f, 1.0f);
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
        // Asleep it recharges; awake it slowly tires, faster when moving (all per species).
        m.energy += (in.sleeping ? p.sleepRecharge : -(p.awakeDrain + (in.moving ? p.moveDrain : 0.0f))) * dt;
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

        // ---- mood: a smoothed weighted sum of the drives (all weights per species) ----
        if (in.petted)
            m.kick(p.kickPetted * dt);
        m.moodKick *= std::exp(-dt / std::max(0.5f, p.moodKickTauSec));
        float tv = p.valBaseline + p.valAffection * (m.affection - 0.3f) - p.valAnnoyance * m.annoyance +
                   p.valEnergy * (m.energy - 0.5f) + p.valPlace * in.placeValue + p.valEvents * m.moodKick;
        // centred inputs: an ordinary moment sits near the baseline
        float ta = p.aroBaseline + p.aroEnergy * (m.energy - 0.6f) + p.aroMischief * (m.mischief - 0.2f) +
                   p.aroSocial * (in.companyNear ? m.socialDrive - 0.3f : 0.0f) + p.aroActivity * in.userActivity;
        if (in.sleeping)
            ta -= 0.6f; // dozing is as calm as it gets
        const float k = 1.0f - std::exp(-dt / std::max(0.1f, p.moodTauSec));
        m.valence += (std::clamp(tv, -1.0f, 1.0f) - m.valence) * k;
        m.arousal += (std::clamp(ta, -1.0f, 1.0f) - m.arousal) * k;

        // ---- what it learned fades slowly ----
        m.seedLiking(p);
        for (float &l : m.liking)
            l += (p.likingBaseline - l) * std::min(1.0f, dt / std::max(1.0f, p.likingTauSec));
        m.places.decay(dt, p.placeHalfLifeSec);
        m.humTimer = std::max(0.0f, m.humTimer - dt);
        m.huffTimer = std::max(0.0f, m.huffTimer - dt);
    }
} // namespace xell::pets
