#include "pet_controller.hpp"

#include <SDL3/SDL.h>

#include "common/json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>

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
        {
            // Installed layout: <prefix>/bin/xell-terminal -> <prefix>/share/xell-terminal/assets/pets
            if (base)
                candidates.push_back(std::filesystem::path(base) / ".." / "share" / "xell-terminal" / "assets/pets" / fname);
        }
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
        if (!emotes_.init(petRenderer_, renderer, displaySizePx_))
            std::cerr << "[PetController] Emotes disabled (sprite bake failed)\n";
        config_.init();
        applyConfig();
        loadLearned();
        initialized_ = true;
        syncActivePets();
        return true;
    }

    void PetController::shutdown()
    {
        if (!initialized_)
            return;
        saveLearned();
        {
            GlContextGuard guard(petRenderer_);
            auto view = registry_.view<PetComponent>();
            for (auto entity : view)
                petRenderer_.destroyTarget(view.get<PetComponent>(entity).renderTarget);
            registry_.clear();
            social_.clear();
            modelCache_.clear();
        }
        emotes_.shutdown();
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

    // The pet's real silhouette, facing you and turned to walk, from one synchronous render each.
    PetBounds PetController::measureBounds(PetSpecies species, PetComponent &pet, const PetModel &model)
    {
        if (auto it = boundsCache_.find(species); it != boundsCache_.end())
            return it->second;

        const float D = displaySizePx_;
        const float pivot = PetRenderer::kFootPivot;
        auto toBox = [&](const glm::vec4 &uv) {
            return BodyBox{(uv.x - 0.5f) * D, (uv.z - 0.5f) * D, (uv.y - pivot) * D, (uv.w - pivot) * D};
        };
        PetBounds b;
        glm::vec4 front{}, side{};
        GlContextGuard guard(petRenderer_);
        if (petRenderer_.measureSilhouette(model, pet.animator.jointMatrices(), pet.animator.nodeWorldTransforms(), 0.0f, front) &&
            petRenderer_.measureSilhouette(model, pet.animator.jointMatrices(), pet.animator.nodeWorldTransforms(), 68.0f, side))
        {
            b.front = toBox(front);
            b.side = toBox(side);
            b.measured = true;
            boundsCache_[species] = b;
        }
        else
        {
            const float hw = D * pet.personality.bodyHalfWidthFrac; // fallback, not cached
            b.front = b.side = BodyBox{-hw, hw, -D * 0.7f, 0.0f};
        }
        return b;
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
        pet.personality = personalityFor(species);
        if (auto &saved = savedMemory_[static_cast<std::size_t>(species)])
        {
            pet.memory = *saved; // affection, home bed, etc. survive a toggle
            saved.reset();
        }
        pet.rng.seed(static_cast<std::minstd_rand::result_type>(rng_()));
        pet.animator.bindModel(model);
        pet.agentId = brain::agentIdOf(e);
        pet.bounds = measureBounds(species, pet, *model);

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
        saveLearned();
        social_.abortFor(e);
        emotes_.forget(e);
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
            headLookInnerPx_ = v;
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
        environment_.setCeiling(kPetTopMargin + displaySizePx_);
        navigator_.setSprite(displaySizePx_, kPetTopMargin);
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
            {
                session_.idleSinceInput = 0.0f; // micro-jitter doesn't count as activity
                session_.noteMouse();
            }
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
            session_.addPulse(where, 0.5f, 5.0f);
            break;
        }
        case T::BuildStarted:
            session_.idleSinceInput = 0.0f;
            session_.buildRunning = true;
            session_.buildElapsed = 0.0f;
            broadcast({StimulusType::BuildStarted, pos, now});
            session_.addPulse(pos, 0.8f, 10.0f, 200.0f);
            break;
        case T::BuildCompleted:
            session_.idleSinceInput = 0.0f;
            session_.buildRunning = false;
            session_.sinceBuildEnded = 0.0f;
            session_.addPulse(pos, event.ok ? 0.6f : 0.9f, 8.0f, 200.0f);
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
            session_.addPulse(pos, 0.7f, 10.0f);
            break;
        case T::BreakpointHit:
            session_.idleSinceInput = 0.0f;
            session_.breakpointActive = true;
            session_.breakpointPos = pos;
            session_.breakpointElapsed = 0.0f;
            broadcast({StimulusType::BreakpointHit, pos, now});
            session_.addPulse(pos, 1.0f, 15.0f);
            break;
        case T::OutputBurst:
            // Streaming output is not user input: only feeds the interactivity field.
            session_.addPulse(pos, std::clamp(event.value, 0.0f, 1.0f), 3.0f, 180.0f);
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
                          pendingImpulses_, hardLandings_, now, displaySizePx_, &config_.config().social};
    }

    // ------------------------------------------------------------ pets.json
    PetPersonality PetController::personalityFor(PetSpecies s) const
    {
        PetPersonality p = config_.config().of(s);
        p.baseAwarenessPx = awarenessRadiusPx_; // app settings (Settings > Pet) apply to every pet
        if (headLookInnerPx_ >= 0.0f)
            p.headLookInnerPx = headLookInnerPx_;
        return p;
    }

    // Live: personalities and tunings change, memories (what each pet feels and learned) don't.
    void PetController::applyConfig()
    {
        appliedConfig_ = config_.generation();
        emotes_.setTuning(config_.config().emotes);
        auto view = registry_.view<PetComponent>();
        for (auto e : view)
        {
            auto &pet = view.get<PetComponent>(e);
            pet.personality = personalityFor(pet.species);
        }
    }

    // ------------------------------------------------------- pets_memory.json
    // What the pets learned (who they like, which places) survives restarts. Kept apart from
    // pets.json so editing the characteristics never wipes it.
    void PetController::saveLearned()
    {
        std::array<const PetMemory *, kSpeciesCount> mem{};
        auto view = registry_.view<const PetComponent>();
        for (auto e : view)
        {
            const auto &pet = view.get<const PetComponent>(e);
            mem[static_cast<std::size_t>(pet.species)] = &pet.memory;
        }
        for (std::size_t i = 0; i < kSpeciesCount; ++i)
            if (!mem[i] && savedMemory_[i])
                mem[i] = &*savedMemory_[i];

        std::ostringstream o;
        o << "{\n  \"version\": 1";
        char buf[32];
        for (std::size_t i = 0; i < kSpeciesCount; ++i)
        {
            if (!mem[i])
                continue;
            const PetMemory &m = *mem[i];
            o << ",\n  \"" << speciesKey(static_cast<PetSpecies>(i)) << "\": {\n";
            std::snprintf(buf, sizeof(buf), "%.4f", m.affection);
            o << "    \"affection\": " << buf << ",\n    \"liking\": [";
            for (std::size_t k = 0; k < kSpeciesCount; ++k)
            {
                std::snprintf(buf, sizeof(buf), "%.4f", m.liking[k]);
                o << (k ? ", " : "") << buf;
            }
            o << "],\n    \"places\": [";
            for (std::size_t k = 0; k < m.places.v.size(); ++k)
            {
                std::snprintf(buf, sizeof(buf), "%.3f", m.places.v[k]);
                o << (k ? (k % PlaceMap::kW ? ", " : ",\n      ") : "") << buf;
            }
            o << "]\n  }";
        }
        o << "\n}\n";
        writeTextFile(petMemoryPath(), o.str());
    }

    void PetController::loadLearned()
    {
        std::string text;
        if (!readTextFile(petMemoryPath(), text))
            return; // nothing learned yet
        json::Value root;
        try
        {
            root = json::parse(text);
        }
        catch (const std::exception &e)
        {
            std::cerr << "[pets] " << petMemoryPath().string() << ": " << e.what() << " (starting fresh)\n";
            return;
        }
        for (PetSpecies s : kAllSpecies)
        {
            const json::Value &v = root[speciesKey(s)];
            if (!v.isObject())
                continue;
            auto &slot = savedMemory_[static_cast<std::size_t>(s)];
            if (!slot)
                slot = PetMemory{};
            PetMemory &m = *slot;
            m.affection = std::clamp(static_cast<float>(v.getFloat("affection", m.affection)), 0.0f, 1.0f);
            const json::Value &lk = v["liking"];
            if (lk.isArray() && lk.asArray().size() == kSpeciesCount)
            {
                for (std::size_t k = 0; k < kSpeciesCount; ++k)
                    if (lk[k].isNumber())
                        m.liking[k] = std::clamp(static_cast<float>(lk[k].asFloat()), -1.0f, 1.0f);
                m.likingSeeded = true;
            }
            const json::Value &pl = v["places"];
            if (pl.isArray() && pl.asArray().size() == m.places.v.size())
                for (std::size_t k = 0; k < m.places.v.size(); ++k)
                    if (pl[k].isNumber())
                        m.places.v[k] = std::clamp(static_cast<float>(pl[k].asFloat()), -1.0f, 1.0f);
        }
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

        if (config_.poll(dtSeconds) || config_.generation() != appliedConfig_)
            applyConfig();
        memorySaveTimer_ -= dt;
        if (memorySaveTimer_ <= 0.0f)
        {
            memorySaveTimer_ = 60.0f;
            saveLearned();
        }

        BrainWorld world = makeWorld(now);
        social_.update(world, dt);

        auto view = registry_.view<PetComponent, PetPhysicsState>();

        // Every pet is an obstacle to the others (snapshot once per tick, before anyone moves).
        {
            std::vector<AgentBox> agents;
            for (auto entity : view)
            {
                const auto &pet = view.get<PetComponent>(entity);
                const auto &phys = view.get<PetPhysicsState>(entity);
                if (pet.attachedToCursor)
                    continue;
                AgentBox a;
                a.id = pet.agentId;
                a.species = static_cast<std::uint8_t>(pet.species);
                a.x = phys.x;
                a.y = phys.y;
                a.box = brain::bodyBox(pet, phys);
                a.onGround = phys.onGround;
                a.surfaceId = phys.currentSurfaceId;
                agents.push_back(a);
            }
            environment_.setAgents(std::move(agents));
        }

        for (auto entity : view)
            brain::tick(world, entity, view.get<PetComponent>(entity), view.get<PetPhysicsState>(entity), dt);

        handleHardLandings();
        emotes_.update(registry_, dt);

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
                    glm::vec3 head;
                    if (pet.animator.headModelPosition(head))
                    {
                        pet.headUV = PetRenderer::spriteUV(head, phys.yawDeg);
                        pet.headKnown = true;
                    }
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
            petRenderer_.composite(renderer, pet.renderTarget, phys.x, phys.y + footDip, displaySizePx_,
                                   pet.body.scaleX, pet.body.scaleY, pet.body.leanDeg);
        }
        emotes_.render(renderer, registry_, displaySizePx_); // on top of every pet
    }
} // namespace xell::pets
