#include "pet_brain.hpp"

#include "pet_social.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace xell::pets::brain
{
    namespace
    {
        using B = Behaviour;

        SurfaceId surfaceOf(const PetPhysicsState &p) { return static_cast<SurfaceId>(p.currentSurfaceId); }
        glm::vec2 posOf(const PetPhysicsState &p) { return {p.x, p.y}; }
        bool sameClip(const char *a, const char *b) { return a && b && std::strcmp(a, b) == 0; }

        bool aloof(const PetComponent &pet)
        {
            return pet.personality.lowEnergyAloofness > 0.0f && pet.memory.energy < 0.35f;
        }

        float clampViewX(const BrainWorld &w, float x) { return std::clamp(x, 24.0f, w.nav.viewportW() - 24.0f); }

        bool playClip(PetComponent &pet, const char *clip, bool loop, float blend)
        {
            if (sameClip(pet.currentClip, clip))
                return true;
            if (pet.animator.play(clip, loop, blend))
            {
                pet.currentClip = clip;
                return true;
            }
            return false;
        }

        void ripple(BrainWorld &w, const PetPhysicsState &phys, float force, float radius)
        {
            if (phys.onGround)
                w.impulses.push_back({phys.currentSurfaceId, phys.x, phys.y, force * impulseScale(w), radius});
        }

        bool obstructsCaret(const BrainWorld &w, const PetPhysicsState &phys)
        {
            const SessionMemory &s = w.session;
            if (!s.inFlow || !s.caretKnown || !phys.onGround)
                return false;
            return std::abs(s.caretPos.x - phys.x) < 100.0f && s.caretPos.y > phys.y - w.displaySizePx &&
                   s.caretPos.y < phys.y + 20.0f;
        }

        bool reconsidersPeriodically(const PetComponent &pet)
        {
            const B b = pet.behaviour;
            if (b == B::Explore)
                return pet.phase == 1; // never mid-trip: only once it has arrived
            return b == B::Patrol || b == B::IdleQuirk || b == B::CursorTease;
        }

        // Idle goals get stale the longer they run (per species), so no goal can loop forever.
        int goalIndex(B b)
        {
            switch (b)
            {
            case B::Patrol: return 0;
            case B::Explore: return 1;
            case B::CozySupervise: return 2;
            case B::Sleep: return 3;
            case B::IdleQuirk: return 4;
            case B::CursorTease: return 5;
            case B::Social: return 6;
            default: return -1;
            }
        }

        bool canPerchFrom(const PetComponent &pet)
        {
            switch (pet.behaviour)
            {
            case B::BreakpointFreeze:
            case B::BuildParty:
            case B::HardLanding:
            case B::ShooedEvade:
            case B::Perched:
                return false;
            default:
                return pet.zone.perchCooldown <= 0.0f;
            }
        }

        glm::vec2 focusPoint(const BrainWorld &w, glm::vec2 fallback)
        {
            if (w.session.caretKnown && w.session.sinceTyping < 60.0f)
                return w.session.caretPos;
            if (w.cursor.hasPosition())
                return w.cursor.pos();
            return fallback;
        }

        // ---------------------------------------------------------------- enter
        void enter(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, B b);

        void fallbackToPatrol(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
        {
            enter(w, self, pet, phys, B::Patrol);
        }

        void enter(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, B b)
        {
            pet.behaviour = b;
            pet.timer = 0.0f;
            pet.elapsed = 0.0f;
            pet.phaseTime = 0.0f;
            pet.phase = 0;
            pet.counter = 0;
            pet.reconsiderTimer = randf(pet, 1.5f, 3.0f);
            pet.lastLoco = {};

            const PetPersonality &P = pet.personality;
            PetMemory &M = pet.memory;
            const NavSurface *cur = phys.onGround ? w.nav.find(surfaceOf(phys)) : nullptr;
            const glm::vec2 here = posOf(phys);

            switch (b)
            {
            case B::None:
            case B::Count:
                moveStay(pet);
                setRest(pet, "idle", true);
                break;

            // ---------------- Tier 0 ----------------
            case B::HardLanding:
                M.kick(P.kickHardLanding);
                rememberPlace(w, pet, phys, P.placeHardLanding);
                moveStay(pet);
                setRest(pet, "hit", false, true);
                pet.timer = 0.9f;
                break;

            case B::ShooedEvade:
            {
                M.avoidCursorTimer = P.shooAvoidSec;
                M.annoyance = std::min(1.0f, M.annoyance + 0.35f);
                M.affection = std::max(0.0f, M.affection - 0.03f);
                M.kick(P.kickShooed);
                rememberPlace(w, pet, phys, P.placeShooed);
                float side = pet.gesture.dir.x;
                if (std::abs(side) < 0.1f)
                    side = phys.x - w.cursor.pos().x; // no flick direction: away from the cursor
                side = side >= 0.0f ? 1.0f : -1.0f;
                // Only directions the UI leaves room for: away from a wall even if flicked into it,
                // never down from the bottom panel, never up past the top edge.
                const HopRoom room = hopRoom(w, pet, phys);
                if ((side > 0.0f && !room.right) || (side < 0.0f && !room.left))
                    side = -side;
                // Spring to the neighbouring surface on that side whose height suits this species;
                // with none there, a sideways hop on the same surface.
                const NavSurface *to = nullptr;
                if (cur)
                {
                    float best = 1.0e9f;
                    const NeighborDir dirs[2] = {side > 0.0f ? NeighborDir::UpRight : NeighborDir::UpLeft,
                                                 side > 0.0f ? NeighborDir::DownRight : NeighborDir::DownLeft};
                    for (NeighborDir d : dirs)
                    {
                        const int ni = w.nav.neighborIndex(*cur, d);
                        if (ni < 0)
                            continue;
                        const NavSurface &n = w.nav.surfaces()[static_cast<std::size_t>(ni)];
                        if (!w.nav.reachable(*cur, n, jumpAbility(P)) || (n.y > cur->y && !room.down))
                            continue;
                        const float band = std::abs(n.y / w.nav.viewportH() - P.muY);
                        if (band < best)
                        {
                            best = band;
                            to = &n;
                        }
                    }
                }
                if (to)
                    moveHopTo(pet, to->id, phys.x + side * P.evadeHopPx);
                else if (room.inPlace && (side > 0.0f ? room.right : room.left))
                    moveHop(pet, clampViewX(w, phys.x + side * P.evadeHopPx), P.hopPx);
                else
                    moveWalk(pet, phys.x + side * P.evadeHopPx, true); // no room to spring: scurry off
                setRest(pet, "idle", true);
                pet.timer = 6.0f;
                break;
            }

            case B::Perched:
                pet.attachedToCursor = false;
                if (hopRoom(w, pet, phys).inPlace)
                    moveHop(pet, w.cursor.pos().x, P.hopPx * 0.5f); // tiny hop: cursor is already at the paw
                else
                    moveStay(pet); // under the top edge: it just grabs on (attaches when close)
                setRest(pet, "sit", true);
                pet.timer = 0.45f;
                break;

            // ---------------- Tier 1 ----------------
            case B::Petted:
                moveStay(pet);
                // Contented pets settle into a sit; stoic ones just stand and allow it.
                setRest(pet, randf(pet, 0.0f, 1.0f) < petPleasure(pet) ? "sit" : "idle", true);
                pet.timer = 1.2f;
                pet.purrTimer = 0.2f;
                break;

            case B::BuildWatch:
            {
                const NavSurface *panel = (cur && cur->kind == xterm::SurfaceKind::PanelTop)
                                              ? cur
                                              : w.nav.nearestOfKind(here, xterm::SurfaceKind::PanelTop);
                if (panel && (!cur || panel->id != cur->id))
                    moveGoTo(pet, panel->id, phys.x, false, P.canGlide);
                else
                    moveStay(pet);
                setRest(pet, "sit", true);
                pet.timer = 600.0f;
                break;
            }

            case B::BuildCelebrate:
                moveStay(pet);
                pet.timer = pet.species == PetSpecies::Fox ? 4.0f : 2.6f;
                if (pet.species == PetSpecies::Owl)
                    setRest(pet, "call", false, true);
                else
                    setRest(pet, "sit", true);
                break;

            case B::BuildParty:
                moveStay(pet);
                setRest(pet, "sit", true);
                pet.timer = 3.0f;
                break;

            case B::BuildFail:
                moveStay(pet);
                switch (pet.species)
                {
                case PetSpecies::Cat:
                    if (w.session.buildFailStreak >= 2)
                    {
                        setRest(pet, "death", false, true); // dramatic flop
                        pet.timer = 2.6f;
                    }
                    else
                    {
                        setRest(pet, "hit", false, true);
                        pet.timer = 1.2f;
                    }
                    break;
                case PetSpecies::Fox:
                    setRest(pet, "hit", false, true);
                    pet.timer = 1.6f;
                    break;
                case PetSpecies::Owl:
                    setRest(pet, "sit", true);
                    pet.timer = 2.4f;
                    break;
                }
                break;

            case B::BuildComfort:
            {
                const glm::vec2 near = w.cursor.hasPosition() ? w.cursor.pos() : here;
                if (const NavSurface *s = w.nav.surfaceUnder(near))
                {
                    const float side = (near.x + 80.0f < s->right() - 14.0f) ? 1.0f : -1.0f;
                    moveGoTo(pet, s->id, near.x + side * 80.0f, false, P.canGlide);
                }
                else
                    moveStay(pet);
                setRest(pet, "sit", true);
                pet.timer = 20.0f;
                break;
            }

            case B::BreakpointFreeze:
                moveStay(pet);
                phys.vx = 0.0f;
                if (pet.species == PetSpecies::Owl)
                    setRest(pet, "call", false, true);
                else
                    setRest(pet, "sit", true);
                pet.timer = 45.0f;
                break;

            case B::InspectDiagnostic:
            {
                const glm::vec2 d = w.session.diagnostic.pos;
                // Somewhere near it, at the height this species likes (the owl ends up watching
                // from above, the fox right next to it). Above or below: the field decides.
                PickQuery q = makePick(w, pet, phys);
                q.hasFocus = true;
                q.focus = d;
                q.focusSigma = w.displaySizePx * 1.5f;
                float px = d.x;
                const NavSurface *s = w.nav.pickPreferredAt(q, pet.rng, px);
                if (!s)
                    s = w.nav.surfaceUnder(d);
                if (!s)
                {
                    moveStay(pet);
                    pet.timer = 0.0f;
                    break;
                }
                const bool run = pet.species == PetSpecies::Fox || glm::length(d - here) > 220.0f;
                moveGoTo(pet, s->id, PetNavigator::clampX(*s, d.x, 16.0f), run, P.canGlide);
                setRest(pet, "idle", true);
                pet.timer = 7.0f;
                break;
            }

            case B::TreatSnack:
                moveStay(pet);
                setRest(pet, "eat", false, true);
                M.treatCraving = 0.0f;
                M.kick(P.kickTreat);
                rememberPlace(w, pet, phys, P.placeTreat);
                ripple(w, phys, 2.5f, 64.0f);
                pet.timer = 1.6f;
                break;

            case B::LayoutStartle:
                hopInPlace(w, pet, phys, P.hopPx);
                setRest(pet, "idle", true);
                pet.timer = 0.6f;
                break;

            // ---------------- Tier 2 ----------------
            case B::Social:
            {
                moveStay(pet);
                setRest(pet, "idle", true);
                pet.timer = 1.0e9f; // the social director ends it
                // Either we chose this (pickGoal) or we said yes to someone (inbox).
                bool ok = false;
                if (pet.joinFrom != entt::null)
                    ok = w.social.join(w, self, pet.joinFrom, pet.joinKind);
                else
                    ok = w.social.begin(w, self, pet.pendingSocial);
#ifdef XELL_PETS_TRACE
                std::fprintf(stderr, "[%8.2f]   social %s %s with %u -> %s\n", w.now,
                             pet.joinFrom != entt::null ? "joins" : "starts",
                             socialKindName(pet.joinFrom != entt::null ? pet.joinKind : pet.pendingSocial.kind),
                             agentIdOf(pet.joinFrom != entt::null ? pet.joinFrom : pet.pendingSocial.partner), ok ? "ok" : "no");
#endif
                pet.joinFrom = entt::null;
                pet.joinKind = SocialKind::None;
                pet.pendingSocial = {};
                (void)ok; // without a session tickParticipant ends it on the next tick
                break;
            }

            // ---------------- Tier 3 ----------------
            case B::Patrol:
            {
                if (!cur)
                {
                    moveStay(pet);
                    pet.timer = 0.5f;
                    break;
                }
                pet.patrolRight = !pet.patrolRight;
                const float margin = std::min(20.0f, cur->w * 0.2f);
                moveWalk(pet, pet.patrolRight ? cur->right() - margin : cur->x + margin, false);
                setRest(pet, "idle", true);
                pet.timer = randf(pet, 2.5f, 5.5f);
                break;
            }

            case B::Explore:
            {
                PickQuery q = makePick(w, pet, phys);
                q.excludeCurrent = true;
                float x = 0.0f;
                const NavSurface *s = w.nav.pickPreferredAt(q, pet.rng, x);
                if (!s)
                {
                    fallbackToPatrol(w, self, pet, phys);
                    return;
                }
                moveGoTo(pet, s->id, x, glm::length(s->center() - here) > 300.0f, P.canGlide);
                setRest(pet, "idle", true);
                pet.timer = 8.0f;
                break;
            }

            case B::CozySupervise:
            {
                const glm::vec2 focus = focusPoint(w, here);
                const NavSurface *s = nullptr;
                float x = 0.0f;
                if (w.session.inFlow && w.session.caretKnown)
                {
                    // Stay out of the text: the line's left gutter, or a ledge above.
                    if (const NavSurface *line = w.nav.codeLineAt(w.session.caretPos))
                    {
                        x = line->x + 18.0f;
                        if (std::abs(w.session.caretPos.x - x) >= 140.0f)
                            s = line;
                    }
                    if (!s)
                    {
                        // Near the caret but out of the text, above or below, in this species' band.
                        PickQuery q = makePick(w, pet, phys);
                        q.hasFocus = true;
                        q.focus = w.session.caretPos;
                        q.focusSigma = std::max(w.displaySizePx, P.dPref);
                        q.avoid = w.session.caretPos;
                        q.avoidRadius = w.displaySizePx;
                        if (const NavSurface *line = w.nav.codeLineAt(w.session.caretPos))
                        {
                            q.hasExclude = true;
                            q.exclude = line->id;
                        }
                        s = w.nav.pickPreferredAt(q, pet.rng, x);
                    }
                }
                else if (w.cursor.hasPosition() || w.session.caretKnown)
                {
                    s = w.nav.surfaceUnder(focus - glm::vec2(0.0f, 4.0f));
                    if (s)
                    {
                        const float side = (focus.x + 90.0f < s->right() - 14.0f) ? 1.0f : -1.0f;
                        x = focus.x + side * 90.0f;
                    }
                }
                if (s)
                    moveGoTo(pet, s->id, x, false, P.canGlide);
                else
                    moveStay(pet);
                setRest(pet, "sit", true);
                pet.timer = randf(pet, 6.0f, 10.0f);
                break;
            }

            case B::Sleep:
            {
                if (pet.hintInPlace)
                {
                    pet.hintInPlace = false;
                    moveStay(pet);
                    pet.phase = 1;
                    setRest(pet, "sleep", true);
                    pet.timer = randf(pet, 8.0f, 14.0f);
                    break;
                }
                // The bed: the usual field, with remembered places counting extra (where it slept
                // well and was petted pulls; where it was shooed pushes).
                PickQuery bq = makePick(w, pet, phys);
                bq.placeWeight *= P.placeSleepBoost;
                const NavSurface *bed = w.nav.pickPreferred(bq, pet.rng);
                if (bed && cur && bed->id == cur->id)
                    bed = nullptr; // already home
                if (bed)
                {
                    moveGoTo(pet, bed->id, bed->x + bed->w * randf(pet, 0.3f, 0.7f), false, P.canGlide);
                    setRest(pet, "idle", true);
                    pet.timer = 30.0f; // travel budget; reset when we lie down
                }
                else
                {
                    moveStay(pet);
                    pet.phase = 1;
                    setRest(pet, "sleep", true);
                    pet.timer = randf(pet, 8.0f, 14.0f);
                }
                break;
            }

            case B::IdleQuirk:
            {
                struct Q
                {
                    const char *clip;
                    bool loop;
                    float weight;
                };
                const Q quirks[] = {
                    {"sit", true, 1.0f},
                    {"idle_alt", true, 1.0f},
                    {"idle", true, 0.8f},
                    {"eat", false, 0.35f},
                    {"call", false, 0.35f},
                    {"attack", false, 0.3f * P.playfulness},
                    {"death", false, 0.05f + 0.1f * P.playfulness},
                };
                float total = 0.0f;
                for (const auto &q : quirks)
                    total += q.weight;
                float r = randf(pet, 0.0f, total);
                const Q *pick = &quirks[0];
                for (const auto &q : quirks)
                {
                    if (r < q.weight)
                    {
                        pick = &q;
                        break;
                    }
                    r -= q.weight;
                }
                moveStay(pet);
                setRest(pet, pick->clip, pick->loop, true);
                pet.timer = randf(pet, 1.4f, 3.2f);
                break;
            }

            case B::CursorTease:
                moveStay(pet);
                setRest(pet, "idle", true);
                pet.timer = 3.0f;
                break;

            case B::ClearCaretLine:
            {
                PickQuery q = makePick(w, pet, phys);
                q.avoid = w.session.caretPos;
                q.avoidRadius = 200.0f;
                q.excludeCurrent = true;
                if (const NavSurface *line = w.nav.codeLineAt(w.session.caretPos))
                {
                    q.hasExclude = true;
                    q.exclude = line->id;
                }
                if (const NavSurface *s = w.nav.pickPreferred(q, pet.rng))
                    moveGoTo(pet, s->id, s->center().x, false, P.canGlide);
                else
                {
                    const float dir = phys.x >= w.session.caretPos.x ? 1.0f : -1.0f;
                    moveWalk(pet, phys.x + dir * 220.0f, false);
                }
                setRest(pet, "sit", true);
                pet.timer = 6.0f;
                break;
            }
            }
            (void)self;
        }

        void exitBehaviour(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
        {
            switch (pet.behaviour)
            {
            case B::InspectDiagnostic:
                if (w.session.diagnostic.claimedBy == self)
                    w.session.diagnostic.claimedBy = entt::null;
                break;
            case B::Social:
                w.social.abortFor(self);
                break;
            case B::Perched:
                if (pet.attachedToCursor)
                {
                    pet.attachedToCursor = false;
                    phys.onGround = false; // fall to the surface below
                    pet.zone.perchCooldown = pet.personality.perchCooldown;
                }
                break;
            case B::ClearCaretLine:
                pet.caretCheckCooldown = 3.0f;
                break;
            case B::Sleep:
                pet.memory.curledWith = entt::null;
                break;
            default:
                break;
            }
        }

        // ----------------------------------------------------------------- tick
        bool tickBehaviour(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt)
        {
            const PetPersonality &P = pet.personality;
            PetMemory &M = pet.memory;
            const LocomotionResult &lr = pet.lastLoco;
            const glm::vec2 here = posOf(phys);

            switch (pet.behaviour)
            {
            case B::None:
            case B::Count:
                return true;

            case B::HardLanding:
                return pet.timer <= 0.0f;

            case B::ShooedEvade:
                if (pet.phase == 0)
                {
                    if (lr.arrived || pet.phaseTime > 1.2f)
                    {
                        pet.phase = 1;
                        pet.phaseTime = 0.0f;
                        PickQuery q = makePick(w, pet, phys);
                        q.avoid = w.cursor.pos();
                        q.avoidRadius = 260.0f;
                        q.excludeCurrent = true;
                        const NavSurface *s = w.nav.pickPreferred(q, pet.rng);
                        if (!s)
                            return true;
                        moveGoTo(pet, s->id, s->center().x, true, P.canGlide);
                    }
                    return false;
                }
                return lr.arrived || lr.failed || pet.timer <= 0.0f;

            case B::Perched:
            {
                const glm::vec2 c = w.cursor.pos();
                if (!pet.attachedToCursor)
                {
                    const float d = glm::length(c - here);
                    if (d < 26.0f || lr.arrived || pet.timer <= 0.0f)
                    {
                        if (d > P.perchBreakDist * 1.5f)
                        {
                            pet.zone.perchCooldown = P.perchCooldown; // cursor left during the hop
                            return true;
                        }
                        pet.attachedToCursor = true;
                        moveStay(pet);
                    }
                    else
                        return false;
                }
                if (pet.cursorSpeed > P.perchBreakSpeed || glm::length(c - here) > P.perchBreakDist ||
                    pet.elapsed > P.perchBoredSec)
                    return true; // exitBehaviour drops us
                phys.x = c.x;
                phys.y = c.y;
                phys.vx = 0.0f;
                phys.vy = 0.0f;
                phys.onGround = false;
                M.affection = std::min(1.0f, M.affection + 0.02f * dt);
                lookAt(pet, c, 0.9f);
                return false;
            }

            case B::Petted:
                if (pet.gesture.gesture == CursorGesture::Petting)
                    pet.timer = 1.2f;
                pet.purrTimer -= dt;
                if (pet.purrTimer <= 0.0f && P.purrAmp > 0.0f)
                {
                    ripple(w, phys, 1.4f * petPleasure(pet), 58.0f); // soft rhythmic purr through the UI
                    pet.purrTimer = 0.45f;
                }
                // Eyes half shut: it barely looks at the hand.
                {
                    const float pl = petPleasure(pet);
                    const float ramp = pl > 0.0f ? std::min(1.0f, pet.purrBlend / pl) : 0.0f;
                    lookAt(pet, w.cursor.pos(), 0.6f * (1.0f - 0.6f * ramp));
                }
                if (pet.elapsed > P.petToleranceSec)
                {
                    // Had enough: wander off and leave the cursor alone for a bit.
                    M.avoidCursorTimer = std::max(M.avoidCursorTimer, P.shooAvoidSec * 0.3f);
                    pet.nextHint = B::Explore;
                    return true;
                }
                return pet.timer <= 0.0f;

            case B::BuildWatch:
                if (!w.session.buildRunning)
                    return true;
                if (pet.phase == 0)
                {
                    if (lr.arrived || lr.failed || pet.move.mode == MoveMode::Stay)
                    {
                        pet.phase = 1;
                        pet.phaseTime = 0.0f;
                        pet.anchor = here;
                        moveStay(pet);
                    }
                    return false;
                }
                lookAt(pet, focusPoint(w, here - glm::vec2(0.0f, 200.0f)), 0.5f);
                if (w.session.buildElapsed > 5.0f)
                {
                    switch (pet.species)
                    {
                    case PetSpecies::Fox: // impatient pacing
                        if (pet.phaseTime > 1.2f)
                        {
                            pet.phaseTime = 0.0f;
                            pet.patrolRight = !pet.patrolRight;
                            moveWalk(pet, pet.anchor.x + (pet.patrolRight ? 50.0f : -50.0f), false);
                        }
                        setRest(pet, "idle", true);
                        break;
                    case PetSpecies::Cat: // grooming
                        setRest(pet, "idle_alt", true);
                        break;
                    case PetSpecies::Owl:
                        setRest(pet, "sit", true);
                        break;
                    }
                }
                return false;

            case B::BuildCelebrate:
                switch (pet.species)
                {
                case PetSpecies::Cat: // smug sit + small hop
                    if (pet.phase == 0 && pet.elapsed > 0.25f && phys.onGround)
                    {
                        hopInPlace(w, pet, phys, P.hopPx);
                        pet.phase = 1;
                    }
                    else if (pet.phase == 1 && lr.arrived)
                    {
                        moveStay(pet);
                        pet.phase = 2;
                    }
                    break;
                case PetSpecies::Fox: // zoomies
                {
                    const NavSurface *cur = w.nav.find(surfaceOf(phys));
                    if (lr.landed)
                        ripple(w, phys, 7.0f, 110.0f);
                    switch (pet.phase)
                    {
                    case 0:
                        if (!cur)
                        {
                            pet.phase = 4;
                            break;
                        }
                        moveWalk(pet, cur->right() - 14.0f, true);
                        pet.phase = 1;
                        break;
                    case 1:
                    case 3:
                        if (lr.arrived || lr.failed)
                        {
                            hopInPlace(w, pet, phys, P.hopPx);
                            pet.phase += 1;
                        }
                        break;
                    case 2:
                        if (lr.arrived)
                        {
                            if (cur)
                                moveWalk(pet, cur->x + 14.0f, true);
                            pet.phase = 3;
                        }
                        break;
                    case 4:
                        if (lr.arrived || phys.onGround)
                        {
                            moveStay(pet);
                            pet.phase = 5;
                        }
                        break;
                    default:
                        break;
                    }
                    break;
                }
                case PetSpecies::Owl: // dignified hoot + short flight
                    if (pet.phase == 0 && pet.elapsed > 0.9f && phys.onGround)
                    {
                        hopInPlace(w, pet, phys, P.hopPx, true);
                        setRest(pet, "sit", true);
                        pet.phase = 1;
                    }
                    else if (pet.phase == 1 && lr.arrived)
                    {
                        moveStay(pet);
                        pet.phase = 2;
                    }
                    break;
                }
                return pet.timer <= 0.0f;

            case B::BuildParty:
            {
                static constexpr float kJumpAt[3] = {0.15f, 0.85f, 1.55f};
                if (pet.counter < 3 && w.now >= pet.partyStart + kJumpAt[pet.counter] && phys.onGround)
                {
                    ripple(w, phys, 9.0f, 120.0f);
                    hopInPlace(w, pet, phys, P.hopPx);
                    pet.counter += 1;
                }
                if (pet.counter >= 3 && pet.phase == 0 && phys.onGround && w.now > pet.partyStart + 2.1)
                {
                    setRest(pet, "call", false, true);
                    pet.phase = 1;
                }
                return pet.timer <= 0.0f;
            }

            case B::BuildFail:
                if (pet.species == PetSpecies::Fox && pet.phase == 0 && pet.elapsed > 0.7f && phys.onGround)
                {
                    hopInPlace(w, pet, phys, P.hopPx * 0.6f); // half-hearted
                    pet.phase = 1;
                }
                if (pet.species == PetSpecies::Owl) // slow, stoic head turn toward you
                    lookAt(pet, focusPoint(w, here - glm::vec2(0.0f, 200.0f)),
                           0.8f * std::min(1.0f, pet.elapsed / 1.2f));
                return pet.timer <= 0.0f;

            case B::BuildComfort:
                if (w.session.buildRunning)
                    return true;
                if (pet.phase == 0 && (lr.arrived || lr.failed || pet.move.mode == MoveMode::Stay))
                {
                    pet.phase = 1;
                    moveStay(pet);
                }
                if (w.cursor.hasPosition())
                    lookAt(pet, w.cursor.pos(), 0.4f);
                return pet.timer <= 0.0f;

            case B::BreakpointFreeze:
                if (!w.session.breakpointActive)
                    return true;
                if (pet.species == PetSpecies::Owl && pet.phase == 0 && pet.elapsed > 1.0f)
                {
                    setRest(pet, "sit", true); // detective crouch after the hoot
                    pet.phase = 1;
                }
                lookAt(pet, w.session.breakpointPos, 0.95f);
                return pet.timer <= 0.0f;

            case B::InspectDiagnostic:
            {
                const DiagnosticMemory &d = w.session.diagnostic;
                if (!d.active)
                    return true;
                lookAt(pet, d.pos, 0.85f);
                if (pet.phase == 0)
                {
                    const bool close = phys.onGround && std::abs(phys.x - d.pos.x) < 30.0f && std::abs(phys.y - d.pos.y) < 60.0f;
                    if (lr.arrived || lr.failed || close)
                    {
                        pet.phase = 1;
                        pet.phaseTime = 0.0f;
                        moveStay(pet);
                        switch (pet.species)
                        {
                        case PetSpecies::Cat: // swat it
                            setRest(pet, "attack", false, true);
                            ripple(w, phys, 4.0f, 72.0f);
                            break;
                        case PetSpecies::Fox: // hop + bark to point it out
                            hopInPlace(w, pet, phys, P.hopPx * 0.6f);
                            setRest(pet, "call", false, true);
                            break;
                        case PetSpecies::Owl: // stare down at it
                            setRest(pet, "sit", true);
                            break;
                        }
                    }
                    return pet.timer <= 0.0f;
                }
                return pet.phaseTime > 1.6f;
            }

            case B::TreatSnack:
                return pet.timer <= 0.0f;

            case B::LayoutStartle:
                return lr.arrived || pet.timer <= 0.0f;

            case B::Social:
                return !w.social.tickParticipant(w, self, pet, phys, dt);

            case B::Patrol:
                return pet.timer <= 0.0f || lr.failed;

            case B::Explore:
                if (lr.arrived && pet.phase == 0)
                {
                    moveStay(pet);
                    setRest(pet, "sit", true);
                    pet.phase = 1;
                    pet.timer = std::min(pet.timer, randf(pet, 1.0f, 2.5f));
                }
                return pet.timer <= 0.0f || lr.failed;

            case B::CozySupervise:
                if (pet.phase == 0 && (lr.arrived || lr.failed || pet.move.mode == MoveMode::Stay))
                {
                    pet.phase = 1;
                    moveStay(pet);
                }
                if (pet.phase == 1)
                    lookAt(pet, focusPoint(w, here - glm::vec2(0.0f, 200.0f)), 0.5f);
                return pet.timer <= 0.0f;

            case B::Sleep:
            {
                if (pet.phase == 0)
                {
                    if (lr.arrived || lr.failed || pet.move.mode == MoveMode::Stay || pet.timer <= 0.0f)
                    {
                        pet.phase = 1;
                        moveStay(pet);
                        setRest(pet, "sleep", true);
                        pet.timer = randf(pet, 8.0f, 14.0f);
                    }
                    return false;
                }
                // Tiny cursor jitter is ignored; only a lingering or fast-close cursor wakes us.
                const bool disturbed = pet.zone.innerTime > 0.6f ||
                                       (pet.zone.zone != CursorZone::Outside && pet.cursorSpeed > 900.0f);
                if (disturbed)
                {
                    M.glanceAt(w.cursor.pos(), 1.0f);
                    playOverlay(pet, "call", 0.8f);
                    return true;
                }
                if (pet.timer <= 0.0f)
                {
                    if (M.energy > 0.85f || w.session.idleSinceInput < 5.0f)
                        return true;
                    pet.timer = randf(pet, 4.0f, 8.0f);
                }
                return false;
            }

            case B::IdleQuirk:
                return pet.timer <= 0.0f;

            case B::CursorTease:
            {
                if (M.avoidCursorTimer > 0.0f || M.teaseLevel < 0.1f)
                    return true;
                const glm::vec2 c = w.cursor.pos();
                if (glm::length(c - here) < 40.0f)
                {
                    moveStay(pet); // perching is only via paw dwell, never by pouncing
                    setRest(pet, "sit", true);
                }
                else if (pet.phaseTime > 0.3f)
                {
                    pet.phaseTime = 0.0f;
                    if (const NavSurface *s = w.nav.surfaceUnder(c))
                        moveGoTo(pet, s->id, c.x, true, P.canGlide);
                }
                lookAt(pet, c, 0.95f);
                return pet.timer <= 0.0f;
            }

            case B::ClearCaretLine:
                return lr.arrived || lr.failed || pet.timer <= 0.0f || !w.session.inFlow;
            }
            return true;
        }

        // --------------------------------------------------------- arbitration
        B pickGoal(BrainWorld &w, entt::entity self, PetComponent &pet)
        {
            const PetPersonality &P = pet.personality;
            const PetMemory &M = pet.memory;
            const SessionMemory &S = w.session;
            const bool tired = aloof(pet);

            float sleep = P.wSleep * ((1.0f - M.energy) * 1.2f + (S.idleSinceInput > 20.0f ? 0.4f : 0.0f) + P.laziness * 0.3f);
            if (M.energy > 0.8f)
                sleep *= 0.2f;
            if (S.inFlow)
                sleep *= 0.7f;

            struct C
            {
                B b;
                float s;
            };
            const C cands[] = {
                {B::Patrol, P.wPatrol * P.patrolTendency * (0.4f + 0.6f * M.energy) * (1.0f - 0.5f * M.focusRespect)},
                {B::Explore, P.wExplore * (0.25f + 0.5f * M.energy + 0.3f * M.mischief) * (1.0f - 0.6f * M.focusRespect) *
                                 (1.0f - 0.5f * P.laziness)},
                {B::CozySupervise, tired ? 0.0f
                                         : P.wCozy * (0.2f + 0.6f * M.affection) *
                                               (S.caretKnown ? (S.inFlow ? 1.3f : 0.6f) : 0.4f)},
                {B::Sleep, sleep},
                {B::IdleQuirk, P.wQuirk * 0.45f},
                {B::CursorTease, (tired || M.avoidCursorTimer > 0.0f)
                                     ? 0.0f
                                     : P.wTease * M.teaseLevel * M.energy * (1.0f - M.focusRespect) * 2.0f},
                // Another pet: the best interaction both moods allow (scored, not started).
                {B::Social, 0.0f},
            };
            const SocialProposal social = w.social.propose(w, self);

            // Mood tilts every option the same way: score += V * valence + A * arousal.
            auto moodTerm = [&](B b) {
                const float v = M.valence, a = M.arousal;
                switch (b)
                {
                case B::Patrol: return P.moodPatrolV * v + P.moodPatrolA * a;
                case B::Explore: return P.moodExploreV * v + P.moodExploreA * a;
                case B::CozySupervise: return P.moodCozyV * v + P.moodCozyA * a;
                case B::Sleep: return P.moodSleepV * v + P.moodSleepA * a;
                case B::IdleQuirk: return P.moodQuirkV * v + P.moodQuirkA * a;
                case B::CursorTease: return P.moodTeaseV * v + P.moodTeaseA * a;
                case B::Social: return P.moodSocialV * v + P.moodSocialA * a;
                default: return 0.0f;
                }
            };

            B best = B::IdleQuirk;
            float bestScore = -1.0e9f;
            for (const C &c : cands)
            {
                float base = c.s;
                if (c.b == B::Social)
                {
                    if (social.kind == SocialKind::None)
                        continue;
                    base = social.utility * socialTuning(w).utilityScale;
                }
                else if (base <= 0.0f)
                    continue; // gated off (tired, avoiding the cursor, ...): mood can't revive it
                const int gi = goalIndex(c.b);
                // Sleep is homeostatic (energy decides); everything else wears off with repetition.
                const float fresh = (c.b == B::Sleep || gi < 0) ? 1.0f : 1.0f - M.goalSatiation[static_cast<std::size_t>(gi)];
                float s = base * fresh + moodTerm(c.b) + randf(pet, -0.08f, 0.08f);
                if (c.b == pet.behaviour)
                    s += P.goalStickiness; // hysteresis
                if (s > bestScore)
                {
                    bestScore = s;
                    best = c.b;
                }
            }
            if (best == B::Social)
                pet.pendingSocial = social;
            return best;
        }

        B resumeBehaviour(const BrainWorld &w)
        {
            if (w.session.breakpointActive && w.session.breakpointElapsed < 60.0f)
                return B::BreakpointFreeze;
            if (w.session.buildRunning && w.session.buildElapsed < 300.0f)
                return B::BuildWatch;
            return B::None;
        }

        void chooseNext(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys)
        {
            const B hint = pet.nextHint;
            pet.nextHint = B::None;
            if (hint != B::None)
            {
                transition(w, self, pet, phys, hint);
                return;
            }
            const B resume = resumeBehaviour(w);
            if (resume != B::None && resume != pet.behaviour)
            {
                transition(w, self, pet, phys, resume);
                return;
            }
            transition(w, self, pet, phys, pickGoal(w, self, pet));
        }

        // ------------------------------------------------------------- partners
        // Another pet asks: the answer is this pet's own utility for doing that with that pet.
        void answerInvite(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, const Stimulus &s)
        {
            if (!w.registry.valid(s.from))
                return;
            // Busy (reacting to you, already playing, asleep, mid-air): a plain no, no hard feelings.
            if (isSleeping(pet) || !phys.onGround || w.social.busyWithOther(self, s.from) || !accepts(pet, B::Social))
            {
#ifdef XELL_PETS_TRACE
                std::fprintf(stderr, "[%8.2f]   invite %s from %u: busy (%s)\n", w.now, socialKindName(s.social),
                             agentIdOf(s.from), behaviourName(pet.behaviour));
#endif
                w.social.declined(w, self, s.from, true);
                return;
            }
            const PetPersonality &P = pet.personality;
            const float u = w.social.utility(w, s.social, self, s.from, false);
            const float yes = sigmoid(socialTuning(w).acceptSharpness * (u - P.refuseBias));
#ifdef XELL_PETS_TRACE
            std::fprintf(stderr, "[%8.2f]   invite %s from %u: u=%.2f p(yes)=%.2f\n", w.now, socialKindName(s.social),
                         agentIdOf(s.from), u, yes);
#endif
            if (randf(pet, 0.0f, 1.0f) < yes)
            {
                pet.joinFrom = s.from;
                pet.joinKind = s.social;
                transition(w, self, pet, phys, B::Social);
                return;
            }
            burst(pet, EmoteKind::Puff, s.from);
            pet.memory.glanceAt(s.from, 1.0f);
            w.social.declined(w, self, s.from, false);
        }

        // Poked (maybe awake from a nap): play back, or huff and carry on. Its own call.
        void answerPoke(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, const Stimulus &s)
        {
            if (!w.registry.valid(s.from))
                return;
            const PetPersonality &P = pet.personality;
            PetMemory &M = pet.memory;
            const PetSpecies poker = w.registry.get<PetComponent>(s.from).species;
            const bool asleep = isSleeping(pet);
            // Being woken costs in proportion to how much it still needed the sleep.
            const float grogginess = asleep ? (1.0f - M.energy) : 0.0f;
            const float u = w.social.utility(w, SocialKind::Tag, self, s.from, false) - grogginess;
            const float yes = sigmoid(socialTuning(w).acceptSharpness * (u - P.refuseBias));
            const bool free = phys.onGround && !w.social.busyWithOther(self, s.from) && accepts(pet, B::Social);
#ifdef XELL_PETS_TRACE
            std::fprintf(stderr, "[%8.2f]   poked by %u (asleep=%d): u=%.2f p(play)=%.2f\n", w.now, agentIdOf(s.from),
                         asleep, u, yes);
#endif
            if (free && randf(pet, 0.0f, 1.0f) < yes)
            {
                if (asleep)
                    M.kick(0.3f * P.kickPokedAwake);
                pet.joinFrom = s.from;
                pet.joinKind = SocialKind::Poke;
                transition(w, self, pet, phys, B::Social);
                return;
            }
            M.kick(asleep ? P.kickPokedAwake : 0.5f * P.kickPokedAwake);
            M.adjustLiking(poker, -P.likingLoss * (asleep ? 1.0f : 0.5f));
            M.annoyance = std::min(1.0f, M.annoyance + (asleep ? 0.25f : 0.1f));
            burst(pet, EmoteKind::Puff, s.from);
            if (!asleep)
                M.glanceAt(s.from, 1.2f);
            w.social.declined(w, self, s.from, false); // stays asleep / keeps doing its thing
        }

        // ------------------------------------------------------------- stimuli
        void handleStimulus(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, const Stimulus &s)
        {
            PetMemory &M = pet.memory;
            const bool sleeping = isSleeping(pet);
            switch (s.type)
            {
            case StimulusType::FileSaved:
            {
                // "Treat dropped": eat if peckish or idle, otherwise just a head twitch.
                const B b = pet.behaviour;
                const bool idleish = b == B::None || b == B::IdleQuirk || b == B::Patrol || b == B::CozySupervise;
                const bool canEat = tierOf(b) >= Tier::Goal && !sleeping && (M.treatCraving > 0.55f || idleish);
                if (!(canEat && tryTransition(w, self, pet, phys, B::TreatSnack)) && !sleeping)
                    M.glanceAt(s.pos, 0.6f);
                break;
            }
            case StimulusType::BuildStarted:
                if (sleeping && M.energy < 0.3f)
                    break; // too sleepy to care
                tryTransition(w, self, pet, phys, B::BuildWatch);
                break;
            case StimulusType::BuildPassed:
                M.kick(pet.personality.kickBuildPassed);
                tryTransition(w, self, pet, phys, B::BuildCelebrate);
                break;
            case StimulusType::BuildParty:
                pet.partyStart = s.when;
                tryTransition(w, self, pet, phys, B::BuildParty);
                break;
            case StimulusType::BuildFailed:
                M.kick(pet.personality.kickBuildFailed);
                tryTransition(w, self, pet, phys, B::BuildFail);
                break;
            case StimulusType::BuildComfort:
                tryTransition(w, self, pet, phys, B::BuildComfort);
                break;
            case StimulusType::DiagnosticAssigned:
                if (!tryTransition(w, self, pet, phys, B::InspectDiagnostic) && w.session.diagnostic.claimedBy == self)
                    w.session.diagnostic.claimedBy = entt::null;
                break;
            case StimulusType::BreakpointHit:
                tryTransition(w, self, pet, phys, B::BreakpointFreeze);
                break;
            case StimulusType::DebugContinued:
                break; // BreakpointFreeze ends itself when session.breakpointActive drops
            case StimulusType::SurfaceShifted:
                if (phys.onGround && pet.behaviour != B::LayoutStartle && !pet.attachedToCursor)
                    tryTransition(w, self, pet, phys, B::LayoutStartle);
                break;
            case StimulusType::SocialInvite:
                answerInvite(w, self, pet, phys, s);
                break;
            case StimulusType::Poked:
                answerPoke(w, self, pet, phys, s);
                break;
            }
        }

        // ------------------------------------------------------ presentation
        void syncAnimation(PetComponent &pet, const PetPhysicsState &phys, const LocomotionResult &lr, float dt)
        {
            pet.overlayTimer = std::max(0.0f, pet.overlayTimer - dt);
            if (pet.attachedToCursor)
            {
                playClip(pet, "sit", true, 0.15f);
                return;
            }
            if (!phys.onGround)
            {
                if (pet.personality.canGlide && phys.vy > -40.0f)
                {
                    if (!playClip(pet, "fly", true, 0.1f))
                        playClip(pet, "jump", false, 0.1f);
                }
                else
                    playClip(pet, "jump", false, 0.1f);
                return;
            }
            if (lr.walking)
            {
                if (lr.running)
                {
                    if (!playClip(pet, "run", true, 0.12f))
                        playClip(pet, "fly", true, 0.12f);
                }
                else
                    playClip(pet, "walk", true, 0.12f);
                return;
            }
            if (pet.overlayTimer > 0.0f && pet.overlayClip)
            {
                playClip(pet, pet.overlayClip, false, 0.12f);
                return;
            }
            playClip(pet, pet.restClip, pet.restLoop, 0.15f);
        }

        void updateHead(BrainWorld &w, PetComponent &pet, const PetPhysicsState &phys, float dt)
        {
            const glm::vec2 head = headPos(w, phys);
            float targetW = 0.0f;
            glm::vec2 target = pet.lastLookTarget;
            const PetMemory &M = pet.memory;

            if (pet.lookOverride)
            {
                target = pet.lookPoint;
                targetW = pet.lookWeight;
            }
            else if (M.glanceTimer > 0.0f)
            {
                targetW = 0.8f;
                target = M.glancePoint;
                if (M.glanceEntity != entt::null && w.registry.valid(M.glanceEntity))
                    if (const auto *o = w.registry.try_get<PetPhysicsState>(M.glanceEntity))
                        target = {o->x, o->y - w.displaySizePx * 0.4f};
            }
            else if (!isSleeping(pet) && w.cursor.active())
            {
                target = w.cursor.pos();
                targetW = pet.zone.lookWeight * (aloof(pet) ? 0.35f : 0.95f);
            }

            // Don't twist the neck to look behind while walking.
            if (pet.lastLoco.walking)
            {
                const float ahead = (target.x - phys.x) * (phys.facingRight ? 1.0f : -1.0f);
                if (ahead < -20.0f)
                    targetW *= 0.3f;
            }
            if (isSleeping(pet) && !pet.lookOverride)
                targetW = 0.0f;

            pet.lookSmoothed += (targetW - pet.lookSmoothed) * std::min(1.0f, dt * 6.0f);
            if (targetW > 0.01f)
                pet.lastLookTarget = target;

            if (pet.lookSmoothed < 0.02f)
                pet.animator.clearHeadOverride();
            else
                pet.animator.aimHeadAt(head, pet.lastLookTarget, phys.yawDeg, pet.lookSmoothed);
        }
        // Petting pleasure, shown with the whole body: slow breathing squash, a fine purr
        // vibration, leaning into the hand, eyes closing. Every amplitude is personality.
        void updateBody(BrainWorld &w, PetComponent &pet, const PetPhysicsState &phys, float dt)
        {
            constexpr float kTwoPi = 6.28318530718f;
            const PetPersonality &P = pet.personality;
            const bool petted = pet.behaviour == B::Petted;
            const float pleasure = petPleasure(pet);
            const float target = petted ? pleasure : 0.0f;
            pet.purrBlend += (target - pet.purrBlend) * std::min(1.0f, dt * (petted ? 2.5f : 4.0f));
            if (pet.purrBlend < 0.001f)
                pet.purrBlend = 0.0f;

            pet.purrPhase = std::fmod(pet.purrPhase + dt * kTwoPi * P.purrHz, kTwoPi);
            pet.breathePhase = std::fmod(pet.breathePhase + dt * kTwoPi * P.breatheHz, kTwoPi);
            const float b = pet.purrBlend;
            const float breathe = std::sin(pet.breathePhase) * P.breatheAmp * b;
            const float purr = std::sin(pet.purrPhase) * P.purrAmp * b;
            // How far the petting has built up, 0..1, whatever the species' pleasure scale: the body
            // language is shaped by its own personality amplitudes, so a stoic pet still shows it.
            const float ramp = pleasure > 0.0f ? std::min(1.0f, b / pleasure) : 0.0f;
            const float puff = P.petPuff * ramp;
            pet.body.scaleY = 1.0f + breathe - purr * 0.5f + puff;
            pet.body.scaleX = 1.0f - breathe * 0.5f + purr + puff;

            float lean = 0.0f;
            float side = 0.0f; // which side the hand is on, -1..1
            if (petted && w.cursor.hasPosition())
            {
                side = std::clamp((w.cursor.pos().x - phys.x) / (w.displaySizePx * 0.5f), -1.0f, 1.0f);
                lean = side * P.petLeanDeg * ramp;
            }
            pet.leanSmoothed += (lean - pet.leanSmoothed) * std::min(1.0f, dt * 5.0f);
            pet.body.leanDeg = pet.leanSmoothed;
            pet.tiltSmoothed += (side - pet.tiltSmoothed) * std::min(1.0f, dt * 5.0f);

            // Eyelids borrowed from the sleep clip, so it works for every model. They drift open and
            // shut a little (a happy flutter, or a slow blink) on top of being held shut.
            pet.flutterPhase = std::fmod(pet.flutterPhase + dt * kTwoPi * P.petEyeFlutterHz, kTwoPi);
            const float flutter = 1.0f - P.petEyeFlutter * 0.5f * (1.0f + std::sin(pet.flutterPhase));
            const float eyes = ramp * P.petEyeClose * std::clamp(flutter, 0.0f, 1.0f);
            pet.animator.setNodePoseFromClip("lids", "sleep", eyes);

            // Skeleton body language (model-space rotations; weights ease with the ramp).
            pet.wagPhase = std::fmod(pet.wagPhase + dt * kTwoPi * P.petTailWagHz, kTwoPi);
            pet.wingPhase = std::fmod(pet.wingPhase + dt * kTwoPi * P.petWingFlutterHz, kTwoPi);
            PetAnimator &an = pet.animator;
            const float sideSign = pet.tiltSmoothed;
            // head: cocked toward the hand, pushing down into it with the slow breathing
            const float nuzzle = P.petNuzzleDeg * (0.65f + 0.35f * std::sin(pet.breathePhase));
            an.setBoneModelRotation("head", {nuzzle, 0.0f, -sideSign * P.petHeadTiltDeg}, ramp);
            // ears (bones are named Ear_L / Ear_R; +X is the animal's left): back, and out to the sides
            an.setBoneModelRotation("ear_l", {-P.petEarBackDeg, 0.0f, -P.petEarSplayDeg}, ramp);
            an.setBoneModelRotation("ear_r", {-P.petEarBackDeg, 0.0f, P.petEarSplayDeg}, ramp);
            // tail: side-to-side wag, each segment trailing the one before
            const float wag = std::sin(pet.wagPhase) * P.petTailWagDeg;
            const float wag2 = std::sin(pet.wagPhase - 0.9f) * P.petTailWagDeg * 1.3f;
            // lifted above the back so it shows from the front, swishing up and down as it wags
            const float lift = P.petTailLiftDeg * (0.75f + 0.25f * std::sin(pet.wagPhase * 0.5f));
            an.setBoneModelRotation("tail_1", {lift, wag, 0.0f}, ramp);
            an.setBoneModelRotation("tail_2", {lift * 0.5f, wag2, 0.0f}, ramp);
            // wings: loosen away from the body and ruffle
            const float ruffle = std::sin(pet.wingPhase) * P.petWingDeg * 0.33f;
            an.setBoneModelRotation("wing_l", {0.0f, 0.0f, -(P.petWingDeg + ruffle)}, ramp);
            an.setBoneModelRotation("wing_r", {0.0f, 0.0f, P.petWingDeg + ruffle}, ramp);
        }

        // What it shows. One decision per tick, from the state it is actually in, so an emote
        // can never outlive its reason (EmoteSystem fades the rest out when this changes).
        void updateExpression(BrainWorld &w, entt::entity self, PetComponent &pet, const PetPhysicsState &phys)
        {
            const PetPersonality &P = pet.personality;
            PetMemory &M = pet.memory;
            Expression e{};
            if (pet.behaviour == B::Petted && pet.purrBlend > 0.25f * petPleasure(pet) && petPleasure(pet) > 0.0f)
                e.kind = EmoteKind::Hearts;
            else if (isSleeping(pet))
            {
                e.kind = EmoteKind::Zzz;
                const entt::entity mate = M.curledWith;
                if (mate != entt::null && w.registry.valid(mate))
                {
                    const auto &mp = w.registry.get<PetComponent>(mate);
                    const auto &mph = w.registry.get<PetPhysicsState>(mate);
                    if (isSleeping(mp) && std::abs(mph.x - phys.x) < w.displaySizePx * 1.2f && std::abs(mph.y - phys.y) < 4.0f)
                        e.target = mate; // one shared chain between them
                }
            }
            else if (pet.behaviour == B::Social)
                e = w.social.expressionFor(self);
            pet.expression = e;

            // Moods spill over now and then while idling: a happy hum, a grumpy huff.
            const bool idle = tierOf(pet.behaviour) == Tier::Goal && !isSleeping(pet) && phys.onGround &&
                              !pet.lastLoco.walking;
            if (!idle)
                return;
            if (M.valence > P.humThreshold && M.humTimer <= 0.0f)
            {
                burst(pet, EmoteKind::Note);
                M.humTimer = P.humIntervalSec * randf(pet, 0.7f, 1.3f);
            }
            else if (M.valence < P.huffThreshold && M.huffTimer <= 0.0f)
            {
                burst(pet, EmoteKind::Puff);
                M.huffTimer = P.huffIntervalSec * randf(pet, 0.7f, 1.3f);
            }
        }
    } // namespace

    // =================================================================== API
    float randf(PetComponent &pet, float a, float b)
    {
        return std::uniform_real_distribution<float>(a, b)(pet.rng);
    }

    JumpAbility jumpAbility(const PetPersonality &p) { return {p.jumpMaxRisePx, p.jumpMaxGapPx}; }

    glm::vec2 headPos(const BrainWorld &w, const PetPhysicsState &phys)
    {
        return {phys.x, phys.y - w.displaySizePx * 0.46f};
    }

    bool isSleeping(const PetComponent &pet) { return pet.behaviour == B::Sleep && pet.phase == 1; }

    float impulseScale(const BrainWorld &w)
    {
        if (w.session.quietMode)
            return 0.5f;
        if (w.session.inFlow)
            return 0.6f;
        return 1.0f;
    }

    PickQuery makePick(const BrainWorld &w, const PetComponent &pet, const PetPhysicsState &phys)
    {
        PickQuery q;
        // Snapshot the utility-field inputs: pre-decayed pulses + boredom trail (fixed arrays, no heap).
        const SessionMemory &S = w.session;
        FieldInputs &F = q.field;
        F.timeSec = static_cast<float>(w.now);
        F.hasMind = S.mindKnown;
        F.mind = S.mindPos;
        F.activity = S.activityEnergy;
        for (const EventPulse &pl : S.pulses)
        {
            if (!pl.alive || F.pulseCount >= kMaxPulses)
                continue;
            F.pulses[static_cast<std::size_t>(F.pulseCount++)] = {pl.pos, pl.amp * std::exp(-pl.age / pl.tau), pl.sigma};
        }
        const float tau = std::max(1.0f, pet.personality.tauMemSec);
        for (const RestSpot &r : pet.memory.rest)
        {
            if (!r.valid || F.restCount >= kMaxRestSpots)
                continue;
            const float age = static_cast<float>(std::max(0.0, w.now - r.lastTime));
            const float dwell = std::min(1.0f, (r.dwell + 1.5f) / 20.0f);
            F.rests[static_cast<std::size_t>(F.restCount++)] = {r.pos, dwell * std::exp(-age / tau)};
        }
        q.personality = &pet.personality;
        q.from = posOf(phys);
        q.hasCurrent = phys.onGround;
        q.current = surfaceOf(phys);
        q.jump = jumpAbility(pet.personality);
        q.agents = &w.env.agents();
        q.self = pet.agentId;
        q.body = bodyBox(pet, phys);
        q.personalSpace = pet.personality.personalSpacePx;
        q.places = &pet.memory.places;
        q.placeWeight = pet.personality.wPlace;
        q.liking = &pet.memory.liking;
        q.likingWeight = pet.personality.wLiking;
        return q;
    }

    const SocialTuning &socialTuning(const BrainWorld &w)
    {
        static const SocialTuning kDefaults{};
        return w.socialTuning ? *w.socialTuning : kDefaults;
    }

    float petPleasure(const PetComponent &pet)
    {
        const PetPersonality &P = pet.personality;
        return std::clamp(P.petPleasure * (1.0f + P.moodPetGain * pet.memory.valence), 0.0f, 1.0f);
    }

    void burst(PetComponent &pet, EmoteKind kind, entt::entity target)
    {
        pet.burstKind = kind;
        pet.burstTarget = target;
        ++pet.burstSeq;
    }

    glm::vec2 placeUV(const BrainWorld &w, const PetPhysicsState &phys)
    {
        return {std::clamp(phys.x / std::max(1.0f, w.nav.viewportW()), 0.0f, 1.0f),
                std::clamp(phys.y / std::max(1.0f, w.nav.viewportH()), 0.0f, 1.0f)};
    }

    void rememberPlace(const BrainWorld &w, PetComponent &pet, const PetPhysicsState &phys, float amount)
    {
        pet.memory.places.deposit(placeUV(w, phys), amount, pet.personality.placeSigma);
    }

    BodyBox bodyBox(const PetComponent &pet, const PetPhysicsState &phys)
    {
        return pet.bounds.oriented(phys.yawDeg);
    }

    HopRoom hopRoom(const BrainWorld &w, const PetComponent &pet, const PetPhysicsState &phys)
    {
        const PetPersonality &P = pet.personality;
        return w.env.hopRoom(phys, bodyBox(pet, phys), P.hopPx, P.hopMinArcPx, P.evadeHopPx);
    }

    void hopInPlace(const BrainWorld &w, PetComponent &pet, const PetPhysicsState &phys, float height, bool glide)
    {
        if (!phys.onGround || !hopRoom(w, pet, phys).inPlace)
        {
            // No room to jump (e.g. under the top edge): cheer out loud instead. A zero-height hop
            // is declined by locomotion, which reports it 'arrived', so the behaviour's phases advance.
            playOverlay(pet, "call", 0.9f);
            moveHop(pet, phys.x, 0.0f, glide);
            return;
        }
        // A lively pet cheers higher (the UI top still caps it).
        const float lively = std::max(0.0f, pet.memory.arousal);
        moveHop(pet, phys.x, height * (1.0f + pet.personality.moodHopGain * lively), glide);
    }

    void setRest(PetComponent &pet, const char *clip, bool loop, bool restart)
    {
        pet.restClip = clip;
        pet.restLoop = loop;
        if (restart)
            pet.currentClip = nullptr; // next sync replays it from the start
    }

    void playOverlay(PetComponent &pet, const char *clip, float seconds)
    {
        pet.overlayClip = clip;
        pet.overlayTimer = seconds;
        pet.currentClip = nullptr;
    }

    void moveStay(PetComponent &pet)
    {
        if (pet.move.mode == MoveMode::Stay)
            return;
        const auto serial = pet.move.serial + 1;
        pet.move = MoveIntent{};
        pet.move.serial = serial;
    }

    void moveWalk(PetComponent &pet, float x, bool run)
    {
        if (pet.move.mode == MoveMode::Walk)
        {
            pet.move.point.x = x;
            pet.move.run = run;
            return;
        }
        const auto serial = pet.move.serial + 1;
        pet.move = MoveIntent{};
        pet.move.mode = MoveMode::Walk;
        pet.move.point = {x, 0.0f};
        pet.move.run = run;
        pet.move.serial = serial;
    }

    void moveGoTo(PetComponent &pet, SurfaceId surface, float x, bool run, bool glide)
    {
        if (pet.move.mode == MoveMode::GoTo && pet.move.surface == surface)
        {
            pet.move.point.x = x;
            pet.move.run = run;
            pet.move.glide = glide;
            return;
        }
        const auto serial = pet.move.serial + 1;
        pet.move = MoveIntent{};
        pet.move.mode = MoveMode::GoTo;
        pet.move.surface = surface;
        pet.move.point = {x, 0.0f};
        pet.move.run = run;
        pet.move.glide = glide;
        pet.move.serial = serial;
    }

    void moveHop(PetComponent &pet, float landX, float height, bool glide)
    {
        const auto serial = pet.move.serial + 1;
        pet.move = MoveIntent{};
        pet.move.mode = MoveMode::Hop;
        pet.move.point = {landX, 0.0f};
        pet.move.hopHeight = height;
        pet.move.glide = glide;
        pet.move.serial = serial;
    }

    void moveHopTo(PetComponent &pet, SurfaceId surface, float x, bool glide)
    {
        const auto serial = pet.move.serial + 1;
        pet.move = MoveIntent{};
        pet.move.mode = MoveMode::Hop;
        pet.move.hopToSurface = true;
        pet.move.surface = surface;
        pet.move.point = {x, 0.0f};
        pet.move.glide = glide;
        pet.move.serial = serial;
    }

    void lookAt(PetComponent &pet, glm::vec2 p, float weight)
    {
        pet.lookOverride = true;
        pet.lookPoint = p;
        pet.lookWeight = weight;
    }

    void faceTowards(PetComponent &pet, const PetPhysicsState &self, float otherX)
    {
        pet.yawOverride = true;
        pet.yawTarget = otherX > self.x ? 35.0f : -35.0f;
    }

    bool accepts(const PetComponent &pet, Behaviour b)
    {
        if (pet.behaviour == B::None)
            return true;
        const Tier nt = tierOf(b), ct = tierOf(pet.behaviour);
        if (nt < ct)
            return true;
        if (nt > ct)
            return false;
        if (b == pet.behaviour)
            return nt != Tier::Goal; // re-trigger reactive events, never re-enter goals this way
        return urgencyOf(b) >= urgencyOf(pet.behaviour);
    }

    bool tryTransition(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, Behaviour b)
    {
        if (!accepts(pet, b))
            return false;
        transition(w, self, pet, phys, b);
        return true;
    }

    void transition(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, Behaviour b)
    {
#ifdef XELL_PETS_TRACE
        static const char *kSpecies[] = {"cat", "fox", "owl"};
        std::fprintf(stderr, "[%8.2f] %s: %s -> %s\n", w.now, kSpecies[static_cast<int>(pet.species)],
                     behaviourName(pet.behaviour), behaviourName(b));
#endif
        exitBehaviour(w, self, pet, phys);
        enter(w, self, pet, phys, b);
    }

    void tick(BrainWorld &w, entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt)
    {
        const PetPersonality &P = pet.personality;
        PetMemory &M = pet.memory;

        pet.timer -= dt;
        pet.elapsed += dt;
        pet.phaseTime += dt;
        pet.reconsiderTimer -= dt;
        pet.caretCheckCooldown = std::max(0.0f, pet.caretCheckCooldown - dt);
        pet.lookOverride = false;
        pet.yawOverride = false;

        // ---------------- Layer 1: perception ----------------
        const glm::vec2 paw{phys.x, phys.y};
        const glm::vec2 head = headPos(w, phys);
        const glm::vec2 body = paw - glm::vec2(0.0f, w.displaySizePx * 0.35f);
        pet.cursorSpeed = w.cursor.speed(w.now);
        updateCursorZone(pet.zone, {head, paw, w.cursor.pos(), pet.cursorSpeed, w.cursor.active(), dt}, P);

        pet.gesture = {};
        if (!pet.attachedToCursor && w.cursor.active())
        {
            GestureTuning gt;
            gt.petWindow = static_cast<double>(std::max(0.1f, P.petWindowSec));
            gt.petMinFlips = std::max(0, P.petMinStrokes - 1); // strokes = direction changes + 1
            gt.petInsideFraction = P.petInsideFraction;
            pet.gesture = detectGesture(w.cursor, {body, w.displaySizePx * 0.42f, P.baseAwarenessPx}, w.now, gt);
        }
        const bool petting = pet.gesture.gesture == CursorGesture::Petting;
        const bool teased = pet.gesture.gesture == CursorGesture::Tease;

        // ---------------- Layer 2: drives ----------------
        DriveInputs di;
        di.moving = pet.lastLoco.walking || !phys.onGround;
        di.sleeping = isSleeping(pet);
        di.petted = petting;
        di.teased = teased;
        di.teaseIntensity = pet.gesture.intensity;
        di.idleSinceInput = w.session.idleSinceInput;
        di.inFlow = w.session.inFlow;
        di.placeValue = M.places.valueAt(placeUV(w, phys));
        di.userActivity = w.session.activityEnergy;
        for (const AgentBox &a : w.env.agents())
            if (a.id != pet.agentId && glm::length(glm::vec2(a.x - phys.x, a.y - phys.y)) < P.socialRangePx * 0.5f)
                di.companyNear = true;
        updateDrives(M, P, di, dt);
        {
            const int cur = goalIndex(pet.behaviour);
            for (int g = 0; g < static_cast<int>(M.goalSatiation.size()); ++g)
            {
                float &sat = M.goalSatiation[static_cast<std::size_t>(g)];
                sat += g == cur ? dt / std::max(1.0f, P.goalBoredomSec) : -dt / std::max(1.0f, P.goalRecoverySec);
                sat = std::clamp(sat, 0.0f, 1.0f);
            }
        }
        // What it will remember about this spot.
        if (phys.onGround)
        {
            if (di.sleeping)
                rememberPlace(w, pet, phys, P.placeSlept * dt);
            if (pet.behaviour == B::Petted)
                rememberPlace(w, pet, phys, P.placePetted * dt);
        }
        M.noteRest({phys.x, phys.y}, phys.onGround && !pet.lastLoco.walking && std::abs(phys.vx) < 5.0f, w.now, dt);

        // ---------------- Layer 3: arbitration ----------------
        // Tier 0: reflexes
        if (pet.gesture.gesture == CursorGesture::Shoo && phys.onGround)
            tryTransition(w, self, pet, phys, B::ShooedEvade);
        if (pet.behaviour != B::Perched && perchReady(pet.zone, P) && phys.onGround && M.avoidCursorTimer <= 0.0f &&
            canPerchFrom(pet))
            transition(w, self, pet, phys, B::Perched);

        // Tier 1: user gestures + IDE events
        // (avoidCursorTimer: just shooed, or it has had enough petting for now)
        if (petting && pet.behaviour != B::Petted && pet.behaviour != B::ShooedEvade && M.avoidCursorTimer <= 0.0f)
            tryTransition(w, self, pet, phys, B::Petted);
        if (!pet.inbox.empty())
        {
            std::vector<Stimulus> inbox;
            inbox.swap(pet.inbox);
            for (const Stimulus &s : inbox)
                handleStimulus(w, self, pet, phys, s);
        }

        // Tier 3 urgent: get off the line being typed on
        if (tierOf(pet.behaviour) >= Tier::Goal && pet.behaviour != B::ClearCaretLine &&
            pet.caretCheckCooldown <= 0.0f && obstructsCaret(w, phys))
        {
            transition(w, self, pet, phys, B::ClearCaretLine);
        }

        // Tier 3: utility goals
        if (pet.behaviour == B::None)
            chooseNext(w, self, pet, phys);
        else if (tierOf(pet.behaviour) == Tier::Goal && pet.reconsiderTimer <= 0.0f &&
                 reconsidersPeriodically(pet))
        {
            const B b = pickGoal(w, self, pet);
            if (b != pet.behaviour)
                transition(w, self, pet, phys, b);
            else
                pet.reconsiderTimer = randf(pet, 1.5f, 3.0f);
        }

        // ---------------- execute ----------------
        if (tickBehaviour(w, self, pet, phys, dt))
            chooseNext(w, self, pet, phys);

        // ---------------- locomotion ----------------
        LocomotionResult lr{};
        if (!pet.attachedToCursor)
        {
            LocomotionEnv le{w.env, w.nav, w.impulses, impulseScale(w)};
            le.memory = &M;
            le.rng = &pet.rng;
            le.self = pet.agentId ? pet.agentId : agentIdOf(self);
            le.ignore = agentIdOf(w.social.partnerOf(self)); // the social partner may come close
            le.body = bodyBox(pet, phys);
            le.allowSeparation = !isSleeping(pet) && pet.behaviour != B::Social && pet.behaviour != B::Petted;
            lr = stepLocomotion(pet.loco, pet.move, phys, P, jumpAbility(P), le, dt);
        }
        pet.lastLoco = lr;
        if (lr.hardLanding)
        {
            w.hardLandings.push_back(self);
            if (tierOf(pet.behaviour) > Tier::Reflex)
                transition(w, self, pet, phys, B::HardLanding);
        }

        // ---------------- yaw: 0 = face user, +-68 when moving ----------------
        const bool moving = lr.walking || (!phys.onGround && std::abs(phys.vx) > 30.0f);
        const float targetYaw = moving ? (phys.facingRight ? 68.0f : -68.0f) : (pet.yawOverride ? pet.yawTarget : 0.0f);
        const float turn = (targetYaw - phys.yawDeg) * std::min(1.0f, dt * 8.0f);
        const float maxTurn = P.turnRateDegPerSec * dt; // never whips around faster than this
        phys.yawDeg += std::clamp(turn, -maxTurn, maxTurn);

        syncAnimation(pet, phys, lr, dt);
        updateHead(w, pet, phys, dt);
        updateBody(w, pet, phys, dt);
        updateExpression(w, self, pet, phys);
    }
} // namespace xell::pets::brain
