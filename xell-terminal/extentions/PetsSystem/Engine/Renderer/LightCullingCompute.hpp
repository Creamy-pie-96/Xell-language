#pragma once
#include <cstdint>
#include <memory>
#include <glm/glm.hpp>
#include "Camera/Camera.hpp"
#include "ShaderStorageBuffer.hpp"
#include "Shaders/Shader.hpp"

namespace HuntEngine {

class LightCullingCompute {
public:
    static void Init();
    static void Shutdown();
    
    // Dispatches the compute shader to cull lights and writes to the VisibleLightIndices SSBO
    // depthTexture: the ID of the depth texture from the prepass
    // screenSize: the size of the screen/depth texture
    static void Dispatch(uint32_t depthTexture, const glm::vec2& screenSize, const glm::mat4& projection, const glm::mat4& view, uint32_t pointLightCount);
    
    // Bind the visible light indices SSBO for the fragment shader
    static void BindVisibleLightIndices(uint32_t binding);
    
    static std::shared_ptr<ShaderStorageBuffer> GetVisibleLightIndicesSSBO() { return s_VisibleLightIndicesSSBO; }

private:
    static std::shared_ptr<Shader> s_ComputeShader;
    static std::shared_ptr<ShaderStorageBuffer> s_VisibleLightIndicesSSBO;
    static uint32_t s_MaxLightsPerTile;
};

} // namespace HuntEngine
