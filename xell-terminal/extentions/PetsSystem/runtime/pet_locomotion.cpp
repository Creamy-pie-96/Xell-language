#include "pet_locomotion.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace xell::pets
{
    namespace
    {
        constexpr float kHardLandingVy = 320.0f; // only for unplanned falls; our own jumps never 'hurt'
        constexpr float kLandingRippleVy = 110.0f;

        // How good each way past an obstacle turned out (0..1), fed back into the pet's memory.
        constexpr float kRewardHopOk = 0.85f, kRewardHopMiss = 0.1f;
        constexpr float kRewardDetourOk = 0.75f;
    } // namespace

    HopSpec hopSpecFor(const PetPersonality &p)
    {
        HopSpec s;
        s.arcPx = p.hopArcPx;
        s.minArcPx = p.hopMinArcPx;
        s.maxVx = p.hopMaxVx;
        s.dropArcPx = p.hopDropArcPx;
        return s;
    }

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
            if (st.block == BlockAction::Wait)
                st.block = BlockAction::None; // a hop/detour in flight still gets scored on landing
            st.waitFailed = false;
            st.landedOnDest = false;
        }
        st.stepTimer = std::max(0.0f, st.stepTimer - dt);
        st.landingCooldown = std::max(0.0f, st.landingCooldown - dt);
        st.jumpCooldown = std::max(0.0f, st.jumpCooldown - dt);
        st.replanTimer -= dt;

        const bool wasOnGround = phys.onGround;
        const float preVy = phys.vy;
        const HopSpec spec = hopSpecFor(p);

        float tx = phys.x;
        bool walk = false;
        bool finalSegment = false; // the walk ends where the intent ends (not at a take-off point)
        float walkSpeed = p.walkSpeed;
        const NavSurface *curSurf = phys.onGround ? le.nav.find(static_cast<SurfaceId>(phys.currentSurfaceId)) : nullptr;

        // landOn: the only surface allowed to catch this hop. arcPx: in-place height, or the
        // travel arc above the higher end.
        auto launch = [&](float x, float y, std::uint64_t landOn, float arcPx) -> bool {
            if (st.jumpCooldown > 0.0f)
                return false;
            const SurfaceId from = static_cast<SurfaceId>(phys.currentSurfaceId);
            const std::uint64_t fromId = phys.currentSurfaceId;
            const float fromX = phys.x, fromY = phys.y;
            HopSpec hs = spec;
            hs.arcPx = arcPx;
            // Land where no other pet stands.
            if (const auto *ts = le.env.getSurfaceById(landOn))
                x = le.env.freeLandingX(*ts, x, le.body, p.personalSpacePx, le.self, le.ignore);
            if (!le.env.launchHop(phys, le.env.clampToBounds(x, le.body), y, landOn, hs))
                return false;
            st.hasJumpFrom = true;
            st.jumpFrom = from;
            const float force = std::clamp(-phys.vy / 85.0f, 3.5f, 7.5f) * le.impulseScale;
            le.impulses.push_back({fromId, fromX, fromY, force, 80.0f});
            st.jumpCooldown = 0.3f;
            st.ownJump = true;
            r.tookOff = true;
            return true;
        };

        switch (in.mode)
        {
        case MoveMode::Stay:
            // Not on top of another pet: step out of its personal space.
            if (le.allowSeparation && phys.onGround && curSurf)
            {
                const float push = le.env.separationDir(phys, le.body, p.personalSpacePx, le.self, le.ignore);
                if (std::abs(push) > 2.0f) // dead band: a pixel or two of crowding isn't worth a step
                {
                    const float to = PetNavigator::clampX(*curSurf, phys.x + push, 14.0f);
                    if (std::abs(to - phys.x) > 2.0f)
                    {
                        tx = to;
                        walk = true;
                        walkSpeed = p.separationSpeed;
                    }
                }
            }
            break;

        case MoveMode::Walk:
        {
            tx = curSurf ? PetNavigator::clampX(*curSurf, in.point.x, 14.0f) : in.point.x;
            finalSegment = true;
            if (std::abs(tx - phys.x) > in.arriveTol)
                walk = true;
            else if (phys.onGround)
                r.arrived = true;
            break;
        }

        case MoveMode::Hop:
            if (!st.jumpIssued)
            {
                if (phys.onGround)
                {
                    st.jumpCooldown = 0.0f;
                    bool ok = false;
                    if (in.hopToSurface)
                    {
                        if (const NavSurface *t = le.nav.find(in.surface))
                            ok = launch(PetNavigator::clampX(*t, in.point.x, 16.0f), t->y, t->id, p.hopArcPx);
                    }
                    else
                    {
                        // In place: lands back on the surface it took off from (never on the line above).
                        const float lx = curSurf ? PetNavigator::clampX(*curSurf, in.point.x, 14.0f) : in.point.x;
                        ok = launch(lx, phys.y, phys.currentSurfaceId, in.hopHeight);
                    }
                    st.jumpIssued = true;
                    if (!ok)
                        r.arrived = true; // no room for it here: the behaviour carries on without the hop
                }
            }
            else if (!phys.onGround)
                st.sawAirborne = true;
            else if (st.sawAirborne)
                r.arrived = true;
            else
            {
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
            if (!dest || !curSurf)
            {
                r.failed = true;
                break;
            }
            const NavSurface *cur = curSurf;
            const float destX = PetNavigator::clampX(*dest, in.point.x, 16.0f);
            if (cur->id == dest->id)
            {
                tx = destX;
                finalSegment = true;
                // Just hopped onto it: wherever we landed is good enough (no turning back for a step).
                const float tol = in.arriveTol + (st.landedOnDest ? p.hopDriftPx + le.body.halfWidth() : 0.0f);
                st.landedOnDest = false;
                if (std::abs(tx - phys.x) > tol)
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
            const float landBase = (next->id == dest->id) ? destX : PetNavigator::clampX(*next, phys.x, 20.0f);
            const float takeoffX = PetNavigator::clampX(*cur, landBase, 14.0f);
            if (std::abs(phys.x - takeoffX) > 14.0f)
            {
                tx = takeoffX;
                walk = true;
            }
            else if (st.block == BlockAction::None)
            {
                float landX = landBase;
                // Hopping down onto something right below: drift sideways (toward where we're
                // headed) so it reads as a hop, not a bounce. Intermediate lines are dropped through.
                // The drift keeps the way it already faces; only if there's no room that way does it turn.
                if (next->y > cur->y + 4.0f && std::abs(landX - phys.x) < p.hopDriftPx)
                {
                    const float side = phys.facingRight ? 1.0f : -1.0f;
                    landX = PetNavigator::clampX(*next, phys.x + side * p.hopDriftPx, 20.0f);
                    if (std::abs(landX - phys.x) < p.hopDriftPx * 0.5f)
                        landX = PetNavigator::clampX(*next, phys.x - side * p.hopDriftPx, 20.0f);
                }
                if (!launch(landX, next->y, next->id, p.hopArcPx) && st.jumpCooldown <= 0.0f)
                    r.failed = true;
            }
            break;
        }
        }

        // ---------------- something in the way (caret, another pet) ----------------
        // Nothing hops on its own any more: the pet decides to wait, hop over or detour,
        // and learns which works for it.
        if ((in.mode == MoveMode::Walk || in.mode == MoveMode::GoTo) && le.memory && le.rng)
        {
            PetMemory &M = *le.memory;
            M.seedObstacleAffinity(p);

            if (st.block == BlockAction::Wait)
            {
                const float dir = st.blockDir;
                const ObstacleHit h = le.env.obstacleAhead(phys, dir, le.body, p.personalSpacePx, le.self, le.ignore);
                st.blockTimer += dt;
                if (!h.hit || (tx - phys.x) * dir <= 0.0f)
                {
                    const float patience = std::max(0.1f, p.obstaclePatienceSec);
                    M.learnObstacle(0, 1.0f - 0.5f * std::min(1.0f, st.blockTimer / patience), p.obstacleLearnRate);
                    st.block = BlockAction::None;
                }
                else if (st.blockTimer > p.obstaclePatienceSec)
                {
                    M.learnObstacle(0, 0.0f, p.obstacleLearnRate);
                    st.block = BlockAction::None;
                    st.waitFailed = true; // next choice: hop or detour
                }
                else
                {
                    walk = false;
                    r.waiting = true;
                }
            }

            if (walk && phys.onGround && st.block == BlockAction::None)
            {
                const float dir = tx > phys.x ? 1.0f : -1.0f;
                const ObstacleHit h = le.env.obstacleAhead(phys, dir, le.body, p.personalSpacePx, le.self, le.ignore);
                const float leadOff = dir > 0.0f ? le.body.right : le.body.left;  // feet -> leading edge
                const float trailOff = dir > 0.0f ? le.body.left : le.body.right; // feet -> trailing edge
                if (h.hit)
                {
                    const float zoneEnd = h.farX + dir * p.personalSpacePx;
                    if ((tx - zoneEnd) * dir <= 0.0f)
                    {
                        // The goal is next to the obstacle, not past it: stop at a polite distance.
                        const float stopX = h.nearX - leadOff - dir * p.personalSpacePx * 0.5f;
                        if ((stopX - phys.x) * dir <= 2.0f)
                        {
                            walk = false;
                            if (finalSegment)
                                r.arrived = true;
                        }
                        else
                            tx = stopX;
                    }
                    else
                    {
                        // Options it can actually do from here.
                        std::array<bool, 3> ok{!st.waitFailed, false, false};
                        const float overX = h.farX - trailOff + dir * p.personalSpacePx * 0.5f;
                        if (curSurf && overX > curSurf->x + 8.0f && overX < curSurf->right() - 8.0f &&
                            le.env.clampToBounds(overX, le.body) == overX &&
                            le.env.maxArc(phys.y, phys.y, spec.clearancePx) >= p.hopMinArcPx)
                            ok[1] = true;
                        const NavSurface *detour = nullptr;
                        if (in.mode == MoveMode::GoTo && curSurf)
                        {
                            const NeighborDir dirs[2] = {dir > 0.0f ? NeighborDir::DownRight : NeighborDir::DownLeft,
                                                         dir > 0.0f ? NeighborDir::UpRight : NeighborDir::UpLeft};
                            for (NeighborDir d : dirs)
                            {
                                const int ni = le.nav.neighborIndex(*curSurf, d);
                                if (ni < 0)
                                    continue;
                                const NavSurface &n = le.nav.surfaces()[static_cast<std::size_t>(ni)];
                                if (n.id != curSurf->id && le.nav.reachable(*curSurf, n, jump))
                                {
                                    detour = &n;
                                    break;
                                }
                            }
                            ok[2] = detour != nullptr;
                        }

                        // Boltzmann choice over learned affinities (same temperature as surface picking).
                        const float T = std::max(0.05f, p.temperature);
                        float umax = -1.0e9f;
                        for (std::size_t k = 0; k < 3; ++k)
                            if (ok[k])
                                umax = std::max(umax, M.obstacleAffinity[k]);
                        std::array<float, 3> wts{0.0f, 0.0f, 0.0f};
                        float total = 0.0f;
                        for (std::size_t k = 0; k < 3; ++k)
                            if (ok[k])
                                total += (wts[k] = std::exp((M.obstacleAffinity[k] - umax) / T));

                        BlockAction choice = BlockAction::None;
                        if (total > 0.0f)
                        {
                            float roll = std::uniform_real_distribution<float>(0.0f, total)(*le.rng);
                            for (std::size_t k = 0; k < 3; ++k)
                            {
                                if (!ok[k])
                                    continue;
                                choice = static_cast<BlockAction>(k);
                                roll -= wts[k];
                                if (roll <= 0.0f)
                                    break;
                            }
                        }

                        st.blockDir = dir;
                        st.blockFarX = h.farX;
                        st.blockTimer = 0.0f;
                        switch (choice)
                        {
                        case BlockAction::Wait:
                            st.block = BlockAction::Wait;
                            walk = false;
                            r.waiting = true;
                            break;
                        case BlockAction::HopOver:
                            walk = false;
                            st.jumpCooldown = 0.0f;
                            if (launch(overX, phys.y, phys.currentSurfaceId, p.hopArcPx))
                                st.block = BlockAction::HopOver;
                            else
                                M.learnObstacle(1, 0.0f, p.obstacleLearnRate);
                            break;
                        case BlockAction::Detour:
                            walk = false;
                            st.jumpCooldown = 0.0f;
                            if (launch(PetNavigator::clampX(*detour, phys.x + dir * 2.0f * le.body.halfWidth(), 16.0f),
                                       detour->y, detour->id, p.hopArcPx))
                            {
                                st.block = BlockAction::Detour;
                                st.blockTarget = detour->id;
                                st.route.clear(); // replan from wherever we land
                            }
                            else
                                M.learnObstacle(2, 0.0f, p.obstacleLearnRate);
                            break;
                        case BlockAction::None:
                            walk = false;
                            r.failed = true; // waited, and there's no way past: let the brain pick something else
                            break;
                        }
                    }
                }
            }
        }

        // Never walk in place against an edge.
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
        else if (in.mode != MoveMode::Hop)
            st.stuckTimer = 0.0f;
        st.lastX = phys.x;

        StepInput si;
        si.targetX = tx;
        si.move = walk && phys.onGround;
        si.run = walk && in.run && in.mode != MoveMode::Stay;
        si.walkSpeed = walkSpeed;
        si.runSpeed = p.runSpeed;
        si.body = le.body;
        le.env.step(phys, dt, si);

        if (!phys.onGround && p.canGlide && in.glide && phys.vy > p.glideMaxFallSpeed)
            phys.vy = p.glideMaxFallSpeed;

        // Landing: ripple scaled by impact; count jumps that went nowhere; score obstacle hops.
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
            st.landedOnDest = st.ownJump && in.mode == MoveMode::GoTo &&
                              static_cast<SurfaceId>(phys.currentSurfaceId) == in.surface;
            st.ownJump = false;

            if (le.memory && st.block == BlockAction::HopOver)
            {
                const bool past = (phys.x - st.blockFarX) * st.blockDir > 0.0f;
                le.memory->learnObstacle(1, past ? kRewardHopOk : kRewardHopMiss, p.obstacleLearnRate);
                st.block = BlockAction::None;
            }
            else if (le.memory && st.block == BlockAction::Detour)
            {
                const bool made = static_cast<SurfaceId>(phys.currentSurfaceId) == st.blockTarget;
                le.memory->learnObstacle(2, made ? kRewardDetourOk : 0.0f, p.obstacleLearnRate);
                st.block = BlockAction::None;
            }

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
        r.running = r.walking && in.run && in.mode != MoveMode::Stay;
        r.airborne = !phys.onGround;
        return r;
    }
} // namespace xell::pets
