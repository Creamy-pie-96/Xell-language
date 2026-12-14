#pragma once
// Emotes: what a pet's brain says it is showing (PetComponent::expression / burst), drawn.
// Hearts (petted, nuzzling), Zzz (asleep, napping together), puff (annoyed), spark (irritated),
// note (happy hum). Shared expressions between two pets are drawn once, between them.
//
// The artwork is drawn by an SDF fragment shader on the pet GL context (soft edges, gradient,
// gloss, outline, glow), baked once into textures; every frame the GPU composites them with
// scale-pop easing, fade, rotation and tint. Nothing here is a font glyph.

#include "pet_brain.hpp"

#include <SDL3/SDL.h>
#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <unordered_map>
#include <vector>

namespace xell::pets
{
    class PetRenderer;

    class EmoteSystem
    {
    public:
        EmoteSystem() = default;
        ~EmoteSystem();
        EmoteSystem(const EmoteSystem &) = delete;
        EmoteSystem &operator=(const EmoteSystem &) = delete;

        /// Bakes the sprites with the SDF shader on the pet GL context. false = emotes disabled.
        bool init(PetRenderer &glOwner, SDL_Renderer *renderer, float displaySizePx);
        void shutdown();

        void update(const entt::registry &registry, float dt);
        void render(SDL_Renderer *renderer, const entt::registry &registry, float displaySizePx) const;
        void forget(entt::entity e);

        EmoteTuning &tuning() { return tuning_; }
        void setTuning(const EmoteTuning &t) { tuning_ = t; }

    private:
        enum Sprite : int
        {
            Heart = 0,
            Zee = 1,
            Ring = 2,
            PuffS = 3,
            SparkS = 4,
            NoteS = 5,
            SpriteCount = 6
        };

        struct Particle
        {
            entt::entity owner = entt::null;
            entt::entity pair = entt::null; // shared with this pet: anchored between both heads
            Sprite sprite = Heart;
            bool continuous = false; // from an ongoing expression (hearts, Zzz), not a one-shot
            float age = 0.0f;   // seconds since it appeared (negative = still waiting to appear)
            float life = 1.0f;
            float size = 0.2f;  // fraction of display size
            float side = 1.0f;  // -1 left, +1 right
            int index = 0;      // Zzz: 0..2
            bool ending = false; // its reason is gone: fading out quickly
            float endAge = 0.0f;
        };

        struct Emitter
        {
            float heartTimer = 0.0f;
            float side = 1.0f;
            float zzzTimer = 0.0f;
            EmoteKind shown = EmoteKind::None;
            entt::entity shownPair = entt::null;
            std::uint32_t burstSeq = 0;
            bool seen = false;
        };

        void spawnHearts(entt::entity e, entt::entity pair, Emitter &em, float scale);
        void spawnZzz(entt::entity e, entt::entity pair, float side, float scale);
        void spawnBurst(entt::entity e, EmoteKind kind, float side, float scale);
        void endContinuous(entt::entity e);
        void drawSprite(SDL_Renderer *r, Sprite s, glm::vec2 centre, float sizePx, float alpha, float angleDeg,
                        glm::vec3 tint) const;

        EmoteTuning tuning_{};
        std::array<SDL_Texture *, SpriteCount> tex_{};
        std::vector<Particle> particles_;
        std::unordered_map<entt::entity, Emitter> emitters_;
        bool ready_ = false;
    };
} // namespace xell::pets
