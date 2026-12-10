#pragma once
#include "Object/WaterComponents.hpp"
#include <glm/glm.hpp>
#include <array>
#include <vector>
#include <memory>
#include <cstdint>
#include <string>

namespace HuntEngine {


enum class WaterQualityLevel { Low, Medium, High, Ultra };

struct WaterScalabilitySettings {
    WaterQualityLevel QualityLevel = WaterQualityLevel::High;

    // GPU Tile Scalability
    int MaxQuadtreeDepth = 6;
    float TileLODBias = 1.0f;
    
    // FFT Scalability
    int FFTResolution = 256;
    int FFTCascadeCount = 2;
    
    // WaterField Scalability
    int MaxDirtyRegionsPerFrame = 4;
    int WaterFieldResolution = 512;

    // SSR & Shading
    bool EnableSSR = true;
    int SSRMaxSteps = 64;
    float SSRMaxDistance = 400.0f;
    
    // Foam & WaterField
    bool EnableFoam = true;
    int FoamBufferResolution = 512;
    int FoamUpdateInterval = 1;
    float FoamAreaSize = 100.0f;
    float WaterFieldExtent = 512.0f;
    bool EnableUnderwater = true;
    // Phase 3.8: Volumetric Fog Settings
    bool EnableVolumetricFog = true;
    int VolumetricStepCount = 24;
    int VolumetricQuality = 1; // 0=Low, 1=Med, 2=High
    float UnderwaterHorizonFadeStart = 26.0f;
    float UnderwaterHorizonFadeEnd = 45.0f;

    // Medium extinction scaling factor for underwater view (default 0.25).
    // Scales the body-derived extinction so seeing through tens of metres from
    // inside water does not black out compared to looking through shallow water above.
    // 1.0 = identical to surface shader extinction, lower = clearer underwater view.
    // Set on both Water.frag (u_UnderwaterVisibility) and UnderwaterPostProcess.glsl.
    float UnderwaterVisibility = 0.25f;

    bool EnableWaterfallEffects = true;
    
    static WaterScalabilitySettings FromQualityLevel(WaterQualityLevel level);
};

class Camera;

class Scene;
class GameObject;


class WaterSystem {
public:

    static void SetScalabilitySettings(const WaterScalabilitySettings& settings);
    static const WaterScalabilitySettings& GetScalabilitySettings();
    static void ApplyPendingScalabilityChanges();

    struct WaterPerfTimings {
        double QuadTreeGpuMs = 0.0;
        double FFTGpuMs = 0.0;
        double PointQueryGpuMs = 0.0;
        double WaterFieldGpuMs = 0.0;
        double FoamGpuMs = 0.0;
        double UpdateTotalGpuMs = 0.0;
        double UpdateCpuMs = 0.0;
        double DrawGpuMs = 0.0;
        double DrawCpuMs = 0.0;
        double UnderwaterGpuMs = 0.0;
        double UnderwaterCpuMs = 0.0;
    };
    static void SetPerfProfiling(bool enabled);
    static WaterPerfTimings GetLastWaterPerfTimings();

    static void Init();


    // Creates a water body using the new separated components
    static GameObject CreateWaterBody(Scene& scene, const std::string& name, const glm::vec3& position, const WaterBodyComponent& body, const WaterSurfaceComponent& surface, const WaveProfileComponent& wave);
    static GameObject CreateLake(Scene& scene, const std::string& name, const glm::vec3& position, const std::vector<glm::vec2>& boundaryPolygon, const WaterSurfaceComponent& surface, const WaveProfileComponent& wave);
    static GameObject CreateRiver(Scene& scene, const std::string& name, const glm::vec3& position, const RiverSplineComponent& spline, const WaterSurfaceComponent& surface);
    static GameObject CreateWaterfall(Scene& scene, const std::string& name, const glm::vec3& position, const WaterfallComponent& waterfall, const WaterSurfaceComponent& surface);

    // Scene-level foam decay rate for the global infinite-buffer ocean.
    // A single scalar, not per-body, because the global buffer is shared scene-wide.
    static void SetGlobalFoamDecayRate(float rate) { s_GlobalFoamDecayRate = rate; }
    static float GetGlobalFoamDecayRate() { return s_GlobalFoamDecayRate; }

    // Drives FFT tick, foam compute dispatch, and per-body local foam passes
    static void Shutdown();
    static void Update(float dt, Scene* scene, const Camera* camera = nullptr, uint32_t sceneDepthTexture = 0);
    static void UpdateGPUQuadTree(Scene* scene, const Camera* camera);

    // Dedicated Draw pass called by Renderer
    static void Draw(Scene* scene, const Camera* camera, uint32_t sceneDepthTex = 0, uint32_t sceneColorTex = 0);
    static void DrawUnderwaterPostProcess(const Camera* camera, uint32_t colorTex, uint32_t depthTex, uint32_t width, uint32_t height);

    // CPU/GPU water surface query result for buoyancy and physics.
    struct WaterSurfaceSample {
        float Height = 0.0f;
        glm::vec3 Normal = glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec2 FlowVelocity = glm::vec2(0.0f);
        int BodyIndex = -1;
        bool Valid = false;
    };

    // Stable async GPU ocean query key helper: packs (entityId, probeIndex) into a 64-bit key.
    static uint64_t MakeWaterQueryKey(uint32_t entityId, uint32_t probeIndex)
    {
        return (static_cast<uint64_t>(entityId) << 32) | static_cast<uint64_t>(probeIndex);
    }

    // Maps a stable 64-bit water query key to a persistent 31-bit GPU QueryID (1..0x7FFFFFFFu).
    static uint32_t GetOrCreateStableQueryID(uint64_t stableKey);

    // Batched water surface query (Tier 1: analytic Gerstner / river spline; Tier 2: ocean FFT).
    // Never fabricates a normal: if no water body covers worldXZ, out[i].Valid is false.
    static void QueryWaterSurface(
        const glm::vec2* worldXZ,
        WaterSurfaceSample* out,
        size_t count,
        float time,
        const uint64_t* queryKeys = nullptr);

    // Convenience scalar height query backed by QueryWaterSurface.
    static float GetHeightAt(const glm::vec2& worldXZ, float time, Scene* scene);

    // Populates CPU water body & river spline caches from scene (no GL calls; useful for headless tests).
    static void SyncWaterBodyCache(Scene& scene);

    // Expose the raw float data for physics/buoyancy probes
    // removed GetCPUDisplacementData

    static float GetTime() { return s_Time; }
    static void SetTime(float t);
    static float GetOceanLength() { return s_OceanLength; }
    static float GetLoopDuration() { return s_LoopDuration; }
    static void SetLoopDuration(float duration);

    enum class WaterDebugMode : uint32_t {
        None = 0,
        WaterBodyBounds = 1 << 0,
        WaterFieldHeight = 1 << 1,
        WaterFieldVelocity = 1 << 2,
        WaterFieldDepth = 1 << 3,
        WaterFieldDirtyRegions = 1 << 4,
        FlowDirection = 1 << 5,
        FlowMagnitude = 1 << 6,
        TileLOD = 1 << 7,
        FFTMagnitude = 1 << 8,
        BaseColor = 1 << 9,
        Normals = 1 << 10,
        Roughness = 1 << 11,
        SSR = 1 << 12,
        Foam = 1 << 13,
        ScalabilityInfo = 1 << 14,
        Transparency = 1 << 15,
        DeltaD = 1 << 16,
        DepthDistanceFade = 1 << 17,
        SubmersionFactor = 1 << 18,
        CamYMinusWaterY = 1 << 19,
        WaterBodyIndex = 1 << 20,
        ProceduralCaustics = 1 << 21,
        WaterlineSplit = 1 << 22
    };

    struct UnderwaterDiagnostics {
        float CameraY = 0.0f;
        float TrueWaterY = 0.0f;
        float CamYMinusWaterY = 0.0f;
        int SelectedBodyIndex = -1;
        float SubmersionMargin = 0.0f;
        float SubmersionFactor = 0.0f;
        float ConvergenceDiff = 0.0f;
    };
    static UnderwaterDiagnostics GetUnderwaterDiagnostics(const Camera* camera);

    struct FFTStats {
        int Resolution = 0;
        float RMSHeight = 0.0f;
        float RMSGrad = 0.0f;
    };
    static FFTStats GetCascade0Stats();

    struct FoamBufferStats {
        float MeanFoam = 0.0f;
        float MaxFoam = 0.0f;
    };
    static FoamBufferStats GetFoamBufferStats();
    static void ResetFoamBuffer();

    struct WaterDebugSettings {
        uint32_t ActiveModes = 0;
        float WaveAmpScale = 1.0f;
        float WaveLambda = 1.0f;
        bool IsModeActive(WaterDebugMode mode) const {
            return (ActiveModes & static_cast<uint32_t>(mode)) != 0;
        }
        void ToggleMode(WaterDebugMode mode) {
            ActiveModes ^= static_cast<uint32_t>(mode);
        }
    };
    struct WaterFFTSettings {
        glm::vec3 WindSpeed = glm::vec3(15.0f, 7.0f, 3.0f);
        glm::vec3 AmpMultiplier = glm::vec3(1.0f);
        float GlobalAmplitude = 1.0f;
        float Choppiness = 1.0f;
        glm::vec3 CascadeLengths = glm::vec3(200.0f, 43.0f, 9.0f);
        glm::vec3 CascadeAmplitudeScales = glm::vec3(45000.0f, 85000.0f, 55000.0f);
        glm::vec2 WindDirection = glm::vec2(1.0f, 1.0f);
        glm::vec3 CascadeAngleOffsetsDeg = glm::vec3(0.0f, 18.0f, -25.0f);
        int BaseSeed = 42;
    };
    static void SetFFTSettings(const WaterFFTSettings& settings);
    static const WaterFFTSettings& GetFFTSettings() { return s_FFTSettings; }
    static void RegenerateSpectrum(size_t cascadeIndex);
    static void RegenerateAllSpectra();

    static WaterDebugSettings s_DebugSettings;
    static void SetDebugSettings(const WaterDebugSettings& settings) { s_DebugSettings = settings; }
    static const WaterDebugSettings& GetDebugSettings() { return s_DebugSettings; }

    static std::shared_ptr<class ShaderStorageBuffer> GetWaterRegistrySSBO() { return s_WaterRegistrySSBO; }
    static uint32_t GetWaterBodyCount();

private:
    static WaterFFTSettings s_FFTSettings;
    static float s_Time;
    static float s_LastDeltaTime;
    static float s_GlobalFoamDecayRate;

    // Water Body Registry
    static std::shared_ptr<class ShaderStorageBuffer> s_WaterRegistrySSBO;
    static std::vector<struct WaterBodyGPUData> s_GPUDataCache;
    static uint32_t s_NextBodyIndex;

    // GPU Quadtree configuration
    static constexpr uint32_t kMaxQuadtreeNodes = 65536;

    // FFT Configuration
    static int s_FFTSize;
    static WaterScalabilitySettings s_ScalabilitySettings;
    static bool s_ScalabilityDirty;
    static float s_OceanLength;
    static float s_LoopDuration;

    struct FFTCascade {
        float Length;
        float AmplitudeScale;
        float WindSpeed;
        uint32_t H0TexID;
        uint32_t H0MinusTexID;
        uint32_t HktDispTexID;
        uint32_t HktDerivTexID;
        uint32_t DispPingTexID;
        uint32_t DispPongTexID;
        uint32_t PrevDispTexID;
        uint32_t DerivPingTexID;
        uint32_t DerivPongTexID;
        bool PrevDispValid = false;
    };
    static std::vector<FFTCascade> s_Cascades;

    static std::shared_ptr<class Shader> s_SpectrumInitShader;
    static std::shared_ptr<class Shader> s_SpectrumUpdateShader;
    static std::shared_ptr<class Shader> s_FFTSharedHorizShader;
    static std::shared_ptr<class Shader> s_FFTSharedVertShader;
    static std::shared_ptr<class Shader> s_FFTDownsampleShader;

    // Phase 1.4: WaterField
    static uint32_t s_WaterFieldTexture;
    struct WaterDirtyRegion {
        glm::vec2 MinXZ;
        glm::vec2 MaxXZ;
    };
    static std::vector<WaterDirtyRegion> s_DirtyRegions;
    static glm::vec2 s_WaterFieldGridOrigin;
    static glm::ivec2 s_WaterFieldTexOffset;
    
    static void MarkRegionDirty(const glm::vec2& minXZ, const glm::vec2& maxXZ) {
        // MED-04: Deduplicate and merge intersecting/adjacent bounding boxes
        for (auto& r : s_DirtyRegions) {
            // Check for intersection or adjacency
            if (minXZ.x <= r.MaxXZ.x && maxXZ.x >= r.MinXZ.x &&
                minXZ.y <= r.MaxXZ.y && maxXZ.y >= r.MinXZ.y) {
                // Merge bounding boxes
                r.MinXZ = glm::min(r.MinXZ, minXZ);
                r.MaxXZ = glm::max(r.MaxXZ, maxXZ);
                return;
            }
        }
        s_DirtyRegions.push_back({minXZ, maxXZ});
    }
    static void MarkBodyDirty(const WaterBodyComponent& body, const glm::vec3& position) {
        glm::vec2 minXZ(position.x + body.LocalBoundsMin.x, position.z + body.LocalBoundsMin.z);
        glm::vec2 maxXZ(position.x + body.LocalBoundsMax.x, position.z + body.LocalBoundsMax.z);
        MarkRegionDirty(minXZ, maxXZ);
    }

    static std::shared_ptr<class Shader> s_WaterFieldComputeShader;
    static void RefreshWaterField(const Camera* camera, bool forceFullUpdate = false);

    // Foam Accumulation
    static uint32_t s_FoamBufferA;
    static uint32_t s_FoamBufferB;
    static std::shared_ptr<class Shader> s_FoamComputeShader;
    static std::shared_ptr<class Shader> s_OceanPointQueryShader;
    static uint32_t s_ShadowSampler;
    static glm::vec2 s_PrevCameraXZ;
    static bool s_FoamInitialized;
    static float s_FoamAccumulatedDt;
    static int s_FoamFrameCounter;

    // Phase 5: Underwater 3-Pass Compute & Low-Res Volumetric Buffers
    static std::shared_ptr<class Shader> s_UnderwaterProbeShader;
    static std::shared_ptr<class Shader> s_UnderwaterVolumetricShader;
    static std::shared_ptr<class Shader> s_UnderwaterCompositeShader;
    static std::shared_ptr<class ShaderStorageBuffer> s_UnderwaterProbeSSBO;
    static uint32_t s_VolScatterTex;
    static uint32_t s_VolTransTex;
    static int s_VolTexWidth;
    static int s_VolTexHeight;
    static void EnsureUnderwaterVolumetricTextures(int lowW, int lowH);

    // Phase 3.1: GPU-driven tiles
    static std::shared_ptr<class Mesh> s_BaseTileMesh;
    static std::shared_ptr<class Shader> s_ResetQuadtreeShader;
    static std::shared_ptr<class Shader> s_CullAndLODShader;
    static std::shared_ptr<class Shader> s_PrepareDispatchShader;
    static uint32_t s_DispatchArgsBuffer;

    static constexpr int kRippleNormalMapSize = 512;
    static uint32_t s_RippleNormalMap;
    static std::shared_ptr<class Shader> s_GenerateRippleMapShader;
    static std::shared_ptr<class Shader> s_GenerateRippleMipmapShader;
    static void InitRippleNormalMap();

    // Phase 5: Precomputed Seamless Caustics LUT (512x512 RG16F)
    static constexpr int kCausticsLUTSize = 512;
    static uint32_t s_CausticsLUT;
    static std::shared_ptr<class Shader> s_GenerateCausticsLUTShader;
    static void InitCausticsLUT();

    // Phase 3: Half-resolution Hi-Z SSR
    static std::shared_ptr<class Shader> s_WaterSSRShader;
    static std::shared_ptr<class Shader> s_WaterSSRCompositeShader;

    // Phase 4: Modular Water.frag shader variants
    enum class WaterShaderVariant : size_t {
        OceanAboveWater = 0,
        OceanUnderwater,
        Lake,
        River,
        Waterfall,
        WaterDebug,
        Count
    };
    static constexpr size_t kWaterShaderVariantCount = static_cast<size_t>(WaterShaderVariant::Count);
    static std::array<std::shared_ptr<class Shader>, kWaterShaderVariantCount> s_WaterVariants;
    static void InitWaterShaderVariants();
    static std::shared_ptr<class Shader> SelectWaterShaderVariant(WaterBodyType bodyType, bool isCameraNearOrBelowWater);
};

} // namespace HuntEngine
