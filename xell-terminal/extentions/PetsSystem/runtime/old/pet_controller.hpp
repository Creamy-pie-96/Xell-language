#pragma once

#include "ui/extension_overlay.hpp"
#include "pet_animator.hpp"
#include "pet_environment.hpp"
#include "pet_renderer.hpp"
#include "xell/pets/pet_loader.hpp"
#include <entt/entt.hpp>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace xell::pets
{
    enum class PetSpecies : std::uint8_t
    {
        Cat = 0,
        Fox = 1,
        Owl = 2
    };

    enum class PetMood : std::uint8_t
    {
        Idle = 0,
        IdleAlt,
        Wander,
        FollowCursor,
        PounceCursor,
        PerchOnCursor,
        Sit,
        Sleep,
        SocialApproach,
        SocialPlay,
        Celebrate,
        Alert,
        Eat,
        Hit,
        PlayDead
    };

    struct PetPersonality
    {
        float baseAwarenessPx = 140.0f;
        float curiosityBase = 1.0f;
        float pounceTriggerPx = 52.0f;
        float pounceCooldown = 6.0f;
        float perchBreakDist = 36.0f;
        float perchBreakSpeed = 480.0f;
        float sociability = 0.65f;
        float playfulness = 0.60f;
        float patrolTendency = 0.55f;
        float laziness = 0.40f;
        float walkSpeed = 110.0f;
        float runSpeed = 230.0f;
    };

    struct CuriositySignal
    {
        bool active = false;
        glm::vec2 pos{0.0f};
        float factor = 0.0f;
    };

    struct PetWorldContext
    {
        glm::vec2 cursorPos{0.0f};
        float cursorSpeed = 0.0f;
        float cursorActivityFactor = 0.0f;
        bool cursorActive = false;
    };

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

    private:
        struct PetComponent
        {
            PetSpecies species = PetSpecies::Cat;
            PetPersonality personality{};
            PetMood mood = PetMood::Idle;

            float moodTimer = 0.0f;
            float idleSinceInput = 0.0f;
            float pounceTimer = 0.0f;
            float socialCooldown = 0.0f;
            float impulseCooldown = 0.0f;
            float stepImpulseTimer = 0.0f;
            float energy = 1.0f;
            float socialDrive = 0.3f;

            float targetX = 320.0f;
            float targetY = 200.0f;
            bool wantJump = false;
            bool patrolDirRight = true;
            entt::entity socialPartner = entt::null;

            PetAnimator animator;
            PetRenderTarget renderTarget;
        };

        bool hasAnySpeciesEnabled() const { return wantCat_ || wantFox_ || wantOwl_; }
        const PetModel *getOrLoadModel(PetSpecies species);
        std::filesystem::path resolveModelPath(PetSpecies species) const;
        void rebuildActivePets();
        void spawnPet(PetSpecies species, float startX, float startY);

        CuriositySignal evaluateCuriosity(const PetWorldContext &ctx, const PetPersonality &p) const;
        void updatePetBrain(entt::entity self, PetComponent &pet, PetPhysicsState &phys, float dt);
        void chooseNextBehaviour(PetComponent &pet, PetPhysicsState &phys);

        SDL_Renderer *sdlRenderer_ = nullptr;
        entt::registry registry_;
        std::unordered_map<PetSpecies, PetModel> modelCache_;

        PetEnvironment environment_;
        PetRenderer petRenderer_;
        PetWorldContext worldCtx_;
        std::vector<xterm::SurfaceImpulse> pendingImpulses_;
        VisualOffsetFn visualOffsetSampler_;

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
    };
} // namespace xell::pets
