#include "pet_controller.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace xell::pets
{
    namespace
    {
        const char *speciesFilename(PetSpecies s)
        {
            switch (s)
            {
            case PetSpecies::Cat: return "animal_cat.glb";
            case PetSpecies::Fox: return "animal_fox.glb";
            case PetSpecies::Owl: return "animal_owl.glb";
            }
            return "animal_cat.glb";
        }

        PetPersonality defaultPersonality(PetSpecies s)
        {
            PetPersonality p;
            switch (s)
            {
            case PetSpecies::Cat:
                p.curiosityBase = 1.25f;
                p.sociability = 0.60f;
                p.playfulness = 0.65f;
                p.patrolTendency = 0.55f;
                p.laziness = 0.45f;
                p.pounceCooldown = 5.5f;
                break;
            case PetSpecies::Fox:
                p.curiosityBase = 1.40f;
                p.sociability = 0.80f;
                p.playfulness = 0.80f;
                p.patrolTendency = 0.40f;
                p.laziness = 0.25f;
                p.pounceCooldown = 4.2f;
                p.walkSpeed = 130.0f;
                p.runSpeed = 260.0f;
                break;
            case PetSpecies::Owl:
                p.curiosityBase = 0.95f;
                p.sociability = 0.50f;
                p.playfulness = 0.45f;
                p.patrolTendency = 0.70f;
                p.laziness = 0.55f;
                p.pounceCooldown = 7.0f;
                p.walkSpeed = 95.0f;
                p.runSpeed = 210.0f;
                break;
            }
            return p;
        }
    } // namespace

    PetController::~PetController()
    {
        shutdown();
    }

    std::filesystem::path PetController::resolveModelPath(PetSpecies species) const
    {
        const char *fname = speciesFilename(species);
        const char *base = SDL_GetBasePath();
        std::vector<std::filesystem::path> candidates;
        if (base)
            candidates.push_back(std::filesystem::path(base) / "assets/pets" / fname);
        candidates.push_back(std::filesystem::path("assets/pets") / fname);
        candidates.push_back(std::filesystem::path("extentions/PetsSystem/assets/free-low-poly-animals-cc0/GLB") / fname);
        candidates.push_back(std::filesystem::path("../extentions/PetsSystem/assets/free-low-poly-animals-cc0/GLB") / fname);

        for (const auto &p : candidates)
        {
            std::error_code ec;
            if (std::filesystem::exists(p, ec))
                return p;
        }
        return {};
    }

    const PetModel *PetController::getOrLoadModel(PetSpecies species)
    {
        auto it = modelCache_.find(species);
        if (it != modelCache_.end())
            return &it->second;

        std::filesystem::path glbPath = resolveModelPath(species);
        if (glbPath.empty())
        {
            std::cerr << "[PetController] Could not locate " << speciesFilename(species) << "\n";
            return nullptr;
        }

        try
        {
            SDL_Window *prevWin = SDL_GL_GetCurrentWindow();
            SDL_GLContext prevCtx = SDL_GL_GetCurrentContext();
            petRenderer_.makeCurrent();

            PetModel loaded = LoadPetModel(glbPath);

            if (prevWin && prevCtx)
                SDL_GL_MakeCurrent(prevWin, prevCtx);

            auto [insIt, ok] = modelCache_.emplace(species, std::move(loaded));
            return &insIt->second;
        }
        catch (const std::exception &e)
        {
            std::cerr << "[PetController] Failed to load " << speciesFilename(species) << ": " << e.what() << "\n";
            return nullptr;
        }
    }

    bool PetController::init(SDL_Window * /*window*/, SDL_Renderer *renderer)
    {
        sdlRenderer_ = renderer;
        if (!petRenderer_.init(128))
            return false;

        initialized_ = true;
        rebuildActivePets();
        return true;
    }

    void PetController::shutdown()
    {
        auto view = registry_.view<PetComponent>();
        for (auto entity : view)
            petRenderer_.destroyTarget(view.get<PetComponent>(entity).renderTarget);
        registry_.clear();

        if (!modelCache_.empty())
        {
            petRenderer_.makeCurrent();
            modelCache_.clear();
        }
        petRenderer_.shutdown();
        initialized_ = false;
    }

    void PetController::spawnPet(PetSpecies species, float startX, float startY)
    {
        const PetModel *model = getOrLoadModel(species);
        if (!model)
            return;

        entt::entity e = registry_.create();
        auto &phys = registry_.emplace<PetPhysicsState>(e);
        phys.x = startX;
        phys.y = startY;
        phys.yawDeg = 0.0f;

        auto &pet = registry_.emplace<PetComponent>(e);
        pet.species = species;
        pet.personality = defaultPersonality(species);
        pet.personality.baseAwarenessPx = awarenessRadiusPx_;
        pet.animator.bindModel(model);
        pet.renderTarget = petRenderer_.createTarget(sdlRenderer_);

        // Prime double-buffered PBO immediately
        petRenderer_.renderFrame(pet.renderTarget, *model, pet.animator.jointMatrices(), pet.animator.nodeWorldTransforms(), phys.yawDeg);
        petRenderer_.renderFrame(pet.renderTarget, *model, pet.animator.jointMatrices(), pet.animator.nodeWorldTransforms(), phys.yawDeg);
    }

    void PetController::rebuildActivePets()
    {
        if (!initialized_)
            return;

        auto view = registry_.view<PetComponent>();
        for (auto entity : view)
            petRenderer_.destroyTarget(view.get<PetComponent>(entity).renderTarget);
        registry_.clear();

        if (!enabled_)
            return;

        float xOff = 220.0f;
        if (wantCat_)
        {
            spawnPet(PetSpecies::Cat, xOff, 220.0f);
            xOff += 140.0f;
        }
        if (wantFox_)
        {
            spawnPet(PetSpecies::Fox, xOff, 220.0f);
            xOff += 140.0f;
        }
        if (wantOwl_)
        {
            spawnPet(PetSpecies::Owl, xOff, 220.0f);
        }
    }

    void PetController::syncSpeciesSelection(bool enabled, bool cat, bool fox, bool owl)
    {
        if (enabled_ == enabled && wantCat_ == cat && wantFox_ == fox && wantOwl_ == owl)
            return;
        enabled_ = enabled;
        wantCat_ = cat;
        wantFox_ = fox;
        wantOwl_ = owl;
        rebuildActivePets();
    }

    void PetController::onConfigChanged(const char *key, bool value)
    {
        if (!key)
            return;
        if (std::strcmp(key, "petEnabled") == 0)
            syncSpeciesSelection(value, wantCat_, wantFox_, wantOwl_);
        else if (std::strcmp(key, "petCat") == 0)
            syncSpeciesSelection(enabled_, value, wantFox_, wantOwl_);
        else if (std::strcmp(key, "petFox") == 0)
            syncSpeciesSelection(enabled_, wantCat_, value, wantOwl_);
        else if (std::strcmp(key, "petOwl") == 0)
            syncSpeciesSelection(enabled_, wantCat_, wantFox_, value);
    }

    void PetController::onConfigChanged(const char *key, float value)
    {
        if (!key)
            return;
        if (std::strcmp(key, "petAwarenessRadiusPx") == 0)
        {
            awarenessRadiusPx_ = std::clamp(value, 30.0f, 800.0f);
            auto view = registry_.view<PetComponent>();
            for (auto entity : view)
                view.get<PetComponent>(entity).personality.baseAwarenessPx = awarenessRadiusPx_;
        }
    }

    void PetController::onLayoutChanged(const xterm::SurfaceRect *rects, std::size_t count)
    {
        environment_.setSurfaces(rects, count, static_cast<float>(viewportW_), static_cast<float>(viewportH_));
        auto view = registry_.view<PetPhysicsState>();
        for (auto entity : view)
            environment_.syncWithMovedSurfaces(view.get<PetPhysicsState>(entity));
    }

    void PetController::onEvent(const xterm::IdeExtensionEvent &event)
    {
        if (!isActive())
            return;

        if (event.type == xterm::IdeExtensionEvent::Type::CursorMoved)
        {
            glm::vec2 newPos{event.x, event.y};
            float dist = glm::length(newPos - worldCtx_.cursorPos);
            worldCtx_.cursorSpeed = dist * 24.0f;
            worldCtx_.cursorPos = newPos;
            worldCtx_.cursorActivityFactor = std::clamp(worldCtx_.cursorActivityFactor + 0.35f, 0.5f, 1.8f);
            worldCtx_.cursorActive = true;
        }

        auto view = registry_.view<PetComponent, PetPhysicsState>();
        for (auto entity : view)
        {
            auto &pet = view.get<PetComponent>(entity);
            const auto &phys = view.get<PetPhysicsState>(entity);
            switch (event.type)
            {
            case xterm::IdeExtensionEvent::Type::CursorMoved:
                pet.idleSinceInput = 0.0f;
                if (pet.mood == PetMood::Sleep)
                {
                    pet.mood = PetMood::Idle;
                    pet.moodTimer = 0.5f;
                }
                break;
            case xterm::IdeExtensionEvent::Type::FileSaved:
                pet.idleSinceInput = 0.0f;
                pet.mood = PetMood::Eat;
                pet.moodTimer = 1.6f;
                pet.animator.play("eat", false);
                if (phys.onGround)
                    pendingImpulses_.push_back({phys.currentSurfaceId, phys.x, phys.y, 2.5f, 64.0f});
                break;
            case xterm::IdeExtensionEvent::Type::BuildStarted:
                pet.idleSinceInput = 0.0f;
                pet.mood = PetMood::Sit;
                pet.moodTimer = 3.0f;
                pet.animator.play("sit", true);
                break;
            case xterm::IdeExtensionEvent::Type::BuildCompleted:
                pet.idleSinceInput = 0.0f;
                if (event.ok)
                {
                    pet.mood = PetMood::Celebrate;
                    pet.moodTimer = 1.8f;
                    pet.wantJump = true;
                    pet.animator.play("jump", false);
                    if (phys.onGround)
                        pendingImpulses_.push_back({phys.currentSurfaceId, phys.x, phys.y, 5.0f, 80.0f});
                }
                else
                {
                    pet.mood = PetMood::Hit;
                    pet.moodTimer = 1.2f;
                    pet.animator.play("hit", false);
                }
                break;
            case xterm::IdeExtensionEvent::Type::DiagnosticRaised:
                pet.idleSinceInput = 0.0f;
                pet.targetX = event.x;
                pet.targetY = event.y;
                pet.mood = PetMood::Alert;
                pet.moodTimer = 1.5f;
                pet.animator.play("attack", false);
                if (phys.onGround)
                    pendingImpulses_.push_back({phys.currentSurfaceId, phys.x, phys.y, 4.0f, 72.0f});
                break;
            case xterm::IdeExtensionEvent::Type::BreakpointHit:
                pet.idleSinceInput = 0.0f;
                pet.mood = PetMood::Alert;
                pet.moodTimer = 1.6f;
                pet.animator.play("call", false);
                break;
            case xterm::IdeExtensionEvent::Type::LayoutChanged:
                break;
            }
        }
    }

    CuriositySignal PetController::evaluateCuriosity(const PetWorldContext &ctx, const PetPersonality &p) const
    {
        if (ctx.cursorActive && ctx.cursorActivityFactor > 0.1f)
            return CuriositySignal{true, ctx.cursorPos, p.curiosityBase * ctx.cursorActivityFactor};
        return CuriositySignal{false, glm::vec2(0.0f), 0.0f};
    }

    void PetController::chooseNextBehaviour(PetComponent &pet, PetPhysicsState &phys)
    {
        const PetPersonality &p = pet.personality;
        if (pet.idleSinceInput > 22.0f && pet.energy < p.laziness * 0.6f)
        {
            pet.mood = PetMood::Sleep;
            pet.moodTimer = 6.0f;
            pet.animator.play("sleep", true);
            return;
        }

        float roll = static_cast<float>(std::rand() % 100) / 100.0f;
        if (roll < 0.45f)
        {
            float subRoll = static_cast<float>(std::rand() % 100) / 100.0f;
            if (subRoll < p.patrolTendency)
            {
                // Circle / pace back-and-forth on current surface
                if (const auto *cur = environment_.getSurfaceById(phys.currentSurfaceId))
                {
                    float margin = std::min(20.0f, cur->w * 0.2f);
                    pet.patrolDirRight = !pet.patrolDirRight;
                    pet.targetX = pet.patrolDirRight ? (cur->x + cur->w - margin) : (cur->x + margin);
                    pet.targetY = cur->y;
                    pet.mood = PetMood::Wander;
                    pet.moodTimer = 2.5f + static_cast<float>(std::rand() % 3);
                    return;
                }
            }
            // Jump to one of the 4 nearest neighbor surfaces
            if (const auto *neigh = environment_.pickRandomNeighbor(phys))
            {
                float margin = std::min(20.0f, neigh->w * 0.2f);
                float span = std::max(1.0f, neigh->w - 2.0f * margin);
                pet.targetX = neigh->x + margin + static_cast<float>(std::rand() % static_cast<int>(span));
                pet.targetY = neigh->y;
                pet.mood = PetMood::Wander;
                pet.moodTimer = 3.0f + static_cast<float>(std::rand() % 3);
                if (pet.targetY < phys.y - 28.0f)
                    pet.wantJump = true;
                return;
            }
        }

        if (roll < 0.60f)
        {
            pet.mood = PetMood::Sit;
            pet.moodTimer = 3.2f;
            pet.animator.play("sit", true);
        }
        else if (roll < 0.74f)
        {
            pet.mood = PetMood::IdleAlt;
            pet.moodTimer = 2.5f;
            pet.animator.play("idle_alt", true);
        }
        else if (roll < 0.84f)
        {
            pet.mood = PetMood::Idle;
            pet.moodTimer = 2.5f;
            pet.animator.play("idle", true);
        }
        else if (roll < 0.90f)
        {
            pet.mood = PetMood::Eat;
            pet.moodTimer = 1.8f;
            pet.animator.play("eat", false);
        }
        else if (roll < 0.95f)
        {
            pet.mood = PetMood::Alert;
            pet.moodTimer = 1.4f;
            pet.animator.play("call", false);
        }
        else if (roll < 0.98f)
        {
            pet.mood = PetMood::SocialPlay;
            pet.moodTimer = 1.2f;
            pet.animator.play("attack", false);
        }
        else
        {
            pet.mood = PetMood::PlayDead;
            pet.moodTimer = 2.4f;
            pet.animator.play("death", false);
        }
    }

    void PetController::updatePetBrain(entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt)
    {
        const PetPersonality &p = pet.personality;
        pet.idleSinceInput += dt;
        pet.moodTimer -= dt;
        pet.pounceTimer = std::max(0.0f, pet.pounceTimer - dt);
        pet.socialCooldown = std::max(0.0f, pet.socialCooldown - dt);
        pet.impulseCooldown = std::max(0.0f, pet.impulseCooldown - dt);
        pet.stepImpulseTimer = std::max(0.0f, pet.stepImpulseTimer - dt);

        const bool isMovingMood = (pet.mood == PetMood::Wander || pet.mood == PetMood::FollowCursor || pet.mood == PetMood::SocialApproach);
        pet.energy = std::clamp(pet.energy + (isMovingMood ? -0.025f : 0.045f) * dt, 0.0f, 1.0f);
        pet.socialDrive = std::clamp(pet.socialDrive + 0.03f * dt, 0.0f, 1.0f);

        // 1. Perch on cursor state
        if (pet.mood == PetMood::PerchOnCursor)
        {
            float dCursor = glm::length(glm::vec2(phys.x, phys.y) - worldCtx_.cursorPos);
            if (worldCtx_.cursorSpeed > p.perchBreakSpeed || dCursor > p.perchBreakDist)
            {
                pet.mood = PetMood::Idle;
                pet.moodTimer = 1.0f;
                phys.onGround = false; // falls naturally to nearest surface below
            }
            else
            {
                phys.x = worldCtx_.cursorPos.x;
                phys.y = worldCtx_.cursorPos.y;
                phys.vx = 0.0f;
                phys.vy = 0.0f;
                pet.animator.aimHeadAt({phys.x, phys.y - 44.0f}, worldCtx_.cursorPos, phys.yawDeg, 0.9f);
                pet.animator.play("sit", true);
                return;
            }
        }

        // 2. Curiosity tracking -> walk/run closer -> pounce when within pounceTriggerPx
        CuriositySignal sig = evaluateCuriosity(worldCtx_, p);
        float awarenessPx = p.baseAwarenessPx * std::max(0.5f, sig.factor);
        float dCur = glm::length(glm::vec2(phys.x, phys.y) - sig.pos);

        if (sig.active && dCur < awarenessPx)
        {
            pet.animator.aimHeadAt({phys.x, phys.y - 44.0f}, sig.pos, phys.yawDeg, 0.95f);

            if (pet.mood == PetMood::PounceCursor && dCur < 26.0f)
            {
                pet.mood = PetMood::PerchOnCursor;
                pet.animator.play("sit", true);
                return;
            }

            if ((dCur <= p.pounceTriggerPx || (std::abs(sig.pos.x - phys.x) < 96.0f && sig.pos.y < phys.y - 24.0f)) &&
                pet.pounceTimer <= 0.0f && sig.factor >= 0.75f && phys.onGround)
            {
                pet.mood = PetMood::PounceCursor;
                pet.moodTimer = 0.9f;
                pet.pounceTimer = p.pounceCooldown;
                pet.targetX = sig.pos.x;
                pet.targetY = sig.pos.y;
                pet.wantJump = true;
            }
            else if (dCur > p.pounceTriggerPx * 0.7f && pet.mood != PetMood::PounceCursor && pet.mood != PetMood::Eat && pet.mood != PetMood::Celebrate)
            {
                pet.mood = PetMood::FollowCursor;
                pet.moodTimer = 1.5f;
                pet.targetX = sig.pos.x;
                pet.targetY = sig.pos.y;
            }
        }
        else
        {
            pet.animator.clearAllBoneOverrides();
        }

        // 3. Inter-pet social interaction
        if (pet.socialCooldown <= 0.0f && pet.mood != PetMood::FollowCursor && pet.mood != PetMood::PounceCursor)
        {
            entt::entity bestPartner = entt::null;
            float bestDist = awarenessPx;
            auto view = registry_.view<PetComponent, PetPhysicsState>();
            for (auto other : view)
            {
                if (other == self)
                    continue;
                const auto &oPhys = view.get<PetPhysicsState>(other);
                float d = glm::length(glm::vec2(phys.x - oPhys.x, phys.y - oPhys.y));
                if (d < bestDist)
                {
                    bestDist = d;
                    bestPartner = other;
                }
            }

            if (bestPartner != entt::null && pet.socialDrive > (1.0f - p.sociability))
            {
                const auto &oPhys = view.get<PetPhysicsState>(bestPartner);
                if (bestDist > 48.0f)
                {
                    pet.mood = PetMood::SocialApproach;
                    pet.moodTimer = 2.0f;
                    pet.targetX = oPhys.x;
                    pet.targetY = oPhys.y;
                    pet.socialPartner = bestPartner;
                }
                else
                {
                    pet.mood = PetMood::SocialPlay;
                    pet.moodTimer = 1.8f;
                    pet.socialCooldown = 8.0f;
                    pet.socialDrive = 0.1f;
                    pet.animator.play(p.playfulness > 0.55f ? "attack" : "call", false);
                    auto &oPet = view.get<PetComponent>(bestPartner);
                    if (oPet.socialCooldown <= 0.0f)
                    {
                        oPet.mood = PetMood::SocialPlay;
                        oPet.moodTimer = 1.6f;
                        oPet.socialCooldown = 8.0f;
                        oPet.animator.play("call", false);
                    }
                }
            }
        }

        // 4. Step 2.5D physics
        bool wantMove = (pet.mood == PetMood::Wander || pet.mood == PetMood::FollowCursor ||
                         pet.mood == PetMood::PounceCursor || pet.mood == PetMood::SocialApproach);
        float dx = std::abs(pet.targetX - phys.x);
        bool wantRun = wantMove && (dx > awarenessPx * 0.65f || pet.mood == PetMood::PounceCursor);

        // Edge-awareness: never walk in place at a platform or window edge
        if (wantMove && phys.onGround && pet.mood != PetMood::PounceCursor)
        {
            const bool movingRight = (pet.targetX > phys.x);
            const auto *cur = environment_.getSurfaceById(phys.currentSurfaceId);
            const float minEdge = cur ? (cur->x + 12.0f) : 28.0f;
            const float maxEdge = cur ? std::max(minEdge, cur->x + cur->w - 12.0f) : (environment_.viewportWidth() - 28.0f);
            const bool atRightEdge = movingRight && (phys.x >= maxEdge - 2.0f) && (pet.targetX > maxEdge);
            const bool atLeftEdge = !movingRight && (phys.x <= minEdge + 2.0f) && (pet.targetX < minEdge);

            if (atRightEdge || atLeftEdge)
            {
                if (pet.mood == PetMood::Wander)
                {
                    pet.patrolDirRight = !movingRight;
                    pet.targetX = pet.patrolDirRight ? maxEdge : minEdge;
                    dx = std::abs(pet.targetX - phys.x);
                }
                else if (dx < 280.0f && pet.pounceTimer <= 0.0f)
                {
                    pet.wantJump = true;
                }
                else
                {
                    wantMove = false;
                    pet.mood = PetMood::Sit;
                    pet.moodTimer = 2.0f;
                    pet.animator.play("sit", true);
                }
            }
        }

        if (wantMove && dx <= 12.0f && pet.mood != PetMood::PounceCursor)
        {
            wantMove = false;
            pet.mood = PetMood::Sit;
            pet.moodTimer = 2.5f;
            pet.animator.play("sit", true);
        }

        const bool jumpNow = pet.wantJump;
        pet.wantJump = false;

        const bool wasOnGround = phys.onGround;
        const float preStepVy = phys.vy;

        if (jumpNow && phys.onGround)
        {
            environment_.launchJumpToward(phys, pet.targetX, pet.targetY);
            float takeoffForce = std::clamp(-phys.vy / 85.0f, 3.5f, 7.5f);
            pendingImpulses_.push_back({phys.currentSurfaceId, phys.x, phys.y, takeoffForce, 80.0f});
        }

        environment_.step(phys, dt, pet.targetX, pet.targetY, wantMove && phys.onGround, wantRun, false, p.walkSpeed, p.runSpeed);

        // Emit landing impulse scaled by impact velocity, or walk/run footstep ripples
        if (!wasOnGround && phys.onGround && preStepVy > 110.0f && pet.impulseCooldown <= 0.0f)
        {
            float force = std::clamp(preStepVy / 38.0f, 3.0f, 16.0f);
            pendingImpulses_.push_back({phys.currentSurfaceId, phys.x, phys.y, force, 92.0f});
            pet.impulseCooldown = 0.18f;
            if (preStepVy > 320.0f)
            {
                pet.mood = PetMood::Hit;
                pet.moodTimer = 0.9f;
                pet.animator.play("hit", false);
            }
        }
        else if (wantMove && phys.onGround && std::abs(phys.vx) > 20.0f && pet.stepImpulseTimer <= 0.0f)
        {
            pendingImpulses_.push_back({phys.currentSurfaceId, phys.x, phys.y, wantRun ? 3.8f : 1.8f, wantRun ? 82.0f : 68.0f});
            pet.stepImpulseTimer = wantRun ? 0.18f : 0.30f;
        }

        // Smoothly rotate yaw: 0 deg (face user) when idle/sitting/sleeping, +-68 deg when moving
        const float targetYaw = wantMove ? (phys.facingRight ? 68.0f : -68.0f) : 0.0f;
        phys.yawDeg += (targetYaw - phys.yawDeg) * std::min(1.0f, dt * 8.0f);

        // Sync clip with movement state
        if (!phys.onGround)
        {
            if (pet.species == PetSpecies::Owl && phys.vy > -40.0f)
            {
                if (!pet.animator.play("fly", true, 0.1f))
                    pet.animator.play("jump", false, 0.1f);
            }
            else
            {
                pet.animator.play("jump", false, 0.1f);
            }
        }
        else if (wantMove)
        {
            if (wantRun)
            {
                if (!pet.animator.play("run", true, 0.12f))
                    pet.animator.play("fly", true, 0.12f);
            }
            else
            {
                pet.animator.play("walk", true, 0.12f);
            }
        }
        else if (pet.moodTimer <= 0.0f)
        {
            chooseNextBehaviour(pet, phys);
        }
    }

    void PetController::update(float dtSeconds)
    {
        if (!isActive())
            return;

        worldCtx_.cursorActivityFactor = std::max(0.0f, worldCtx_.cursorActivityFactor - dtSeconds * 0.25f);
        worldCtx_.cursorSpeed *= 0.85f;
        if (worldCtx_.cursorActivityFactor <= 0.02f)
            worldCtx_.cursorActive = false;

        auto view = registry_.view<PetComponent, PetPhysicsState>();
        for (auto entity : view)
            updatePetBrain(entity, view.get<PetComponent>(entity), view.get<PetPhysicsState>(entity), dtSeconds);

        // 60 FPS skeletal animation + async PBO FBO update
        constexpr float kAnimStep = 1.0f / 60.0f;
        renderAccum_ += dtSeconds;
        if (renderAccum_ >= kAnimStep)
        {
            float stepDt = renderAccum_;
            renderAccum_ = 0.0f;
            for (auto entity : view)
            {
                auto &pet = view.get<PetComponent>(entity);
                const auto &phys = view.get<PetPhysicsState>(entity);
                if (const PetModel *m = getOrLoadModel(pet.species))
                {
                    pet.animator.update(stepDt);
                    petRenderer_.renderFrame(pet.renderTarget, *m, pet.animator.jointMatrices(), pet.animator.nodeWorldTransforms(), phys.yawDeg);
                }
            }
        }
    }

    void PetController::drainImpulses(std::vector<xterm::SurfaceImpulse> &out)
    {
        if (pendingImpulses_.empty())
            return;
        out.insert(out.end(), pendingImpulses_.begin(), pendingImpulses_.end());
        pendingImpulses_.clear();
    }

    void PetController::collectWeights(std::vector<xterm::SurfaceImpulse> &out) const
    {
        if (!isActive())
            return;
        auto view = registry_.view<PetPhysicsState>();
        for (auto entity : view)
        {
            const auto &phys = view.get<PetPhysicsState>(entity);
            if (phys.onGround)
                out.push_back({phys.currentSurfaceId, phys.x, phys.y, 4.5f, 76.0f});
        }
    }

    void PetController::renderOverlay(SDL_Renderer *renderer, int width, int height)
    {
        viewportW_ = std::max(width, 64);
        viewportH_ = std::max(height, 64);

        if (!isActive())
            return;

        auto view = registry_.view<PetComponent, PetPhysicsState>();
        for (auto entity : view)
        {
            const auto &pet = view.get<PetComponent>(entity);
            const auto &phys = view.get<PetPhysicsState>(entity);
            float footDip = visualOffsetSampler_ ? visualOffsetSampler_(phys.x, phys.y) : 0.0f;
            petRenderer_.composite(renderer, pet.renderTarget, phys.x, phys.y + footDip, displaySizePx_);
        }
    }
} // namespace xell::pets
