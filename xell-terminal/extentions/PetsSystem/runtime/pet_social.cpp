#include "pet_social.hpp"

#include <algorithm>
#include <cmath>

namespace xell::pets
{
    namespace
    {
        glm::vec2 posOf(const PetPhysicsState &p) { return {p.x, p.y}; }
        SurfaceId surfaceOf(const PetPhysicsState &p) { return static_cast<SurfaceId>(p.currentSurfaceId); }
        float pos(float x) { return std::max(0.0f, x); }

        glm::vec2 headOf(const BrainWorld &w, const PetPhysicsState &p)
        {
            return {p.x, p.y - w.displaySizePx * 0.4f};
        }

        // Can this pet be asked right now? (perceived from outside: what it is visibly doing)
        bool askable(const PetComponent &pet, const PetPhysicsState &phys)
        {
            return tierOf(pet.behaviour) >= Tier::Goal && phys.onGround && !pet.attachedToCursor;
        }
    } // namespace

    const char *socialKindName(SocialKind k)
    {
        switch (k)
        {
        case SocialKind::None: return "None";
        case SocialKind::Nuzzle: return "Nuzzle";
        case SocialKind::Poke: return "Poke";
        case SocialKind::CurlUp: return "CurlUp";
        case SocialKind::Tag: return "Tag";
        case SocialKind::StepAway: return "StepAway";
        }
        return "?";
    }

    // ------------------------------------------------------------------ lookup
    SocialDirector::Session *SocialDirector::find(entt::entity e)
    {
        for (auto &s : sessions_)
            if (!s.done && (s.a == e || s.b == e))
                return &s;
        return nullptr;
    }

    const SocialDirector::Session *SocialDirector::find(entt::entity e) const
    {
        for (const auto &s : sessions_)
            if (!s.done && (s.a == e || s.b == e))
                return &s;
        return nullptr;
    }

    entt::entity SocialDirector::partnerOf(entt::entity e) const
    {
        const Session *s = find(e);
        if (!s || s->kind == SocialKind::StepAway)
            return entt::null; // stepping away: the other pet is an obstacle like any other
        return s->a == e ? s->b : s->a;
    }

    SocialKind SocialDirector::kindOf(entt::entity e) const
    {
        const Session *s = find(e);
        return s ? s->kind : SocialKind::None;
    }

    bool SocialDirector::involved(entt::entity e) const { return find(e) != nullptr; }

    bool SocialDirector::busyWithOther(entt::entity e, entt::entity except) const
    {
        for (const auto &s : sessions_)
            if (!s.done && (s.a == e || s.b == e) && (s.a == e ? s.b : s.a) != except)
                return true;
        return false;
    }

    void SocialDirector::abortFor(entt::entity e)
    {
        for (auto &s : sessions_)
            if (s.a == e || s.b == e)
                s.done = true;
    }

    // ------------------------------------------------------------------ scoring
    float SocialDirector::utility(const BrainWorld &w, SocialKind kind, entt::entity self, entt::entity other,
                                  bool asInitiator) const
    {
        if (!w.registry.valid(self) || !w.registry.valid(other) || self == other)
            return 0.0f;
        const auto &me = w.registry.get<PetComponent>(self);
        const auto &meP = w.registry.get<PetPhysicsState>(self);
        const auto &ot = w.registry.get<PetComponent>(other);
        const auto &otP = w.registry.get<PetPhysicsState>(other);
        const PetPersonality &P = me.personality;
        const PetMemory &M = me.memory;
        const SocialTuning &T = brain::socialTuning(w);

        const float liking = M.likingOf(ot.species);
        const float lp = 0.5f * (1.0f + liking); // 0..1
        const float vs = M.valence, as = M.arousal;
        const float vo = ot.memory.valence, ao = ot.memory.arousal; // read from its body language
        const bool otherAsleep = brain::isSleeping(ot);
        const float dist = glm::length(posOf(meP) - posOf(otP));
        const float prox = asInitiator ? std::exp(-dist / std::max(1.0f, P.socialRangePx)) : 1.0f;
        const float g = T.moodMatchGain;

        switch (kind)
        {
        case SocialKind::Nuzzle:
            if (otherAsleep)
                return 0.0f;
            return P.wNuzzle * P.sociability * g * std::sqrt(pos(vs) * pos(vo)) * lp * (0.5f + M.socialDrive) * prox;
        case SocialKind::Poke:
            // Asking: is the other one dozing while I'm full of beans?
            return P.wPoke * P.playfulness * g * pos(as) * (otherAsleep ? 1.0f : pos(-ao)) * (0.4f + M.mischief) * prox;
        case SocialKind::CurlUp:
            if (!otherAsleep)
                return 0.0f;
            return P.wCurlUp * g * pos(-as + 0.15f) * lp * prox;
        case SocialKind::Tag:
            if (otherAsleep && asInitiator)
                return 0.0f;
            // Answering a poke / invitation: my own liveliness counts, theirs is a given.
            return P.wTag * P.playfulness * g * std::sqrt(pos(as + 0.1f) * (asInitiator ? pos(ao) : 1.0f)) * lp *
                   (0.5f + M.socialDrive) * prox;
        case SocialKind::StepAway:
        {
            const BodyBox mb = brain::bodyBox(me, meP), ob = brain::bodyBox(ot, otP);
            const float tooClose = P.personalSpacePx * T.stepAwayTriggerMul + mb.halfWidth() + ob.halfWidth();
            if (dist > tooClose || std::abs(meP.y - otP.y) > w.displaySizePx * 0.5f)
                return 0.0f;
            return P.wStepAway * g * pos(-vs) * (1.2f - lp) * (1.0f - dist / tooClose);
        }
        case SocialKind::None:
            break;
        }
        return 0.0f;
    }

    SocialProposal SocialDirector::propose(const BrainWorld &w, entt::entity self) const
    {
        SocialProposal best;
        if (!w.registry.valid(self) || involved(self))
            return best;
        const auto &me = w.registry.get<PetComponent>(self);
        const auto &meP = w.registry.get<PetPhysicsState>(self);
        if (!meP.onGround || me.attachedToCursor)
            return best;
        const bool games = !w.session.inFlow && !w.session.quietMode && me.memory.socialCooldown <= 0.0f;

        auto view = w.registry.view<PetComponent, PetPhysicsState>();
        for (auto o : view)
        {
            if (o == self || involved(o))
                continue;
            const auto &ot = view.get<PetComponent>(o);
            const auto &otP = view.get<PetPhysicsState>(o);
            if (!otP.onGround || ot.attachedToCursor)
                continue;
            const bool canAsk = askable(ot, otP);
            const bool needRoute = surfaceOf(meP) != surfaceOf(otP);
            bool routeChecked = false, routeOk = true;
            auto reach = [&]() {
                if (!needRoute)
                    return true;
                if (!routeChecked)
                {
                    std::vector<SurfaceId> route;
                    routeOk = w.nav.planRoute(surfaceOf(meP), surfaceOf(otP), brain::jumpAbility(me.personality), route);
                    routeChecked = true;
                }
                return routeOk;
            };

            const SocialKind kinds[] = {SocialKind::Nuzzle, SocialKind::Poke, SocialKind::CurlUp, SocialKind::Tag,
                                        SocialKind::StepAway};
            for (SocialKind k : kinds)
            {
                // Walking off is always allowed; games need a free partner and a quiet user.
                if (k != SocialKind::StepAway && (!games || (k != SocialKind::CurlUp && k != SocialKind::Poke && !canAsk)))
                    continue;
                const float u = utility(w, k, self, o, true);
                if (u <= best.utility)
                    continue;
                if (k != SocialKind::StepAway && !reach())
                    continue;
                best = {k, o, u};
            }
        }
        return best;
    }

    // ------------------------------------------------------------------ lifecycle
    bool SocialDirector::begin(BrainWorld &w, entt::entity self, const SocialProposal &p)
    {
        if (p.kind == SocialKind::None || !w.registry.valid(self) || !w.registry.valid(p.partner) ||
            involved(self) || involved(p.partner))
            return false;
        auto &me = w.registry.get<PetComponent>(self);
        const auto &meP = w.registry.get<PetPhysicsState>(self);
        auto &ot = w.registry.get<PetComponent>(p.partner);
        const auto &otP = w.registry.get<PetPhysicsState>(p.partner);

        Session s;
        s.kind = p.kind;
        s.a = self;
        s.b = p.partner;
        s.side = meP.x <= otP.x ? 1.0f : -1.0f; // which side of the partner we come from

        switch (p.kind)
        {
        case SocialKind::Nuzzle:
        case SocialKind::Tag:
            // Ask; the partner's own brain answers through its inbox.
            ot.inbox.push_back({StimulusType::SocialInvite, posOf(meP), w.now, self, p.kind});
            s.awaiting = true;
            break;
        case SocialKind::CurlUp:
        {
            const NavSurface *bs = w.nav.find(surfaceOf(otP));
            const float gap = socialTuningGap(w, me, ot);
            s.side = (bs && otP.x + gap > bs->right() - 14.0f) ? -1.0f : 1.0f;
            break;
        }
        case SocialKind::StepAway:
            // The other pet notices being left (perception, not a decision for it).
            ot.memory.kick(ot.personality.kickLeftAlone);
            ot.memory.adjustLiking(me.species, -0.5f * ot.personality.likingLoss);
            brain::burst(me, EmoteKind::Spark, p.partner);
            break;
        case SocialKind::Poke:
        case SocialKind::None:
            break;
        }
        sessions_.push_back(s);
        return true;
    }

    float SocialDirector::socialTuningGap(const BrainWorld &w, const PetComponent &a, const PetComponent &b)
    {
        // centre-to-centre distance for two pets standing side by side
        return a.bounds.front.halfWidth() + b.bounds.front.halfWidth() + brain::socialTuning(w).nuzzleGapPx * 0.25f;
    }

    bool SocialDirector::join(BrainWorld &w, entt::entity self, entt::entity initiator, SocialKind kind)
    {
        for (auto &s : sessions_)
        {
            if (s.done || s.a != initiator || s.b != self)
                continue;
            s.awaiting = false;
            s.bJoined = true;
            if (kind == SocialKind::Poke)
            {
                // Poked and up for it: roles swap, the poked pet chases the poker.
                s.kind = SocialKind::Tag;
                s.a = self;
                s.b = initiator;
                s.phase = 2;
                s.phaseTime = 0.0f;
                pickFlee(w, s, s.b, s.a);
            }
            return true;
        }
        return false;
    }

    void SocialDirector::declined(BrainWorld &w, entt::entity partner, entt::entity initiator, bool busy)
    {
        (void)w;
        for (auto &s : sessions_)
            if (!s.done && s.a == initiator && s.b == partner)
            {
                s.awaiting = false;
                s.declined = true;
                s.declinedBusy = busy;
            }
    }

    void SocialDirector::finish(BrainWorld &w, Session &s, bool wentWell)
    {
        s.done = true;
        const SocialTuning &T = brain::socialTuning(w);
        auto *pa = w.registry.try_get<PetComponent>(s.a);
        auto *pb = w.registry.try_get<PetComponent>(s.b);
        if (pa)
        {
            pa->memory.socialCooldown = s.kind == SocialKind::StepAway ? T.sessionCooldownSec * 0.5f : T.sessionCooldownSec;
            pa->memory.socialDrive = 0.1f;
            pa->memory.mischief *= 0.5f;
        }
        if (pb)
            pb->memory.socialCooldown = std::max(pb->memory.socialCooldown, T.partnerCooldownSec);
        if (wentWell && pa && pb)
        {
            for (auto [x, y] : {std::pair{pa, pb}, std::pair{pb, pa}})
            {
                // (affection is about you; pets' feelings for each other live in liking)
                x->memory.adjustLiking(y->species, x->personality.likingGain);
                x->memory.kick(x->personality.kickPlayedWell);
            }
        }
    }

    void SocialDirector::pickFlee(BrainWorld &w, Session &s, entt::entity runner, entt::entity chaser)
    {
        auto &pr = w.registry.get<PetComponent>(runner);
        auto &phr = w.registry.get<PetPhysicsState>(runner);
        const auto &phc = w.registry.get<PetPhysicsState>(chaser);

        PickQuery q = brain::makePick(w, pr, phr);
        q.excludeCurrent = true;
        q.avoid = posOf(phc);
        q.avoidRadius = brain::socialTuning(w).fleeAvoidPx;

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
        (void)dt;
        sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(),
                                       [&](Session &s) {
                                           if (s.done)
                                               return true;
                                           if (!w.registry.valid(s.a) || !w.registry.valid(s.b))
                                               return true;
                                           if (w.registry.get<PetComponent>(s.a).behaviour != Behaviour::Social)
                                               return true;
                                           if (s.bJoined && w.registry.get<PetComponent>(s.b).behaviour != Behaviour::Social)
                                               return true;
                                           return false;
                                       }),
                        sessions_.end());
    }

    Expression SocialDirector::expressionFor(entt::entity self) const
    {
        const Session *s = find(self);
        if (!s)
            return {};
        const entt::entity other = s->a == self ? s->b : s->a;
        if (s->kind == SocialKind::Nuzzle && s->phase == 2)
            return {EmoteKind::Hearts, other}; // one stream, floating up between them
        return {};
    }

    bool SocialDirector::tickParticipant(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt)
    {
        Session *s = find(self);
        if (!s || !w.registry.valid(s->a) || !w.registry.valid(s->b))
            return false;
        if (self == s->a)
            s->phaseTime += dt;
        switch (s->kind)
        {
        case SocialKind::Nuzzle: return tickNuzzle(w, *s, self, pet, phys);
        case SocialKind::Poke: return tickPoke(w, *s, self, pet, phys);
        case SocialKind::CurlUp: return tickCurl(w, *s, self, pet, phys);
        case SocialKind::Tag: return tickTag(w, *s, self, pet, phys, dt);
        case SocialKind::StepAway: return tickStepAway(w, *s, self, pet, phys);
        case SocialKind::None: break;
        }
        return false;
    }

    // ------------------------------------------------------------------ scripts
    namespace
    {
        // The initiator waits for the partner's answer. Returns: 1 accepted, 0 still waiting, -1 over.
        int awaitAnswer(BrainWorld &w, bool awaiting, bool joined, bool declined, bool busy, float waited,
                        PetComponent &pet, const PetPhysicsState &phys, const PetPhysicsState &other)
        {
            if (joined)
                return 1;
            if (declined || waited > brain::socialTuning(w).inviteTimeoutSec || !awaiting)
            {
                if (declined && !busy)
                {
                    pet.memory.kick(pet.personality.kickRefused);
                    brain::playOverlay(pet, "call", 0.6f);
                }
                return -1;
            }
            brain::moveStay(pet);
            brain::setRest(pet, "idle", true);
            brain::faceTowards(pet, phys, other.x);
            brain::lookAt(pet, headOf(w, other), 0.8f);
            return 0;
        }
    } // namespace

    // Nuzzle: ask -> walk up beside the partner -> both sit, lean in, hearts float up between them.
    bool SocialDirector::tickNuzzle(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
    {
        const SocialTuning &T = brain::socialTuning(w);
        const bool isA = self == s.a;
        const entt::entity other = isA ? s.b : s.a;
        const auto &po = w.registry.get<PetPhysicsState>(other);
        auto &ot = w.registry.get<PetComponent>(other);

        if (s.phase == 0)
        {
            if (!isA)
                return true;
            const int r = awaitAnswer(w, s.awaiting, s.bJoined, s.declined, s.declinedBusy, s.phaseTime, pet, phys, po);
            if (r < 0)
            {
                if (s.declined && !s.declinedBusy)
                    pet.memory.adjustLiking(ot.species, -0.5f * pet.personality.likingLoss);
                finish(w, s, false);
                return false;
            }
            if (r > 0)
            {
                s.phase = 1;
                s.phaseTime = 0.0f;
                s.side = phys.x <= po.x ? -1.0f : 1.0f; // stand on the side we came from
            }
            return true;
        }

        if (s.phase == 1) // approach
        {
            const float gap = socialTuningGap(w, pet, ot);
            if (isA)
            {
                const NavSurface *bs = w.nav.find(surfaceOf(po));
                float x = po.x + s.side * gap;
                if (bs && (x < bs->x + 10.0f || x > bs->right() - 10.0f))
                    x = po.x - s.side * gap; // no room on that side: the other one
                brain::moveGoTo(pet, surfaceOf(po), x, false, pet.personality.canGlide);
                brain::setRest(pet, "idle", true);
                brain::lookAt(pet, headOf(w, po), 0.7f);
                const bool close = surfaceOf(phys) == surfaceOf(po) && std::abs(phys.x - po.x) < gap + 12.0f;
                if (phys.onGround && (pet.lastLoco.arrived || close))
                {
                    s.phase = 2;
                    s.phaseTime = 0.0f;
                }
                else if (pet.lastLoco.failed || s.phaseTime > T.approachTimeoutSec)
                {
                    finish(w, s, false);
                    return false;
                }
            }
            else
            {
                brain::moveStay(pet);
                brain::setRest(pet, "sit", true);
                brain::faceTowards(pet, phys, po.x);
                brain::lookAt(pet, headOf(w, po), 0.8f);
            }
            return true;
        }

        // phase 2: together
        brain::moveStay(pet);
        brain::setRest(pet, "sit", true);
        brain::faceTowards(pet, phys, po.x);
        brain::lookAt(pet, headOf(w, po), 0.6f);
        if (isA && s.phaseTime > T.nuzzleSec)
        {
            finish(w, s, true);
            return false;
        }
        return true;
    }

    // Poke: sneak over -> poke -> the poked pet decides (its own utility): chase back, or huff and
    // go back to sleep. The poker hops back either way.
    bool SocialDirector::tickPoke(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
    {
        const SocialTuning &T = brain::socialTuning(w);
        if (self != s.a)
            return true; // the poked pet only takes part once it joined (as a Tag session)
        auto &pb = w.registry.get<PetComponent>(s.b);
        const auto &phb = w.registry.get<PetPhysicsState>(s.b);
        const glm::vec2 bHead = headOf(w, phb);

        switch (s.phase)
        {
        case 0: // sneak (walk, not run)
            brain::moveGoTo(pet, surfaceOf(phb), phb.x - s.side * T.pokeApproachPx, false, pet.personality.canGlide);
            brain::setRest(pet, "idle", true);
            brain::lookAt(pet, bHead, 0.6f);
            if (pet.lastLoco.arrived || (glm::length(posOf(phys) - posOf(phb)) < T.pokeApproachPx + 10.0f && phys.onGround))
            {
                s.phase = 1;
                s.phaseTime = 0.0f;
                brain::moveStay(pet);
                brain::setRest(pet, "attack", false, true);
                if (phb.onGround)
                    w.impulses.push_back({phb.currentSurfaceId, phb.x, phb.y, 3.0f * brain::impulseScale(w), 60.0f});
                pb.inbox.push_back({StimulusType::Poked, posOf(phys), w.now, s.a, SocialKind::Poke});
                s.awaiting = true;
            }
            else if (pet.lastLoco.failed || s.phaseTime > T.approachTimeoutSec)
            {
                finish(w, s, false);
                return false;
            }
            return true;

        case 1: // poke landed: wait for its reaction, then hop back
            if (s.phaseTime > 0.4f && (s.declined || !s.awaiting || s.phaseTime > T.inviteTimeoutSec))
            {
                s.phase = 2;
                s.phaseTime = 0.0f;
                brain::moveHop(pet, phys.x - s.side * pet.personality.evadeHopPx * 0.8f, pet.personality.hopPx * 0.7f);
                brain::setRest(pet, "idle", true);
            }
            return true;

        case 2: // sheepish glance back
            if (pet.lastLoco.arrived || s.phaseTime > 1.0f)
            {
                brain::setRest(pet, "sit", true);
                brain::faceTowards(pet, phys, phb.x);
            }
            brain::lookAt(pet, bHead, 0.8f);
            if (s.phaseTime > 1.3f)
            {
                pet.memory.mischief = 0.1f; // got it out of its system
                if (s.declined && !s.declinedBusy)
                    pet.memory.adjustLiking(pb.species, -0.3f * pet.personality.likingLoss);
                finish(w, s, false);
                return false;
            }
            return true;

        default:
            return false;
        }
    }

    // CurlUp: walk to the sleeping friend and lie down beside it (one shared Zzz).
    bool SocialDirector::tickCurl(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
    {
        const SocialTuning &T = brain::socialTuning(w);
        if (self != s.a)
            return false;
        auto &pb = w.registry.get<PetComponent>(s.b);
        const auto &phb = w.registry.get<PetPhysicsState>(s.b);
        if (!brain::isSleeping(pb) || !phb.onGround)
        {
            finish(w, s, false);
            return false;
        }
        const float gap = std::max(T.napSidePx, socialTuningGap(w, pet, pb));
        brain::moveGoTo(pet, surfaceOf(phb), phb.x + s.side * gap, false, pet.personality.canGlide);
        brain::setRest(pet, "idle", true);
        if (pet.lastLoco.arrived)
        {
            pet.memory.curledWith = s.b;
            pet.nextHint = Behaviour::Sleep;
            pet.hintInPlace = true;
            finish(w, s, true); // warmth: both like each other a bit more
            return false;
        }
        if (pet.lastLoco.failed || s.phaseTime > T.approachTimeoutSec)
        {
            finish(w, s, false);
            return false;
        }
        return true;
    }

    // Tag: ask -> run to partner -> tap -> partner flees while chased -> both sit facing each other.
    bool SocialDirector::tickTag(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt)
    {
        const SocialTuning &T = brain::socialTuning(w);
        const bool isA = self == s.a;
        const entt::entity other = isA ? s.b : s.a;
        const auto &po = w.registry.get<PetPhysicsState>(other);
        const glm::vec2 otherHead = headOf(w, po);
        const float dist = glm::length(posOf(phys) - posOf(po));

        if (s.awaiting || (isA && !s.bJoined))
        {
            if (!isA)
                return true;
            const int r = awaitAnswer(w, s.awaiting, s.bJoined, s.declined, s.declinedBusy, s.phaseTime, pet, phys, po);
            if (r < 0)
            {
                if (s.declined && !s.declinedBusy)
                    pet.memory.adjustLiking(w.registry.get<PetComponent>(other).species, -0.5f * pet.personality.likingLoss);
                finish(w, s, false);
                return false;
            }
            if (r == 0)
                return true;
            s.phaseTime = 0.0f;
        }

        switch (s.phase)
        {
        case 0: // approach
            if (isA)
            {
                if (po.onGround)
                    brain::moveGoTo(pet, surfaceOf(po), po.x, true, pet.personality.canGlide);
                brain::lookAt(pet, otherHead, 0.8f);
                if (dist < T.tagTouchPx && phys.onGround)
                {
                    s.phase = 1;
                    s.phaseTime = 0.0f;
                    brain::moveStay(pet);
                    brain::setRest(pet, "attack", false, true); // gentle tap
                    if (po.onGround)
                        w.impulses.push_back({po.currentSurfaceId, po.x, po.y, 2.5f * brain::impulseScale(w), 60.0f});
                }
                else if (s.phaseTime > T.approachTimeoutSec * 0.5f || pet.lastLoco.failed)
                {
                    finish(w, s, false);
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

        case 2: // chase (the runner squeaks with glee now and then)
            if (isA)
            {
                if (po.onGround)
                    brain::moveGoTo(pet, surfaceOf(po), po.x, true, pet.personality.canGlide);
                brain::setRest(pet, "idle", true);
                if (s.phaseTime > T.tagChaseSec)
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
                s.noteTimer -= dt;
                if (s.noteTimer <= 0.0f)
                {
                    brain::burst(pet, EmoteKind::Note, other);
                    s.noteTimer = 1.3f;
                }
            }
            return true;

        case 3: // rest, facing each other
            brain::moveStay(pet);
            brain::setRest(pet, "sit", true);
            brain::faceTowards(pet, phys, po.x);
            brain::lookAt(pet, otherHead, 0.7f);
            if (isA && s.phaseTime > 1.5f)
            {
                finish(w, s, true);
                return false;
            }
            return true;

        default:
            return false;
        }
    }

    // StepAway: grumpy with someone in its space: a spark, then it leaves (hop if there's room).
    bool SocialDirector::tickStepAway(BrainWorld &w, Session &s, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
    {
        const SocialTuning &T = brain::socialTuning(w);
        if (self != s.a)
            return false;
        const auto &po = w.registry.get<PetPhysicsState>(s.b);
        if (s.phase == 0)
        {
            float dir = phys.x >= po.x ? 1.0f : -1.0f;
            const HopRoom room = brain::hopRoom(w, pet, phys);
            if ((dir > 0.0f && !room.right) || (dir < 0.0f && !room.left))
                dir = -dir;
            const float x = phys.x + dir * T.stepAwayPx;
            if (room.inPlace && (dir > 0.0f ? room.right : room.left) && brain::randf(pet, 0.0f, 1.0f) < 0.5f)
                brain::moveHop(pet, x, pet.personality.hopPx * 0.6f);
            else
                brain::moveWalk(pet, x, false);
            brain::setRest(pet, "idle", true);
            brain::playOverlay(pet, "call", 0.5f);
            s.phase = 1;
            s.phaseTime = 0.0f;
            return true;
        }
        if (pet.lastLoco.arrived || pet.lastLoco.failed || s.phaseTime > 3.0f)
        {
            finish(w, s, false);
            return false;
        }
        return true;
    }
} // namespace xell::pets
