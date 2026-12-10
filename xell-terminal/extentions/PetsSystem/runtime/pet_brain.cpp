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
        constexpr float kStickiness = 0.15f;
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

        bool reconsidersPeriodically(B b)
        {
            return b == B::Patrol || b == B::Explore || b == B::IdleQuirk || b == B::CursorTease;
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
                moveStay(pet);
                setRest(pet, "hit", false, true);
                pet.timer = 0.9f;
                break;

            case B::ShooedEvade:
            {
                M.avoidCursorTimer = P.shooAvoidSec;
                M.annoyance = std::min(1.0f, M.annoyance + 0.35f);
                M.affection = std::max(0.0f, M.affection - 0.03f);
                float side = pet.gesture.dir.x;
                if (std::abs(side) < 0.1f)
                    side = phys.x - w.cursor.pos().x; // no flick direction: away from the cursor
                side = side >= 0.0f ? 1.0f : -1.0f;
                moveJump(pet, {clampViewX(w, phys.x + side * 110.0f), phys.y - 24.0f});
                setRest(pet, "idle", true);
                pet.timer = 6.0f;
                break;
            }

            case B::Perched:
                pet.attachedToCursor = false;
                moveJump(pet, w.cursor.pos() + glm::vec2(0.0f, -4.0f)); // tiny hop: cursor is already at the paw
                setRest(pet, "sit", true);
                pet.timer = 0.45f;
                break;

            // ---------------- Tier 1 ----------------
            case B::Petted:
                moveStay(pet);
                setRest(pet, randf(pet, 0.0f, 1.0f) < 0.5f ? "sit" : "idle_alt", true);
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
                const NavSurface *s = nullptr;
                if (pet.species == PetSpecies::Owl)
                    s = w.nav.ledgeAbove(d, 30.0f, 400.0f); // stare down from above
                if (!s)
                    s = w.nav.surfaceUnder(d);
                if (!s)
                {
                    moveStay(pet);
                    pet.timer = 0.0f;
                    break;
                }
                const bool run = pet.species == PetSpecies::Fox || glm::length(d - here) > 220.0f;
                moveGoTo(pet, s->id, d.x, run, P.canGlide);
                setRest(pet, "idle", true);
                pet.timer = 7.0f;
                break;
            }

            case B::TreatSnack:
                moveStay(pet);
                setRest(pet, "eat", false, true);
                M.treatCraving = 0.0f;
                ripple(w, phys, 2.5f, 64.0f);
                pet.timer = 1.6f;
                break;

            case B::LayoutStartle:
                moveJump(pet, {phys.x, phys.y - 30.0f});
                setRest(pet, "idle", true);
                pet.timer = 0.6f;
                break;

            // ---------------- Tier 2 ----------------
            case B::Social:
                moveStay(pet);
                setRest(pet, "idle", true);
                pet.timer = 1.0e9f; // the social director ends it
                break;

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
                PickQuery q = makePick(pet, phys);
                q.excludeCurrent = true;
                const NavSurface *s = w.nav.pickPreferred(q, pet.rng);
                if (!s)
                {
                    fallbackToPatrol(w, self, pet, phys);
                    return;
                }
                const float x = s->x + randf(pet, 0.2f, 0.8f) * s->w;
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
                        if (const NavSurface *l = w.nav.ledgeAbove(w.session.caretPos, w.displaySizePx + 8.0f, 260.0f))
                        {
                            s = l;
                            x = PetNavigator::clampX(*l, w.session.caretPos.x + 120.0f, 16.0f);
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
                const NavSurface *bed = M.hasFavorite ? w.nav.find(M.favoriteSurface) : nullptr;
                if (!bed)
                    bed = w.nav.pickPreferred(makePick(pet, phys), pet.rng);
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
                PickQuery q = makePick(pet, phys);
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
                        PickQuery q = makePick(pet, phys);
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
                if (pet.purrTimer <= 0.0f)
                {
                    ripple(w, phys, 1.4f, 58.0f); // soft rhythmic purr
                    pet.purrTimer = 0.45f;
                }
                lookAt(pet, w.cursor.pos(), 0.6f);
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
                        moveJump(pet, {phys.x, phys.y - 26.0f});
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
                            moveJump(pet, {phys.x, phys.y - 40.0f});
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
                        moveJump(pet, {phys.x, phys.y - 60.0f}, true);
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
                    moveJump(pet, {phys.x, phys.y - 34.0f});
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
                    moveJump(pet, {phys.x, phys.y - 22.0f});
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
                            moveJump(pet, {phys.x, phys.y - 22.0f});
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
        B pickGoal(BrainWorld &w, PetComponent &pet)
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
            };

            B best = B::IdleQuirk;
            float bestScore = -1.0e9f;
            for (const C &c : cands)
            {
                float s = c.s + randf(pet, -0.08f, 0.08f);
                if (c.b == pet.behaviour)
                    s += kStickiness; // hysteresis
                if (s > bestScore)
                {
                    bestScore = s;
                    best = c.b;
                }
            }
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
            transition(w, self, pet, phys, pickGoal(w, pet));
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
                tryTransition(w, self, pet, phys, B::BuildCelebrate);
                break;
            case StimulusType::BuildParty:
                pet.partyStart = s.when;
                tryTransition(w, self, pet, phys, B::BuildParty);
                break;
            case StimulusType::BuildFailed:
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
                pet.animator.clearAllBoneOverrides();
            else
                pet.animator.aimHeadAt(head, pet.lastLookTarget, phys.yawDeg, pet.lookSmoothed);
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

    PickQuery makePick(const PetComponent &pet, const PetPhysicsState &phys)
    {
        PickQuery q;
        q.personality = &pet.personality;
        q.from = posOf(phys);
        q.hasCurrent = phys.onGround;
        q.current = surfaceOf(phys);
        q.jump = jumpAbility(pet.personality);
        return q;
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

    void moveJump(PetComponent &pet, glm::vec2 p, bool glide)
    {
        const auto serial = pet.move.serial + 1;
        pet.move = MoveIntent{};
        pet.move.mode = MoveMode::Jump;
        pet.move.point = p;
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
            pet.gesture = detectGesture(w.cursor, {body, w.displaySizePx * 0.42f, P.baseAwarenessPx}, w.now);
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
        updateDrives(M, P, di, dt);
        if (di.sleeping && phys.onGround)
            M.noteSleepOn(surfaceOf(phys), dt);

        // ---------------- Layer 3: arbitration ----------------
        // Tier 0: reflexes
        if (pet.gesture.gesture == CursorGesture::Shoo && phys.onGround)
            tryTransition(w, self, pet, phys, B::ShooedEvade);
        if (pet.behaviour != B::Perched && perchReady(pet.zone, P) && phys.onGround && M.avoidCursorTimer <= 0.0f &&
            canPerchFrom(pet))
            transition(w, self, pet, phys, B::Perched);

        // Tier 1: user gestures + IDE events
        if (petting && pet.behaviour != B::Petted && pet.behaviour != B::ShooedEvade)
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
                 reconsidersPeriodically(pet.behaviour))
        {
            const B b = pickGoal(w, pet);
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
        phys.yawDeg += (targetYaw - phys.yawDeg) * std::min(1.0f, dt * 8.0f);

        syncAnimation(pet, phys, lr, dt);
        updateHead(w, pet, phys, dt);
    }
} // namespace xell::pets::brain
