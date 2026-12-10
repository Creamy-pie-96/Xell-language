#pragma once
// Tier 2: two-pet micro-scripts (Tag, JoinNap, WakeUpPoke).
// The director starts sessions; each participant's brain calls tickParticipant
// while its behaviour is Behaviour::Social.

#include "pet_brain.hpp"

#include <entt/entt.hpp>

#include <vector>

namespace xell::pets
{
    class SocialDirector
    {
    public:
        // Validate running sessions and maybe start new ones. Call once per frame, before brains tick.
        void update(BrainWorld &w, float dt);

        // Drives one participant. Returns false when the session is over for this pet.
        bool tickParticipant(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt);

        void abortFor(entt::entity e);
        bool involved(entt::entity e) const;
        void clear() { sessions_.clear(); }

    private:
        enum class Type : std::uint8_t
        {
            Tag,
            JoinNap,
            WakeUpPoke
        };

        struct Session
        {
            Type type = Type::Tag;
            entt::entity a = entt::null; // initiator (drives the phases)
            entt::entity b = entt::null; // partner
            int phase = 0;
            float phaseTime = 0.0f;
            bool bJoined = false; // partner's behaviour is Social
            bool done = false;
            float side = 1.0f;
            bool hasFlee = false;
            SurfaceId fleeSurface{};
            float fleeX = 0.0f;
        };

        Session *find(entt::entity e);
        void tryStart(BrainWorld &w);
        void finish(BrainWorld &w, Session &s, float initiatorCooldown = 20.0f);
        void pickFlee(BrainWorld &w, Session &s, entt::entity runner, entt::entity chaser);

        bool tickTag(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys);
        bool tickNap(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys);
        bool tickPoke(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys);

        std::vector<Session> sessions_;
        float scanTimer_ = 2.0f;
    };
} // namespace xell::pets
