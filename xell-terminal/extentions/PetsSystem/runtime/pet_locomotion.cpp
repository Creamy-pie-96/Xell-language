#include "pet_locomotion.hpp"

#include <algorithm>
#include <cmath>

namespace xell::pets
{
    namespace
    {
        constexpr float kHardLandingVy = 320.0f; // only for unplanned falls; our own jumps never 'hurt'
        constexpr float kLandingRippleVy = 110.0f;
    } // namespace

    LocomotionResult stepLocomotion(LocomotionState &st, const MoveIntent &in, PetPhysicsState &phys,
                                    const PetPersonality &p, const JumpAbility &jump, LocomotionEnv &le, float dt)
    {
        LocomotionResult r;

        if (st.serial != in.serial)
        {
            st.serial = in.serial;
            st.route.clear();
            st.replanTimer = 0.0f;
            st.jumpIssued = false;
            st.sawAirborne = false;
            st.hasJumpFrom = false;
            st.failedJumps = 0;
            st.stuckTimer = 0.0f;
            st.lastX = phys.x;
        }
        st.stepTimer = std::max(0.0f, st.stepTimer - dt);
        st.landingCooldown = std::max(0.0f, st.landingCooldown - dt);
        st.jumpCooldown = std::max(0.0f, st.jumpCooldown - dt);
        st.replanTimer -= dt;

        const bool wasOnGround = phys.onGround;
        const float preVy = phys.vy;

        float tx = phys.x, ty = phys.y;
        bool walk = false;

        auto launch = [&](float x, float y) {
            if (st.jumpCooldown > 0.0f)
                return;
            st.hasJumpFrom = true;
            st.jumpFrom = static_cast<SurfaceId>(phys.currentSurfaceId);
            le.env.launchJumpToward(phys, x, y);
            const float force = std::clamp(-phys.vy / 85.0f, 3.5f, 7.5f) * le.impulseScale;
            le.impulses.push_back({phys.currentSurfaceId, phys.x, phys.y, force, 80.0f});
            st.jumpCooldown = 0.3f;
            st.ownJump = true;
            r.tookOff = true;
        };

        switch (in.mode)
        {
        case MoveMode::Stay:
            break;

        case MoveMode::Walk:
        {
            const NavSurface *cur = phys.onGround ? le.nav.find(static_cast<SurfaceId>(phys.currentSurfaceId)) : nullptr;
            tx = cur ? PetNavigator::clampX(*cur, in.point.x, 14.0f) : in.point.x;
            ty = cur ? cur->y : phys.y;
            if (std::abs(tx - phys.x) > in.arriveTol)
                walk = true;
            else if (phys.onGround)
                r.arrived = true;
            break;
        }

        case MoveMode::Jump:
            tx = in.point.x;
            ty = in.point.y;
            if (!st.jumpIssued)
            {
                if (phys.onGround)
                {
                    st.jumpCooldown = 0.0f;
                    launch(in.point.x, in.point.y);
                    st.jumpIssued = true;
                }
            }
            else if (!phys.onGround)
                st.sawAirborne = true;
            else if (st.sawAirborne)
                r.arrived = true;
            else
            {
                // launch produced no lift-off: don't wait forever
                st.stuckTimer += dt;
                if (st.stuckTimer > 0.5f)
                    r.arrived = true;
            }
            break;

        case MoveMode::GoTo:
        {
            if (!phys.onGround)
                break; // mid-flight: let physics carry us
            const NavSurface *dest = le.nav.find(in.surface);
            if (!dest)
            {
                r.failed = true;
                break;
            }
            const NavSurface *cur = le.nav.find(static_cast<SurfaceId>(phys.currentSurfaceId));
            const float destX = PetNavigator::clampX(*dest, in.point.x, 16.0f);
            if (!cur)
            {
                r.failed = true;
                break;
            }
            if (cur->id == dest->id)
            {
                tx = destX;
                ty = dest->y;
                if (std::abs(tx - phys.x) > in.arriveTol)
                    walk = true;
                else
                    r.arrived = true;
                break;
            }

            auto it = std::find(st.route.begin(), st.route.end(), cur->id);
            if (st.route.empty() || it == st.route.end() || st.route.back() != dest->id || st.replanTimer <= 0.0f)
            {
                if (!le.nav.planRoute(cur->id, dest->id, jump, st.route) || st.route.size() < 2)
                {
                    r.failed = true;
                    break;
                }
                st.replanTimer = 1.5f;
                it = st.route.begin();
            }
            if (it + 1 == st.route.end())
            {
                r.failed = true;
                break;
            }
            const NavSurface *next = le.nav.find(*(it + 1));
            if (!next)
            {
                r.failed = true;
                break;
            }
            const float landX = (next->id == dest->id) ? destX : PetNavigator::clampX(*next, phys.x, 20.0f);
            const float takeoffX = PetNavigator::clampX(*cur, landX, 14.0f);
            if (std::abs(phys.x - takeoffX) > 14.0f)
            {
                tx = takeoffX;
                ty = cur->y;
                walk = true;
            }
            else
            {
                tx = landX;
                ty = next->y;
                launch(landX, next->y);
            }
            break;
        }
        }

        // Never walk in place against an edge or obstacle.
        if (walk && phys.onGround)
        {
            if (std::abs(phys.x - st.lastX) < 0.4f)
                st.stuckTimer += dt;
            else
                st.stuckTimer = 0.0f;
            if (st.stuckTimer > 1.0f)
            {
                r.failed = true;
                walk = false;
            }
        }
        else if (in.mode != MoveMode::Jump)
            st.stuckTimer = 0.0f;
        st.lastX = phys.x;

        le.env.step(phys, dt, tx, ty, walk && phys.onGround, walk && in.run, false, p.walkSpeed, p.runSpeed);

        if (!phys.onGround && p.canGlide && in.glide && phys.vy > p.glideMaxFallSpeed)
            phys.vy = p.glideMaxFallSpeed;

        // Landing: ripple scaled by impact; count jumps that went nowhere.
        if (!wasOnGround && phys.onGround)
        {
            r.landed = true;
            r.landingSpeed = preVy;
            if (preVy > kLandingRippleVy && st.landingCooldown <= 0.0f)
            {
                const float force = std::clamp(preVy / 38.0f, 3.0f, 16.0f) * le.impulseScale;
                le.impulses.push_back({phys.currentSurfaceId, phys.x, phys.y, force, 92.0f});
                st.landingCooldown = 0.18f;
                r.hardLanding = !st.ownJump && preVy > kHardLandingVy && !(p.canGlide && in.glide);
            }
            st.ownJump = false;
            if (in.mode == MoveMode::GoTo && st.hasJumpFrom &&
                static_cast<SurfaceId>(phys.currentSurfaceId) == st.jumpFrom)
            {
                if (++st.failedJumps >= 3)
                    r.failed = true;
            }
            st.hasJumpFrom = false;
        }
        else if (walk && phys.onGround && std::abs(phys.vx) > 20.0f && st.stepTimer <= 0.0f)
        {
            const float f = (in.run ? 3.8f : 1.8f) * le.impulseScale;
            le.impulses.push_back({phys.currentSurfaceId, phys.x, phys.y, f, in.run ? 82.0f : 68.0f});
            st.stepTimer = in.run ? 0.18f : 0.30f;
        }

        r.walking = walk && phys.onGround;
        r.running = r.walking && in.run;
        r.airborne = !phys.onGround;
        return r;
    }
} // namespace xell::pets
