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
        void composite(SDL_Renderer *sdlRenderer, const PetRenderTarget &target,
                       float footX, float footY, float displaySizePx);

        bool isReady() const { return ready_; }

    private:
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
