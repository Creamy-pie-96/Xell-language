#pragma once

#include "xell/pets/pet_model.hpp"
#include "Transform/Transform.hpp"
#include <SDL3/SDL.h>
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace xell::pets
{
    struct PetRenderTarget
    {
        SDL_Texture *sdlTex = nullptr;
        std::uint32_t pbo[2] = {0, 0};
        int pboWriteIdx = 0;
        bool pboPrimed = false;
        bool hasFrame = false;
    };

    class PetRenderer
    {
    public:
        PetRenderer() = default;
        ~PetRenderer();

        PetRenderer(const PetRenderer &) = delete;
        PetRenderer &operator=(const PetRenderer &) = delete;

        bool init(int fboSize = 128);
        void shutdown();

        void makeCurrent();

        PetRenderTarget createTarget(SDL_Renderer *sdlRenderer);
        void destroyTarget(PetRenderTarget &target);

        /// Render the skinned PetModel into the shared offscreen FBO and update target.sdlTex.
        void renderFrame(PetRenderTarget &target,
                         const PetModel &model,
                         const std::vector<glm::mat4> &jointMatrices,
                         const std::vector<glm::mat4> &nodeWorldTransforms,
                         float yawDeg);

        /// Composite the pet texture onto the main SDL_Renderer at screen position (footX, footY).
        /// scaleX/scaleY squash the sprite and leanDeg tilts it; both pivot on the feet.
        void composite(SDL_Renderer *sdlRenderer, const PetRenderTarget &target,
                       float footX, float footY, float displaySizePx,
                       float scaleX = 1.0f, float scaleY = 1.0f, float leanDeg = 0.0f);

        /// Fraction of the sprite's height that sits above the feet.
        static constexpr float kFootPivot = 0.82f;

        /// Tight box of the rendered silhouette (alpha) in sprite space, 0..1 with y down:
        /// (left, top, right, bottom). Synchronous readback: call once per species, not per frame.
        /// Returns false when nothing was drawn.
        bool measureSilhouette(const PetModel &model, const std::vector<glm::mat4> &jointMatrices,
                               const std::vector<glm::mat4> &nodeWorldTransforms, float yawDeg, glm::vec4 &outBox);

        /// Where a model-space point lands in the sprite (0..1, y down), for the same camera and yaw.
        static glm::vec2 spriteUV(const glm::vec3 &modelPoint, float yawDeg);

        bool isReady() const { return ready_; }

    private:
        void drawModel(const PetModel &model, const std::vector<glm::mat4> &jointMatrices,
                       const std::vector<glm::mat4> &nodeWorldTransforms, float yawDeg);
        static glm::mat4 cameraViewProj();
        static glm::mat4 rootModel(float yawDeg);
        bool compileSkinningShader();
        bool createFbo(int size);

        SDL_Window *glWindow_ = nullptr;
        SDL_GLContext glContext_ = nullptr;

        std::uint32_t fbo_ = 0;
        std::uint32_t colorTex_ = 0;
        std::uint32_t depthRbo_ = 0;

        std::uint32_t shaderProgram_ = 0;
        int locMVP_ = -1;
        int locModel_ = -1;
        int locJoints_ = -1;
        int locUseSkin_ = -1;
        int locHasTex_ = -1;
        int locBaseColor_ = -1;
        int locAlbedo_ = -1;

        int fboSize_ = 128;
        std::vector<std::uint8_t> flippedBuffer_;
        bool ready_ = false;
    };
} // namespace xell::pets
