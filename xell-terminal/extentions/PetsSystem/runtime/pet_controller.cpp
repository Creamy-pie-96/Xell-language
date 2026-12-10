#include "pet_controller.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

namespace xell::pets
{
    namespace
    {
        // Makes the pet GL context current and restores the caller's afterwards.
        struct GlContextGuard
        {
            SDL_Window *win;
            SDL_GLContext ctx;
            explicit GlContextGuard(PetRenderer &r)
                : win(SDL_GL_GetCurrentWindow()), ctx(SDL_GL_GetCurrentContext())
            {
                r.makeCurrent();
            }
            ~GlContextGuard()
            {
                if (win && ctx)
                    SDL_GL_MakeCurrent(win, ctx);
            }
            GlContextGuard(const GlContextGuard &) = delete;
            GlContextGuard &operator=(const GlContextGuard &) = delete;
        };

        constexpr PetSpecies kAllSpecies[] = {PetSpecies::Cat, PetSpecies::Fox, PetSpecies::Owl};
        constexpr float kMaxBrainDt = 0.05f; // clamp hitches so physics doesn't tunnel
        constexpr float kMaxAnimDt = 0.1f;
    } // namespace

    PetController::~PetController()
    {
        shutdown();
    }

    double PetController::nowSeconds()
    {
        return static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    }

    bool PetController::wants(PetSpecies s) const
    {
        switch (s)
        {
        case PetSpecies::Cat: return wantCat_;
        case PetSpecies::Fox: return wantFox_;
        case PetSpecies::Owl: return wantOwl_;
        }
        return false;
    }

    // ------------------------------------------------------------------ assets
    std::filesystem::path PetController::resolveModelPath(PetSpecies species) const
    {
        const char *fname = speciesModelFile(species);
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

        const std::filesystem::path glbPath = resolveModelPath(species);
        if (glbPath.empty())
        {
            std::cerr << "[PetController] Could not locate " << speciesModelFile(species) << "\n";
            return nullptr;
        }
        try
        {
            GlContextGuard guard(petRenderer_);
            PetModel loaded = LoadPetModel(glbPath);
            auto [insIt, ok] = modelCache_.emplace(species, std::move(loaded));
            return &insIt->second;
        }
        catch (const std::exception &e)
        {
            std::cerr << "[PetController] Failed to load " << speciesModelFile(species) << ": " << e.what() << "\n";
            return nullptr;
        }
    }

    // --------------------------------------------------------------- lifecycle
    bool PetController::init(SDL_Window * /*window*/, SDL_Renderer *renderer)
    {
        sdlRenderer_ = renderer;
        if (!petRenderer_.init(128))
            return false;
        initialized_ = true;
        syncActivePets();
        return true;
    }

    void PetController::shutdown()
    {
        if (!initialized_)
            return;
        {
            GlContextGuard guard(petRenderer_);
            auto view = registry_.view<PetComponent>();
            for (auto entity : view)
                petRenderer_.destroyTarget(view.get<PetComponent>(entity).renderTarget);
            registry_.clear();
            social_.clear();
            modelCache_.clear();
        }
        petRenderer_.shutdown();
        initialized_ = false;
    }

    // ------------------------------------------------------------ pet roster
    entt::entity PetController::findPet(PetSpecies species) const
    {
        auto view = registry_.view<const PetComponent>();
        for (auto e : view)
            if (view.get<const PetComponent>(e).species == species)
                return e;
        return entt::null;
    }

    glm::vec2 PetController::pickSpawnPoint(PetSpecies species)
    {
        const auto idx = static_cast<std::size_t>(species);
        std::vector<const NavSurface *> panels;
        for (const auto &s : navigator_.surfaces())
            if (s.kind == xterm::SurfaceKind::PanelTop && s.w >= 80.0f)
                panels.push_back(&s);
        if (!panels.empty())
        {
            const NavSurface *s = panels[(idx + rng_()) % panels.size()];
            return {s->x + s->w * (0.25f + 0.25f * static_cast<float>(idx)), s->y - 40.0f};
        }
        return {220.0f + 140.0f * static_cast<float>(idx), 220.0f};
    }

    void PetController::spawnPet(PetSpecies species)
    {
        const PetModel *model = getOrLoadModel(species);
        if (!model)
            return;

        const glm::vec2 start = pickSpawnPoint(species);
        const entt::entity e = registry_.create();
        auto &phys = registry_.emplace<PetPhysicsState>(e);
        phys.x = start.x;
        phys.y = start.y;
        phys.yawDeg = 0.0f;

        auto &pet = registry_.emplace<PetComponent>(e);
        pet.species = species;
        pet.personality = defaultPersonality(species);
        pet.personality.baseAwarenessPx = awarenessRadiusPx_;
        if (auto &saved = savedMemory_[static_cast<std::size_t>(species)])
        {
            pet.memory = *saved; // affection, home bed, etc. survive a toggle
            saved.reset();
        }
        pet.rng.seed(static_cast<std::minstd_rand::result_type>(rng_()));
        pet.animator.bindModel(model);

        GlContextGuard guard(petRenderer_);
        pet.renderTarget = petRenderer_.createTarget(sdlRenderer_);
        // Prime the double-buffered PBO.
        petRenderer_.renderFrame(pet.renderTarget, *model, pet.animator.jointMatrices(), pet.animator.nodeWorldTransforms(), phys.yawDeg);
        petRenderer_.renderFrame(pet.renderTarget, *model, pet.animator.jointMatrices(), pet.animator.nodeWorldTransforms(), phys.yawDeg);
    }

    void PetController::despawnPet(entt::entity e)
    {
        if (!registry_.valid(e))
            return;
        auto &pet = registry_.get<PetComponent>(e);
        savedMemory_[static_cast<std::size_t>(pet.species)] = pet.memory;
        social_.abortFor(e);
        if (session_.diagnostic.claimedBy == e)
            session_.diagnostic.claimedBy = entt::null;
        {
            GlContextGuard guard(petRenderer_);
            petRenderer_.destroyTarget(pet.renderTarget);
        }
        registry_.destroy(e);
    }

    // Only adds/removes the species that changed, so the others keep their state.
    void PetController::syncActivePets()
    {
        if (!initialized_)
            return;
        for (PetSpecies s : kAllSpecies)
        {
            const bool want = enabled_ && wants(s);
            const entt::entity e = findPet(s);
            if (want && e == entt::null)
                spawnPet(s);
            else if (!want && e != entt::null)
                despawnPet(e);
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
        syncActivePets();
    }

    // ------------------------------------------------------------------ config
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
        else if (std::strcmp(key, "petQuiet") == 0)
            session_.quietMode = value;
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
        else if (std::strcmp(key, "petHeadLookInnerPx") == 0)
        {
            const float v = std::clamp(value, 0.0f, 400.0f);
            auto view = registry_.view<PetComponent>();
            for (auto entity : view)
                view.get<PetComponent>(entity).personality.headLookInnerPx = v;
        }
    }

    // ------------------------------------------------------------------ layout
    void PetController::onLayoutChanged(const xterm::SurfaceRect *rects, std::size_t count)
    {
        struct Before
        {
            entt::entity e;
            NavSurface s;
        };
        std::vector<Before> before;
        {
            auto view = registry_.view<PetComponent, PetPhysicsState>();
            for (auto e : view)
            {
                const auto &phys = view.get<PetPhysicsState>(e);
                if (!phys.onGround)
                    continue;
                if (const NavSurface *s = navigator_.find(static_cast<SurfaceId>(phys.currentSurfaceId)))
                    before.push_back({e, *s});
            }
        }

        const float vw = static_cast<float>(viewportW_), vh = static_cast<float>(viewportH_);
        environment_.setSurfaces(rects, count, vw, vh);
        navigator_.setSurfaces(rects, count, vw, vh);

        auto phView = registry_.view<PetPhysicsState>();
        for (auto e : phView)
            environment_.syncWithMovedSurfaces(phView.get<PetPhysicsState>(e));

        // A surface that jumped or vanished under a pet -> startled hop.
        for (const Before &b : before)
        {
            const NavSurface *after = navigator_.find(b.s.id);
            if (!after || std::abs(after->y - b.s.y) > 24.0f || std::abs(after->x - b.s.x) > 48.0f)
                registry_.get<PetComponent>(b.e).inbox.push_back({StimulusType::SurfaceShifted, {0.0f, 0.0f}, nowSeconds()});
        }
    }

    // ------------------------------------------------------------------ events
    void PetController::broadcast(const Stimulus &s)
    {
        auto view = registry_.view<PetComponent>();
        for (auto e : view)
            view.get<PetComponent>(e).inbox.push_back(s);
    }

    void PetController::assignDiagnostic(glm::vec2 pos)
    {
        DiagnosticMemory &d = session_.diagnostic;
        const bool sameSpot = d.active && glm::length(d.pos - pos) < 40.0f && registry_.valid(d.claimedBy);
        d.active = true;
        d.pos = pos;
        d.ttl = 6.0f;
        if (sameSpot)
            return; // the current investigator keeps it

        d.claimedBy = entt::null;
        entt::entity best = entt::null;
        float bestScore = 0.0f;
        auto view = registry_.view<PetComponent, PetPhysicsState>();
        for (auto e : view)
        {
            const auto &pet = view.get<PetComponent>(e);
            const auto &phys = view.get<PetPhysicsState>(e);
            const Tier t = tierOf(pet.behaviour);
            if (t == Tier::Reflex)
                continue;
            if (t == Tier::Reactive && urgencyOf(pet.behaviour) > urgencyOf(Behaviour::InspectDiagnostic))
                continue;
            float score = pet.personality.curiosityBase / (1.0f + glm::length(glm::vec2(phys.x, phys.y) - pos) / 300.0f);
            if (pet.species == PetSpecies::Owl)
                score *= 1.6f; // the sentinel
            if (brain::isSleeping(pet))
                score *= 0.3f;
            if (score > bestScore)
            {
                bestScore = score;
                best = e;
            }
        }

        // One pet investigates; the rest just glance, so nobody dogpiles the same pixel.
        for (auto e : view)
        {
            auto &pet = view.get<PetComponent>(e);
            if (e == best)
            {
                d.claimedBy = e;
                pet.inbox.push_back({StimulusType::DiagnosticAssigned, pos, nowSeconds()});
            }
            else if (!brain::isSleeping(pet))
                pet.memory.glanceAt(pos, 1.2f);
        }
    }

    void PetController::onEvent(const xterm::IdeExtensionEvent &event)
    {
        if (!isActive())
            return;

        using T = xterm::IdeExtensionEvent::Type;
        const double now = nowSeconds();
        const glm::vec2 pos{event.x, event.y};

        switch (event.type)
        {
        case T::CursorMoved:
        {
            const float moved = cursor_.hasPosition() ? glm::length(pos - cursor_.pos()) : 1.0e9f;
            cursor_.push(pos, now);
            if (moved > 4.0f)
                session_.idleSinceInput = 0.0f; // micro-jitter doesn't count as activity
            break;
        }
        case T::CaretMoved:
            session_.noteCaret(pos);
            break;
        case T::TextEdited:
            session_.noteTyping(pos);
            break;
        case T::FileSaved:
        {
            session_.idleSinceInput = 0.0f;
            const glm::vec2 where = session_.caretKnown ? session_.caretPos : cursor_.pos();
            if (session_.sinceFileSaved < 2.0f) // autosave / format-on-save spam: no treat
            {
                auto view = registry_.view<PetComponent>();
                for (auto e : view)
                    if (!brain::isSleeping(view.get<PetComponent>(e)))
                        view.get<PetComponent>(e).memory.glanceAt(where, 0.4f);
            }
            else
                broadcast({StimulusType::FileSaved, where, now});
            session_.sinceFileSaved = 0.0f;
            break;
        }
        case T::BuildStarted:
            session_.idleSinceInput = 0.0f;
            session_.buildRunning = true;
            session_.buildElapsed = 0.0f;
            broadcast({StimulusType::BuildStarted, pos, now});
            break;
        case T::BuildCompleted:
            session_.idleSinceInput = 0.0f;
            session_.buildRunning = false;
            session_.sinceBuildEnded = 0.0f;
            if (event.ok)
            {
                const int streakBefore = session_.buildFailStreak;
                session_.buildFailStreak = 0;
                if (streakBefore >= 2) // redemption green -> party mode, all pets in sync
                    broadcast({StimulusType::BuildParty, pos, now + 0.1});
                else
                    broadcast({StimulusType::BuildPassed, pos, now});
                auto view = registry_.view<PetComponent>();
                for (auto e : view)
                {
                    auto &m = view.get<PetComponent>(e).memory;
                    m.affection = std::min(1.0f, m.affection + (streakBefore >= 2 ? 0.1f : 0.03f));
                }
            }
            else
            {
                session_.buildFailStreak += 1;
                broadcast({session_.buildFailStreak >= 3 ? StimulusType::BuildComfort : StimulusType::BuildFailed, pos, now});
            }
            break;
        case T::DiagnosticRaised:
            session_.idleSinceInput = 0.0f;
            assignDiagnostic(pos);
            break;
        case T::BreakpointHit:
            session_.idleSinceInput = 0.0f;
            session_.breakpointActive = true;
            session_.breakpointPos = pos;
            session_.breakpointElapsed = 0.0f;
            broadcast({StimulusType::BreakpointHit, pos, now});
            break;
        case T::DebugContinued:
            session_.idleSinceInput = 0.0f;
            session_.breakpointActive = false;
            broadcast({StimulusType::DebugContinued, pos, now});
            break;
        case T::LayoutChanged:
            break; // handled by onLayoutChanged
        }
    }

    // ------------------------------------------------------------------ update
    BrainWorld PetController::makeWorld(double now)
    {
        return BrainWorld{registry_, environment_, navigator_, cursor_, session_, social_,
                          pendingImpulses_, hardLandings_, now, displaySizePx_};
    }

    void PetController::handleHardLandings()
    {
        auto view = registry_.view<PetComponent, PetPhysicsState>();
        for (entt::entity landed : hardLandings_)
        {
            if (!registry_.valid(landed))
                continue;
            const auto &lp = registry_.get<PetPhysicsState>(landed);
            for (auto o : view)
            {
                if (o == landed)
                    continue;
                auto &pet = view.get<PetComponent>(o);
                const auto &phys = view.get<PetPhysicsState>(o);
                if (brain::isSleeping(pet) || glm::length(glm::vec2(phys.x - lp.x, phys.y - lp.y)) > 450.0f)
                    continue;
                pet.memory.glanceAt(landed, 1.2f); // sympathy glance
                if (pet.species == PetSpecies::Owl && tierOf(pet.behaviour) >= Tier::Goal)
                    brain::playOverlay(pet, "call", 0.9f); // the watcher hoots
            }
        }
        hardLandings_.clear();
    }

    void PetController::update(float dtSeconds)
    {
        if (!isActive())
            return;

        const float dt = std::clamp(dtSeconds, 0.0f, kMaxBrainDt);
        const double now = nowSeconds();

        cursor_.update(now, dt);
        session_.update(dt);

        BrainWorld world = makeWorld(now);
        social_.update(world, dt);

        auto view = registry_.view<PetComponent, PetPhysicsState>();
        for (auto entity : view)
            brain::tick(world, entity, view.get<PetComponent>(entity), view.get<PetPhysicsState>(entity), dt);

        handleHardLandings();

        // 60 FPS skeletal animation + async PBO FBO update
        constexpr float kAnimStep = 1.0f / 60.0f;
        renderAccum_ += dt;
        if (renderAccum_ >= kAnimStep)
        {
            const float stepDt = std::min(renderAccum_, kMaxAnimDt);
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
        auto view = registry_.view<const PetPhysicsState>();
        for (auto entity : view)
        {
            const auto &phys = view.get<const PetPhysicsState>(entity);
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
            const float footDip = visualOffsetSampler_ ? visualOffsetSampler_(phys.x, phys.y) : 0.0f;
            petRenderer_.composite(renderer, pet.renderTarget, phys.x, phys.y + footDip, displaySizePx_);
        }
    }
} // namespace xell::pets
