#pragma once

#include "ui/extension_overlay.hpp"
#include "pet_brain.hpp"
#include "pet_config.hpp"
#include "pet_emotes.hpp"
#include "pet_cursor.hpp"
#include "pet_environment.hpp"
#include "pet_memory.hpp"
#include "pet_navigator.hpp"
#include "pet_renderer.hpp"
#include "pet_social.hpp"
#include "pet_types.hpp"
#include "xell/pets/pet_loader.hpp"

#include <entt/entt.hpp>

#include <array>
#include <filesystem>
#include <optional>
#include <random>
#include <unordered_map>
#include <vector>

namespace xell::pets
{
    class PetController final : public xterm::IExtensionOverlay
    {
    public:
        PetController() = default;
        ~PetController() override;

        bool init(SDL_Window *window, SDL_Renderer *renderer) override;
        void shutdown() override;

        void onEvent(const xterm::IdeExtensionEvent &event) override;
        void onLayoutChanged(const xterm::SurfaceRect *rects, std::size_t count) override;
        void onConfigChanged(const char *key, bool value) override;
        void onConfigChanged(const char *key, float value) override;
        bool isActive() const override { return enabled_ && hasAnySpeciesEnabled(); }

        void update(float dtSeconds) override;
        void renderOverlay(SDL_Renderer *renderer, int width, int height) override;
        void drainImpulses(std::vector<xterm::SurfaceImpulse> &out) override;
        void collectWeights(std::vector<xterm::SurfaceImpulse> &out) const override;
        void setVisualOffsetSampler(VisualOffsetFn fn) override { visualOffsetSampler_ = std::move(fn); }

        void syncSpeciesSelection(bool enabled, bool cat, bool fox, bool owl);

        // Read-only access for debug overlays / tests.
        const entt::registry &debugRegistry() const { return registry_; }

    private:
        bool hasAnySpeciesEnabled() const { return wantCat_ || wantFox_ || wantOwl_; }
        bool wants(PetSpecies s) const;

        const PetModel *getOrLoadModel(PetSpecies species);
        std::filesystem::path resolveModelPath(PetSpecies species) const;

        void syncActivePets();
        void spawnPet(PetSpecies species);
        void despawnPet(entt::entity e);
        entt::entity findPet(PetSpecies species) const;
        glm::vec2 pickSpawnPoint(PetSpecies species);
        PetBounds measureBounds(PetSpecies species, PetComponent &pet, const PetModel &model);

        BrainWorld makeWorld(double now);
        void broadcast(const Stimulus &s);
        void assignDiagnostic(glm::vec2 pos);
        void handleHardLandings();
        static double nowSeconds();

        SDL_Renderer *sdlRenderer_ = nullptr;
        entt::registry registry_;
        std::unordered_map<PetSpecies, PetModel> modelCache_;
        std::array<std::optional<PetMemory>, kSpeciesCount> savedMemory_{};
        std::unordered_map<PetSpecies, PetBounds> boundsCache_; // measured once per species

        PetEnvironment environment_;
        PetNavigator navigator_;
        PetRenderer petRenderer_;
        EmoteSystem emotes_;
        CursorTracker cursor_;
        SessionMemory session_;
        SocialDirector social_;
        std::vector<xterm::SurfaceImpulse> pendingImpulses_;
        std::vector<entt::entity> hardLandings_;
        VisualOffsetFn visualOffsetSampler_;
        std::minstd_rand rng_{std::random_device{}()};

        bool initialized_ = false;
        bool enabled_ = true;
        bool wantCat_ = true;
        bool wantFox_ = false;
        bool wantOwl_ = false;

        float renderAccum_ = 0.0f;
        int viewportW_ = 1280;
        int viewportH_ = 720;
        float displaySizePx_ = 96.0f;
        float awarenessRadiusPx_ = 140.0f;
        float headLookInnerPx_ = -1.0f; // < 0: not set by the app

        // pets.json (hot reloaded) and what the pets learned (pets_memory.json)
        PetConfigStore config_;
        std::uint64_t appliedConfig_ = 0;
        float memorySaveTimer_ = 60.0f;
        void applyConfig();
        PetPersonality personalityFor(PetSpecies s) const;
        void loadLearned();
        void saveLearned();
    };
} // namespace xell::pets
