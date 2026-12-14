#pragma once
// Tier 2: two-pet interactions (Nuzzle, Poke, CurlUp, Tag, StepAway).
//
// This is NOT a second decision maker. Each pet decides for itself:
//   - the initiator's brain scores propose() inside pickGoal, next to Patrol / Explore / Sleep...,
//     and only if Social wins does it call begin();
//   - the partner gets a SocialInvite / Poked stimulus and answers with its own utility (join or
//     refuse) through the normal tier rules.
// The director only runs the agreed scripts and reports outcomes back into both memories.

#include "pet_brain.hpp"

#include <entt/entt.hpp>

#include <vector>

namespace xell::pets
{
    class SocialDirector
    {
    public:
        // Drops sessions whose pets have moved on. Call once per frame, before brains tick.
        void update(BrainWorld &w, float dt);

        // Pure scoring, changes nothing: the best interaction `self` could start right now.
        SocialProposal propose(const BrainWorld &w, entt::entity self) const;
        // How much `self` wants `kind` with `other` (as initiator, or answering an invitation).
        float utility(const BrainWorld &w, SocialKind kind, entt::entity self, entt::entity other, bool asInitiator) const;

        // From brain::enter(Social): start what pickGoal chose / take part in what we accepted.
        bool begin(BrainWorld &w, entt::entity self, const SocialProposal &p);
        bool join(BrainWorld &w, entt::entity self, entt::entity initiator, SocialKind kind);
        // The partner said no (busy = it simply couldn't; no hard feelings).
        void declined(BrainWorld &w, entt::entity partner, entt::entity initiator, bool busy);

        // Drives one participant. Returns false when the session is over for this pet.
        bool tickParticipant(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt);
        // What the session wants this pet to show (hearts between nuzzlers, ...).
        Expression expressionFor(entt::entity self) const;

        void abortFor(entt::entity e);
        bool involved(entt::entity e) const;
        // In a session with anyone other than `except` (being asked by `except` doesn't count).
        bool busyWithOther(entt::entity e, entt::entity except) const;
        entt::entity partnerOf(entt::entity e) const;
        SocialKind kindOf(entt::entity e) const;
        void clear() { sessions_.clear(); }

    private:
        struct Session
        {
            SocialKind kind = SocialKind::None;
            entt::entity a = entt::null; // initiator (drives the phases)
            entt::entity b = entt::null; // partner
            int phase = 0;
            float phaseTime = 0.0f;
            bool awaiting = false; // invitation / poke sent, no answer yet
            bool bJoined = false;  // partner's behaviour is Social
            bool declined = false;
            bool declinedBusy = false;
            bool done = false;
            float side = 1.0f;
            bool hasFlee = false;
            SurfaceId fleeSurface{};
            float fleeX = 0.0f;
            float noteTimer = 0.0f;
        };

        Session *find(entt::entity e);
        const Session *find(entt::entity e) const;
        void finish(BrainWorld &w, Session &s, bool wentWell);
        void pickFlee(BrainWorld &w, Session &s, entt::entity runner, entt::entity chaser);
        // centre-to-centre distance for two pets standing side by side
        static float socialTuningGap(const BrainWorld &w, const PetComponent &a, const PetComponent &b);

        bool tickNuzzle(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys);
        bool tickPoke(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys);
        bool tickCurl(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys);
        bool tickTag(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt);
        bool tickStepAway(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys);

        std::vector<Session> sessions_;
    };
} // namespace xell::pets
