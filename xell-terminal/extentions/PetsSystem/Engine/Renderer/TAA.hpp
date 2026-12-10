#pragma once
#include <cstdint>

namespace HuntEngine {

// Temporal Anti-Aliasing (TAA) System
// Currently implements a simple temporal accumulation filter (history blend)
// to denoise volumetric/procedural elements like the skybox clouds.
// Ready to be expanded into full TAA with motion vectors later.
class TAA {
public:
    TAA(int width, int height);
    ~TAA();

    void Resize(int width, int height);
    
    // Call before rendering the scene to direct output to the TAA buffers
    void BeginFrame();
    
    // Call after rendering the scene to blend with history and output to screen
    void EndFrame(uint32_t currentColorTex, uint32_t velocityTex, uint32_t depthTex);
    
    void BlitToScreen(int targetFBO, int width, int height);
    
    void SetFirstFrame() { m_FirstFrame = true; }
    uint32_t GetResolveTexture() const { return m_ResolveTexture[m_CurrentIndex]; }

private:
    void Init(int width, int height);
    void DestroyBuffers();
    void Destroy();
    void InitShader();
    void InitQuad();

    int m_Width = 0;
    int m_Height = 0;
    bool m_FirstFrame = true;

    // FBOs for ping-ponging history
    unsigned int m_FBO[2] = {0, 0};
    unsigned int m_ColorTexture[2] = {0, 0};
    unsigned int m_DepthTexture[2] = {0, 0};
    
    unsigned int m_ResolveFBO[2] = {0, 0};
    unsigned int m_ResolveTexture[2] = {0, 0};
    
    int m_CurrentIndex = 0;
    
    unsigned int m_QuadVAO = 0;
    unsigned int m_QuadVBO = 0;
    unsigned int m_ResolveShader = 0;
};

} // namespace HuntEngine
