#include "pet_social.hpp"

#include <algorithm>
#include <cmath>

namespace xell::pets
{
    namespace
    {
        glm::vec2 posOf(const PetPhysicsState &p) { return {p.x, p.y}; }
        SurfaceId surfaceOf(const PetPhysicsState &p) { return static_cast<SurfaceId>(p.currentSurfaceId); }

        bool freeForSocial(const PetComponent &pet, const PetPhysicsState &phys)
        {
            return tierOf(pet.behaviour) >= Tier::Goal && phys.onGround && !pet.attachedToCursor;
        }
    } // namespace

    SocialDirector::Session *SocialDirector::find(entt::entity e)
    {
        for (auto &s : sessions_)
            if (!s.done && (s.a == e || s.b == e))
                return &s;
        return nullptr;
    }

    bool SocialDirector::involved(entt::entity e) const
    {
        for (const auto &s : sessions_)
            if (!s.done && (s.a == e || s.b == e))
                return true;
        return false;
    }

    void SocialDirector::abortFor(entt::entity e)
    {
        for (auto &s : sessions_)
            if (s.a == e || s.b == e)
                s.done = true;
    }

    void SocialDirector::finish(BrainWorld &w, Session &s, float initiatorCooldown)
    {
        s.done = true;
        if (auto *pa = w.registry.try_get<PetComponent>(s.a))
        {
            pa->memory.socialCooldown = initiatorCooldown;
            pa->memory.socialDrive = 0.1f;
            pa->memory.mischief *= 0.5f;
        }
        if (auto *pb = w.registry.try_get<PetComponent>(s.b))
            pb->memory.socialCooldown = std::max(pb->memory.socialCooldown, 6.0f);
    }

    void SocialDirector::pickFlee(BrainWorld &w, Session &s, entt::entity runner, entt::entity chaser)
    {
        auto &pr = w.registry.get<PetComponent>(runner);
        auto &phr = w.registry.get<PetPhysicsState>(runner);
        const auto &phc = w.registry.get<PetPhysicsState>(chaser);

        PickQuery q = brain::makePick(pr, phr);
        q.excludeCurrent = true;
        q.avoid = posOf(phc);
        q.avoidRadius = 120.0f;

        // Prefer somewhere at least two hops away.
        const NavSurface *best = nullptr;
        std::vector<SurfaceId> route;
        for (int i = 0; i < 4 && !best; ++i)
        {
            const NavSurface *c = w.nav.pickPreferred(q, pr.rng);
            if (!c)
                break;
            if (w.nav.planRoute(surfaceOf(phr), c->id, q.jump, route) && route.size() >= 3)
                best = c;
            else if (i == 3)
                best = c;
        }
        s.hasFlee = best != nullptr;
        if (best)
        {
            s.fleeSurface = best->id;
            s.fleeX = best->center().x;
        }
        else
            s.fleeX = phr.x + (phr.x >= phc.x ? 200.0f : -200.0f);
    }

    void SocialDirector::update(BrainWorld &w, float dt)
    {
        // Drop finished or broken sessions.
        sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(),
                                       [&](Session &s) {
                                           if (s.done)
                                               return true;
                                           if (!w.registry.valid(s.a) || !w.registry.valid(s.b))
                                               return true;
                                           const auto &pa = w.registry.get<PetComponent>(s.a);
                                           if (pa.behaviour != Behaviour::Social)
                                               return true;
                                           if (s.bJoined && w.registry.get<PetComponent>(s.b).behaviour != Behaviour::Social)
                                               return true;
                                           return false;
                                       }),
                        sessions_.end());

        scanTimer_ -= dt;
        if (scanTimer_ <= 0.0f)
        {
            scanTimer_ = 1.0f;
            tryStart(w);
        }
    }

    void SocialDirector::tryStart(BrainWorld &w)
    {
        if (w.session.inFlow || w.session.quietMode)
            return; // never start games while the user is concentrating

        auto view = w.registry.view<PetComponent, PetPhysicsState>();
        for (auto a : view)
        {
            auto &pa = view.get<PetComponent>(a);
            auto &pha = view.get<PetPhysicsState>(a);
            if (involved(a) || !freeForSocial(pa, pha) || pa.memory.socialCooldown > 0.0f || brain::isSleeping(pa))
                continue;

            for (auto b : view)
            {
                if (b == a || involved(b))
                    continue;
                auto &pb = view.get<PetComponent>(b);
                auto &phb = view.get<PetPhysicsState>(b);
                const float dist = glm::length(posOf(pha) - posOf(phb));
                const bool bAsleep = brain::isSleeping(pb);

                // Wake-Up Poke: mischievous instigator vs sleeping friend
                if (bAsleep && pa.personality.playfulness >= 0.7f && pa.memory.mischief > 0.6f)
                {
                    Session s;
                    s.type = Type::WakeUpPoke;
                    s.a = a;
                    s.b = b;
                    s.side = pha.x <= phb.x ? 1.0f : -1.0f;
                    sessions_.push_back(s);
                    brain::transition(w, a, pa, pha, Behaviour::Social);
                    return;
                }

                // Synchronized nap: tired pet joins a sleeping one
                if (bAsleep && w.session.idleSinceInput > 30.0f && pa.memory.energy < 0.5f)
                {
                    Session s;
                    s.type = Type::JoinNap;
                    s.a = a;
                    s.b = b;
                    const NavSurface *bs = w.nav.find(surfaceOf(phb));
                    s.side = (bs && phb.x + 48.0f > bs->right() - 14.0f) ? -1.0f : 1.0f;
                    sessions_.push_back(s);
                    brain::transition(w, a, pa, pha, Behaviour::Social);
                    return;
                }

                // Tag: playful instigator with enough social drive and an awake partner nearby
                if (!bAsleep && pa.personality.playfulness >= 0.7f &&
                    pa.memory.socialDrive > 1.0f - pa.personality.sociability && freeForSocial(pb, phb) &&
                    pb.memory.socialCooldown <= 0.0f && dist < pa.personality.baseAwarenessPx * 2.5f)
                {
                    Session s;
                    s.type = Type::Tag;
                    s.a = a;
                    s.b = b;
                    s.bJoined = true;
                    sessions_.push_back(s);
                    brain::transition(w, a, pa, pha, Behaviour::Social);
                    brain::transition(w, b, pb, phb, Behaviour::Social);
                    return;
                }
            }
        }
    }

    bool SocialDirector::tickParticipant(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt)
    {
        Session *s = find(self);
        if (!s || !w.registry.valid(s->a) || !w.registry.valid(s->b))
            return false;
        if (self == s->a)
            s->phaseTime += dt;
        switch (s->type)
        {
        case Type::Tag: return tickTag(w, *s, self, pet, phys);
        case Type::JoinNap: return tickNap(w, *s, self, pet, phys);
        case Type::WakeUpPoke: return tickPoke(w, *s, self, pet, phys);
        }
        return false;
    }

    // Tag: run to partner -> tap -> partner flees two surfaces away while chased -> both sit facing each other.
    bool SocialDirector::tickTag(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
    {
        const bool isA = self == s.a;
        const entt::entity other = isA ? s.b : s.a;
        const auto &po = w.registry.get<PetPhysicsState>(other);
        const glm::vec2 otherHead{po.x, po.y - w.displaySizePx * 0.4f};
        const float dist = glm::length(posOf(phys) - posOf(po));

        switch (s.phase)
        {
        case 0: // approach
            if (isA)
            {
                if (po.onGround)
                    brain::moveGoTo(pet, surfaceOf(po), po.x, true, pet.personality.canGlide);
                brain::lookAt(pet, otherHead, 0.8f);
                if (dist < 46.0f && phys.onGround)
                {
                    s.phase = 1;
                    s.phaseTime = 0.0f;
                    brain::moveStay(pet);
                    brain::setRest(pet, "attack", false, true); // gentle tap
                    if (po.onGround)
                        w.impulses.push_back({po.currentSurfaceId, po.x, po.y, 2.5f * brain::impulseScale(w), 60.0f});
                }
                else if (s.phaseTime > 5.0f || pet.lastLoco.failed)
                {
                    finish(w, s);
                    return false;
                }
            }
            else
            {
                brain::moveStay(pet);
                brain::setRest(pet, "idle", true);
                brain::lookAt(pet, otherHead, 0.8f);
            }
            return true;

        case 1: // tap
            if (isA)
            {
                if (s.phaseTime > 0.5f)
                {
                    pickFlee(w, s, s.b, s.a);
                    s.phase = 2;
                    s.phaseTime = 0.0f;
                }
            }
            else
            {
                brain::setRest(pet, "call", false);
                brain::lookAt(pet, otherHead, 0.9f);
            }
            return true;

        case 2: // chase
            if (isA)
            {
                if (po.onGround)
                    brain::moveGoTo(pet, surfaceOf(po), po.x, true, pet.personality.canGlide);
                brain::setRest(pet, "idle", true);
                if (s.phaseTime > 3.5f)
                {
                    s.phase = 3;
                    s.phaseTime = 0.0f;
                }
            }
            else
            {
                if (s.hasFlee)
                    brain::moveGoTo(pet, s.fleeSurface, s.fleeX, true, pet.personality.canGlide);
                else
                    brain::moveWalk(pet, s.fleeX, true);
                brain::setRest(pet, "idle", true);
            }
            return true;

        case 3: // rest, facing each other
            brain::moveStay(pet);
            brain::setRest(pet, "sit", true);
            brain::faceTowards(pet, phys, po.x);
            brain::lookAt(pet, otherHead, 0.7f);
            if (isA && s.phaseTime > 1.5f)
            {
                finish(w, s);
                return false;
            }
            return true;

        default:
            return false;
        }
    }

    // JoinNap: walk to the sleeper's surface, lie down +-48px beside it.
    bool SocialDirector::tickNap(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
    {
        (void)phys;
        if (self != s.a)
            return false; // the sleeper never joins
        const auto &pb = w.registry.get<PetComponent>(s.b);
        const auto &phb = w.registry.get<PetPhysicsState>(s.b);
        if (!brain::isSleeping(pb) || !phb.onGround)
        {
            finish(w, s);
            return false;
        }
        brain::moveGoTo(pet, surfaceOf(phb), phb.x + s.side * 48.0f, false, pet.personality.canGlide);
        brain::setRest(pet, "idle", true);
        if (pet.lastLoco.arrived)
        {
            pet.nextHint = Behaviour::Sleep;
            pet.hintInPlace = true;
            finish(w, s, 20.0f);
            return false;
        }
        if (pet.lastLoco.failed || s.phaseTime > 12.0f)
        {
            finish(w, s);
            return false;
        }
        return true;
    }

    // WakeUpPoke: sneak over -> poke + ripple -> hop back; sleeper wakes, glares, then chases or dozes off.
    bool SocialDirector::tickPoke(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
    {
        const bool isA = self == s.a;
        auto &pb = w.registry.get<PetComponent>(s.b);
        auto &phb = w.registry.get<PetPhysicsState>(s.b);
        const auto &pha = w.registry.get<PetPhysicsState>(s.a);

        if (!isA)
        {
            // Sleeper, after being poked: hoot, glare at the instigator.
            brain::moveStay(pet);
            if (s.phaseTime > 0.6f)
                brain::setRest(pet, "sit", true);
            brain::faceTowards(pet, phys, pha.x);
            brain::lookAt(pet, {pha.x, pha.y - w.displaySizePx * 0.4f}, 0.9f);
            return true;
        }

        const glm::vec2 bHead{phb.x, phb.y - w.displaySizePx * 0.4f};
        switch (s.phase)
        {
        case 0: // sneak (walk, not run)
            if (!s.bJoined && !brain::isSleeping(pb))
            {
                finish(w, s);
                return false;
            }
            brain::moveGoTo(pet, surfaceOf(phb), phb.x - s.side * 40.0f, false, pet.personality.canGlide);
            brain::setRest(pet, "idle", true);
            brain::lookAt(pet, bHead, 0.6f);
            if (pet.lastLoco.arrived || (glm::length(posOf(phys) - posOf(phb)) < 50.0f && phys.onGround))
            {
                s.phase = 1;
                s.phaseTime = 0.0f;
                brain::moveStay(pet);
                brain::setRest(pet, "attack", false, true);
                if (phb.onGround)
                    w.impulses.push_back({phb.currentSurfaceId, phb.x, phb.y, 3.0f * brain::impulseScale(w), 60.0f});
            }
            else if (pet.lastLoco.failed || s.phaseTime > 10.0f)
            {
                finish(w, s);
                return false;
            }
            return true;

        case 1: // poke lands -> sleeper wakes
            if (s.phaseTime > 0.4f)
            {
                if (tierOf(pb.behaviour) >= Tier::Social)
                {
                    brain::transition(w, s.b, pb, phb, Behaviour::Social);
                    brain::setRest(pb, "call", false, true);
                    s.bJoined = true;
                }
                s.phase = 2;
                s.phaseTime = 0.0f;
                brain::moveJump(pet, {phys.x - s.side * 90.0f, phys.y - 20.0f}); // hop back
                brain::setRest(pet, "idle", true);
            }
            return true;

        case 2: // glare-off
            if (pet.lastLoco.arrived || s.phaseTime > 1.0f)
            {
                brain::setRest(pet, "sit", true);
                brain::faceTowards(pet, phys, phb.x);
            }
            brain::lookAt(pet, bHead, 0.8f);
            if (s.phaseTime > 1.3f)
            {
                if (!s.bJoined)
                {
                    finish(w, s);
                    return false;
                }
                pet.memory.mischief = 0.1f; // got it out of its system
                const bool chase = brain::randf(pb, 0.0f, 1.0f) < pb.personality.playfulness * 0.7f;
                if (chase)
                {
                    // Roles swap: the poked pet chases the instigator (Tag, chase phase).
                    const entt::entity instigator = s.a;
                    s.type = Type::Tag;
                    s.a = s.b;
                    s.b = instigator;
                    s.phase = 2;
                    s.phaseTime = 0.0f;
                    pickFlee(w, s, s.b, s.a);
                }
                else
                {
                    pb.nextHint = Behaviour::Sleep;
                    pb.hintInPlace = true;
                    finish(w, s, 30.0f);
                    return false;
                }
            }
            return true;

        default:
            return false;
        }
    }
} // namespace xell::pets
