#include <functional>
#pragma once

#include "RenderCommand.hpp"
#include "Camera/Camera.hpp"
#include "Materials/Material.hpp"
#include "ShaderStorageBuffer.hpp"
#include "Buffer.hpp"
#include "UniformBuffer.hpp"
#include "SceneData.hpp"
#include "TAA.hpp"
#include "LightCullingCompute.hpp"
#include <memory>
#include <vector>
#include <unordered_map>

namespace HuntEngine {

class Mesh;

struct RendererStats {
    uint32_t VertexCount = 0;
};

extern bool g_IsContextActive;

constexpr uint8_t STENCIL_WATER = 0x01;

class Renderer
{
public:
    static void Init();
    static void Shutdown();
    static void OnWindowResize(uint32_t width, uint32_t height);

    static void BeginScene(const Camera& camera, const CameraEnvData& envData = CameraEnvData{}, 
                           const std::vector<PointLightData>& pointLights = {}, 
                           const std::vector<SpotLightData>& spotLights = {});
    static void EndScene();
    static void FinishFrame();

    static const RendererStats& GetStats();
    
    static void SetTAAEnabled(bool enabled) { s_TAAEnabled = enabled; }
    static bool IsTAAEnabled() { return s_TAAEnabled; }
    static uint32_t GetMainColorTexture() { return s_MainColorTexture; }
    static uint32_t GetMainDepthTexture() { return s_DepthTexture; }
    
    // Testing Getters
    static class TAA* GetTAA() { return s_TAA.get(); }
    static uint32_t GetGeometryFBO() { return s_GeometryFBO; }
    static glm::vec2 GetCurrentJitter() { return s_CurrentJitter; }
    static uint32_t GetSceneDepthCopy() { return s_SceneDepthCopy; }
    static uint32_t GetSceneColorCopy() { return s_SceneColorCopy; }
    static uint32_t GetShadowDepthTextureArray() { return s_ShadowDepthTextureArray; }

    // Dynamic Top-Down Orthographic Ground Depth for Water Shoreline Attenuation
    static uint32_t GetWaterGroundDepthTexture() { return s_WaterGroundDepthTex; }
    static glm::vec4 GetWaterGroundDepthBounds() { return s_WaterGroundDepthBounds; }
    static glm::vec2 GetWaterGroundDepthRange() { return s_WaterGroundDepthRange; }
    static bool IsWaterGroundDepthValid() { return s_WaterGroundDepthValid; }
    static bool ConsumeWaterGroundDepthUpdated() {
        bool updated = s_WaterGroundDepthUpdatedThisFrame;
        s_WaterGroundDepthUpdatedThisFrame = false;
        return updated;
    }
    static void InvalidateWaterGroundDepth() { s_WaterGroundDepthForceDirty = true; }

    // Water Hi-Z & SSR Helpers
    static void BuildHiZPyramid();
    static void BeginWaterSSRAttachments();
    static void EndWaterSSRAttachments();
    static uint32_t GetHiZDepthTexture() { return s_HiZDepthTexture; }
    static int GetHiZMipCount() { return s_HiZMipCount; }
    static uint32_t GetWaterSSRAuxTexture() { return s_WaterSSRAuxTexture; }
    static uint32_t GetWaterEnvFallbackTexture() { return s_WaterEnvFallbackTexture; }
    static uint32_t GetHalfResSSRTexture() { return s_HalfResSSRTexture; }
    static uint32_t GetWidth() { return s_Width; }
    static uint32_t GetHeight() { return s_Height; }
    static const CameraEnvData& GetCameraEnvData() { return s_EnvData; }
    static const std::vector<float>& GetCascadeLevels() { return s_CascadeLevels; }
    static std::function<void()> s_WaterDrawCallback;
    static void SetWaterDrawCallback(std::function<void()> callback) { s_WaterDrawCallback = callback; }
    
    static std::function<void(uint32_t, uint32_t, uint32_t, uint32_t)> s_UnderwaterCallback;
    static void SetUnderwaterCallback(std::function<void(uint32_t, uint32_t, uint32_t, uint32_t)> callback) { s_UnderwaterCallback = callback; }
    
    static void SetResetHistory() { s_ResetHistory = true; }
    static void ResetStats();

    static uint32_t RegisterMaterial(const std::shared_ptr<Material>& material);
    
    static void Submit(const std::shared_ptr<Material>& material, uint32_t materialIndex, const std::shared_ptr<Mesh>& mesh, const glm::mat4& transform = glm::mat4(1.0f), const glm::mat4& prevTransform = glm::mat4(1.0f), bool excludeFromAABB = false, bool excludeFromWaterDepth = false);
    static void DrawSkybox(const std::shared_ptr<Material>& skyboxMat, const Camera& camera);
    struct SkyboxPerfTimings {
        double Step1_CloudsGpuMs = 0.0;
        double Step2_SkyDomeCirrusGpuMs = 0.0;
        double Step3_UpscaleGpuMs = 0.0;
        double Step4_GodRaysGpuMs = 0.0;
        double TotalGpuMs = 0.0;
        double TotalCpuMs = 0.0;
    };
    static void SetSkyboxPerfProfiling(bool enabled);
    static SkyboxPerfTimings GetLastSkyboxPerfTimings();
    static void DrawTransparentQueue();
    
    static void SetCloudResolutionScale(float scale);
    static float GetCloudResolutionScale() { return s_CloudResolutionScale; }

    static bool s_DebugDepthVisualizer;
    
    static void SetExposure(float exposure) { s_Exposure = exposure; }
    static float GetExposure() { return s_Exposure; }

private:
    static float s_Exposure;
    static uint32_t s_TonemapShader;
    static uint32_t s_DummyVAO;
    
    struct alignas(16) InstanceData {
        glm::mat4 ModelMatrix;
        glm::mat4 PrevModelMatrix;
        glm::mat4 NormalMatrix;
        uint32_t MaterialIndex;
        uint32_t Padding[3];
    };

    struct BoundingSphere {
        glm::vec4 CenterRadius; // xyz = center, w = radius
    };

    struct DrawElementsIndirectCommand {
        uint32_t count;
        uint32_t instanceCount;
        uint32_t firstIndex;
        uint32_t baseVertex;
        uint32_t baseInstance;
    };


    
    struct RenderBatch {
        std::vector<InstanceData> Instances;
        std::vector<BoundingSphere> BoundingSpheres;
        uint32_t GlobalInstanceOffset; // Where this batch starts in the global SSBOs
        uint32_t CommandIndex; // Index in the Indirect Command Buffer
        uint32_t IndexCount;
    };


    struct TransparentDrawCommand {
        float CameraDistance;
        std::shared_ptr<Material> material;
        std::shared_ptr<VertexArray> vertexArray;
        glm::mat4 transform;
    };

    static CameraEnvData s_EnvData;
    static RendererStats s_Stats;
    static std::shared_ptr<UniformBuffer> s_UniformBuffer;
    static std::shared_ptr<ShaderStorageBuffer> s_PointLightSSBO;
    static std::shared_ptr<ShaderStorageBuffer> s_SpotLightSSBO;
    
    static std::shared_ptr<ShaderStorageBuffer> s_InstanceSSBO;
    static std::shared_ptr<ShaderStorageBuffer> s_BoundingSphereSSBO;
    static std::shared_ptr<ShaderStorageBuffer> s_VisibilitySSBO;
    static std::shared_ptr<ShaderStorageBuffer> s_IndirectCommandSSBO;
    static uint32_t s_CullingComputeShader;

    static std::shared_ptr<ShaderStorageBuffer> s_MaterialSSBO;
    
    static std::unique_ptr<TAA> s_TAA;
    
    static uint32_t s_Width;
    static uint32_t s_Height;
    
    // Half-res for Skybox
    static float s_CloudResolutionScale;
    static float s_CloudDepthThreshold;
    static uint32_t s_HalfResFBO;
    static uint32_t s_HalfResColorTexture;
    static uint32_t s_HalfResDepthTexture;
    static uint32_t s_UpscaleShader;
    static uint32_t s_DebugDepthShader;
    static uint32_t s_DepthDownsampleShader;
    static std::shared_ptr<class Shader> s_GodRaysShader;
    static std::shared_ptr<class Shader> s_GodRaysCompositeShader;
    static uint32_t s_GodRaysHalfResFBO;
    static uint32_t s_GodRaysHalfResTexture;
    static uint32_t s_GodRaysFrameIndex;
    
    // Main FBO (Color + Depth Prepass + Opaque + Transparent)
    static uint32_t s_MainFBO;
    static uint32_t s_MainColorTexture;
    static uint32_t s_GeometryFBO;
    static uint32_t s_NormalTexture;
    static uint32_t s_VelocityTexture;
    static uint32_t s_GeometryPrepassShader;
    
    static uint32_t s_DepthTexture;
    static uint32_t s_SceneColorCopy;
    static uint32_t s_SceneDepthCopy; // Used as the depth attachment for GeometryFBO

    // Water Hi-Z & Half-Res SSR
    static uint32_t s_HiZDepthTexture;
    static int s_HiZMipCount;
    static uint32_t s_WaterSSRAuxTexture;
    static uint32_t s_WaterEnvFallbackTexture;
    static uint32_t s_HalfResSSRTexture;
    static std::shared_ptr<class Shader> s_BuildHiZFromDepthShader;
    static std::shared_ptr<class Shader> s_BuildHiZMipShader;
    
    // Cascaded Shadow Mapping
    static uint32_t s_ShadowFBO;
    static uint32_t s_ShadowDepthTextureArray;
    static uint32_t s_ShadowPrepassShader;
    static constexpr uint32_t SHADOW_MAP_RESOLUTION = 2048;
    static constexpr uint32_t NUM_CASCADES = 4;
    static std::vector<float> s_CascadeLevels;

    // Top-Down Orthographic Water Ground Depth Pass
    static uint32_t s_WaterGroundDepthFBO;
    static uint32_t s_WaterGroundDepthTex;
    static int s_WaterGroundDepthResolution;
    static glm::vec2 s_WaterGroundOrigin;
    static glm::vec4 s_WaterGroundDepthBounds; // (minX, minZ, orthoExtent, orthoExtent)
    static glm::vec2 s_WaterGroundDepthRange;  // (topY, bottomY)
    static uint64_t s_PrevWaterGroundHash;
    static uint64_t s_CurrWaterGroundHash;
    static bool s_WaterGroundDepthValid;
    static bool s_WaterGroundDepthForceDirty;
    static bool s_WaterGroundDepthUpdatedThisFrame;
    static void EnsureWaterGroundDepthResources(int resolution);

    // Spot and Point Light Shadows
    static uint32_t s_SpotShadowFBO;
    static uint32_t s_SpotShadowTextureArray;
    static uint32_t s_SpotShadowPrepassShader;
    static constexpr uint32_t SPOT_SHADOW_RESOLUTION = 1024;
    
    static uint32_t s_PointShadowFBO;
    static uint32_t s_PointShadowTextureArray;
    static uint32_t s_PointShadowPrepassShader;
    static constexpr uint32_t POINT_SHADOW_RESOLUTION = 1024;
    
    static uint32_t s_SSAOFBO;
    static uint32_t s_SSAOTexture;
    static uint32_t s_SSAONoiseTexture;
    static uint32_t s_SSAOShader;
    static std::vector<glm::vec3> s_SSAOKernel;
    
    static uint32_t s_SSAOBlurFBO;
    static uint32_t s_SSAOBlurTexture;
    static uint32_t s_SSAOBlurShader;
    
    static int s_TargetFBO;
    static int s_TargetViewport[4];
    
    static std::unordered_map<std::shared_ptr<Shader>, 
        std::unordered_map<std::shared_ptr<VertexArray>, RenderBatch>> s_InstancedQueue;
        
    static std::vector<TransparentDrawCommand> s_TransparentQueue;
    static std::vector<TransparentDrawCommand> s_DepthMaskQueue;
    
    static float s_CamFov, s_CamAspect, s_CamNear, s_CamFar;
    static glm::vec3 s_SceneMinAABB, s_SceneMaxAABB;
    static glm::vec3 s_CameraPosition;
    static glm::mat4 s_ViewMatrix;
    static glm::mat4 s_ProjectionMatrix;
    
    static std::vector<PointLightData> s_CurrentPointLights;
    static std::vector<SpotLightData> s_CurrentSpotLights;
    
    static constexpr uint32_t MAX_INSTANCES_PER_DRAW = 10000;
    
    static glm::mat4 s_PrevViewProjectionMatrix;
    static glm::mat4 s_PrevRotOnlyViewProjMatrix;
    static glm::mat4 s_UnjitteredViewProjection;
    static glm::vec2 s_CurrentJitter;
    static int s_FrameIndex;
    static bool s_ResetHistory;
    static bool s_IsFirstFrame;
    static bool s_TAAEnabled;
};

} // namespace HuntEngine
