#pragma once
#include <tuple>
#include <glm/glm.hpp>
#include <vector>
#include <memory>
#include <string>

namespace HuntEngine {

enum class WaterBodyType : int32_t { Ocean = 0, Lake = 1, River = 2, Waterfall = 5 };

struct WaterBodyComponent {
    uint32_t BodyIndex = 0; // Assigned by WaterSystem
    WaterBodyType Type = WaterBodyType::Ocean;
    int32_t Priority = 0;
    float SurfaceZ = 0.0f;
    float WaveDepthFalloff = 50.0f;
    float UniformDepth = -1.0f;
    float Transparency = 0.35f;

    // Architectural flags
    bool UsesInfiniteFoamBuffer = true;
    bool GenerateSeabed = false;
    float SeabedDepth = -2.0f;
    static constexpr float kDefaultFoamDecayRate = 0.9923f;
    float LocalFoamDecayRate = kDefaultFoamDecayRate;
    
    // Bounds for localized bodies (Lakes, Rivers)
    glm::vec3 LocalBoundsMin = glm::vec3(-1000.0f, -1000.0f, -1000.0f);
    glm::vec3 LocalBoundsMax = glm::vec3(1000.0f, 1000.0f, 1000.0f);
    glm::vec3 PrevWorldBoundsMin = glm::vec3(0.0f);
    glm::vec3 PrevWorldBoundsMax = glm::vec3(0.0f);

    // Phase 3.1: GPU-Driven Quadtree buffers
    uint32_t NodeBufferA = 0;
    uint32_t NodeBufferB = 0;
    uint32_t InstanceBuffer = 0;
    uint32_t IndirectDrawBuffer = 0;
    bool IsQuadTreeInitialized = false;
    std::shared_ptr<void> ResourceLifetime;
};

struct WaterSurfaceComponent {
    std::shared_ptr<class Mesh> MeshData = nullptr;
    std::shared_ptr<class Material> MaterialData = nullptr;

    // Optical & Foam parameters
    // TransmittanceColor: surviving light spectrum after traveling through water.
    // Hue dictates which channels get absorbed first. Ratios between channels matter;
    // normalized automatically in shader. Realistic pure-water default: (0.3, 0.8, 0.95).
    glm::vec4 TransmittanceColor = glm::vec4(0.3f, 0.8f, 0.95f, 1.0f);

    // ScatterColor: the albedo of light scattered back toward the camera in deep water.
    // Realistic ocean default: (0.0, 0.15, 0.3).
    glm::vec4 ScatterColor = glm::vec4(0.0f, 0.15f, 0.3f, 1.0f);

    glm::vec2 NormalDriftA = glm::vec2(0.03f, 0.02f);
    glm::vec2 NormalDriftB = glm::vec2(-0.02f, 0.04f);
    glm::vec2 ShoreFoamDrift = glm::vec2(0.015f, 0.015f);
    glm::vec2 CausticDrift = glm::vec2(0.02f, 0.015f);
    float DepthExtinctionCoeff = 0.35f;
    float NormalTilingA = 0.08f;
    float NormalTilingB = 0.16f;
    float ShoreFoamDistance = 0.8f;
    float ShoreFoamIntensity = 1.0f;
    float ShoreFoamTiling = 0.2f;
    float CrestFoamThreshold = 0.25f;
    float CrestFoamIntensity = 0.7f;
    float CrestFoamFalloff = 0.15f;
    float NormalStrength = 0.75f;
    float CausticIntensity = 0.5f;
    float CausticTiling = 0.2f;
    float CausticDepthFade = 10.0f;
    float ShoreFoamInjectionRate = 0.1f;
    float FoamViewDistanceFade = 220.0f;
    uint32_t FlowMapTextureID = 0;

    // Surface shading & refraction parameters
    float RefractionStrength = 0.22f;
    float SurfaceRoughness = 0.028f;
    float NormalFadeDist = 300.0f;
    float FarRoughness = 0.085f;
    float SunIrradianceScale = 14.0f;
    float DistanceFogDensity = 0.0022f;

    // Underwater post-process optical parameters
    float UnderwaterFogDensity = 0.05f;
    glm::vec3 UnderwaterTint = glm::vec3(0.01f, 0.22f, 0.32f);
    glm::vec3 UnderwaterScatteringColor = glm::vec3(0.02f, 0.22f, 0.35f);
    glm::vec3 UnderwaterExtinctionColor = glm::vec3(0.3f, 0.1f, 0.02f);
};

struct GerstnerWave {
    glm::vec2 Direction = glm::vec2(1.0f, 0.0f);
    float Wavelength = 120.0f;
    float Amplitude = 1.0f;
    float Steepness = 0.35f;
};

struct WaveProfileComponent {
    int32_t ActiveGerstnerCount = 4;
    bool UseGlobalFFT = true;
    glm::vec4 FFTBlend = glm::vec4(100.0f, 350.0f, 1.0f, 0.0f); // startDist, endDist, ampScale, unused
    std::vector<GerstnerWave> Waves = {
        GerstnerWave{ glm::vec2( 0.80f,  0.60f), 120.0f, 1.15f, 0.35f },
        GerstnerWave{ glm::vec2(-0.50f,  0.86f),  72.0f, 0.70f, 0.30f },
        GerstnerWave{ glm::vec2( 0.25f, -0.97f),  45.0f, 0.42f, 0.25f },
        GerstnerWave{ glm::vec2(-0.92f, -0.39f),  28.0f, 0.22f, 0.20f }
    };
};

struct WaterPresets {
        static std::tuple<WaterBodyComponent, WaterSurfaceComponent, WaveProfileComponent> CreateOceanPreset() {
        return { WaterBodyComponent{ .Type = WaterBodyType::Ocean }, WaterSurfaceComponent{}, WaveProfileComponent{} };
    }
    static std::tuple<WaterBodyComponent, WaterSurfaceComponent, WaveProfileComponent> CreateLakePreset() {
        WaterBodyComponent b;
        b.Type = WaterBodyType::Lake;
        WaterSurfaceComponent w;
        w.TransmittanceColor = glm::vec4(0.5f, 0.9f, 0.6f, 1.0f);
        w.ScatterColor = glm::vec4(0.02f, 0.12f, 0.06f, 1.0f);
        w.ShoreFoamIntensity = 0.0f;
        w.CrestFoamIntensity = 0.0f;
        w.NormalTilingA = 0.15f;
        w.NormalDriftA = glm::vec2(0.005f, 0.005f);
        w.DepthExtinctionCoeff = 0.8f;
        WaveProfileComponent p;
        p.ActiveGerstnerCount = 1;
        p.UseGlobalFFT = false;
        // BUG FIX: was push_back → waves at [1], but only [0] is evaluated when count=1
        p.Waves[0] = {glm::vec2(1.0f, 0.5f), 10.0f, 0.2f, 0.1f};
        return { b, w, p };
    }

    static std::tuple<WaterBodyComponent, WaterSurfaceComponent, WaveProfileComponent> CreateRiverPreset() {
        WaterBodyComponent b;
        b.Type = WaterBodyType::River;
        WaterSurfaceComponent w;
        w.TransmittanceColor = glm::vec4(0.4f, 0.85f, 0.7f, 1.0f);
        w.ScatterColor = glm::vec4(0.02f, 0.15f, 0.1f, 1.0f);
        w.ShoreFoamIntensity = 0.5f;
        w.CrestFoamIntensity = 0.2f;
        w.NormalDriftA = glm::vec2(0.0f, 0.1f);
        w.NormalDriftB = glm::vec2(0.0f, 0.12f);
        WaveProfileComponent p;
        p.ActiveGerstnerCount = 0;
        p.UseGlobalFFT = false;
        return { b, w, p };
    }
};

struct BuoyancyComponent {
    float Mass = 100.0f;
    float Volume = 0.2f; // m^3
    float Drag = 5.0f;
    glm::vec3 Velocity = glm::vec3(0.0f);
    std::vector<glm::vec3> ProbePoints = { glm::vec3(0.0f) };

    float WaterDensity = 1000.0f; // Fluid density in kg/m^3 (freshwater = 1000)
    float LinearDrag = 0.8f;      // Jolt buoyancy linear drag
    float AngularDrag = 0.4f;     // Jolt buoyancy angular drag
};

struct RiverSplinePoint {
    glm::vec3 Position;
    float Width;
    float Depth;
    float FlowSpeed;
};

struct RiverSplineComponent {
    std::vector<RiverSplinePoint> Points;
    float BankFalloff = 0.45f;
    bool IsWaterfall = false;
};

struct WaterfallComponent {
    float Width = 10.0f;
    float DropHeight = 20.0f;
    float FlowSpeed = 10.0f;
    float FoamIntensity = 1.0f;
    float Turbulence = 0.2f;
    uint32_t BaseMistEmitterEntityID = 0; // Missing: WaterSystem::CreateWaterfall / Update does not spawn or drive a mist ParticleEmitterComponent entity yet
};

}


/*
  ### 1. WaterPresets Status                                                                                                                                                                                                              
                                                                                                                                                                                                                                          
   Preset                  │ Status                 │ Details
  ─────────────────────────┼────────────────────────┼─────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
   CreateOceanPreset()     │ ✅ Fully Integrated    │ Uses GPU QuadTree tiles, FFT simulation cascades, Gerstner swell fallback, and global infinite foam.
   CreateLakePreset()      │ ⚠️ Integrated with Bug │ Properties are wired, but there is a logic bug: p.Waves is initialized with a default 120m ocean wave. Calling p.Waves.push_back(...) puts the 10m lake wave at index 1. Because
                           │                        │ p.ActiveGerstnerCount = 1, only index 0 (the 120m ocean swell) runs on the lake. Fix: p.Waves[0] = ... instead of push_back.
   CreateCalmSwampPreset() │ ✅ Fully Integrated    │ Flat lake with ActiveGerstnerCount = 0 and UseGlobalFFT = false. Shaded purely via procedural micro-normals.
   CreateRiverPreset()     │ ✅ Fully Integrated    │ Direct river mesh with scrolling normal drift along the flow axis and bank transparency falloff.
  ──────                                                                                                                                                                                                                                  
  ### 2. WaterBodyType Enum                                                                                                                                                                                                               
                                                                                                                                                                                                                                          
   Value                                                                       │ Status                                                                      │ Notes
  ─────────────────────────────────────────────────────────────────────────────┼─────────────────────────────────────────────────────────────────────────────┼────────────────────────────────────────────────────────────────────────────
   Ocean = 0                                                                   │ ✅ Integrated                                                               │ Handled in Water.vert / WaterSystem.cpp (GPU QuadTree).
   Lake = 1                                                                    │ ✅ Integrated                                                               │ Handled as direct mesh.
   River = 2                                                                   │ ✅ Integrated                                                               │ Handled as direct mesh + flow mapping.
   Waterfall = 5                                                               │ ✅ Integrated                                                               │ Handled as direct mesh + vertex turbulence + impact foam.
   Stream = 3                                                                  │ ❌ NOT INTEGRATED                                                           │ Not referenced in any shader or engine system.
   Custom = 4                                                                  │ ❌ NOT INTEGRATED                                                           │ Not referenced in any shader or engine system.
  ──────                                                                                                                                                                                                                                  
  ### 3. WaterBodyComponent                                                                                                                                                                                                               
                                                                                                                                                                                                                                          
   Property                                                                    │ Status                                                                      │ Implementation Details
  ─────────────────────────────────────────────────────────────────────────────┼─────────────────────────────────────────────────────────────────────────────┼────────────────────────────────────────────────────────────────────────────
   BodyIndex, Type, Priority                                                   │ ✅ Integrated                                                               │ Used for SSBO indexing, shaders, and WaterField priority.
   SurfaceZ, WaveDepthFalloff, UniformDepth                                    │ ✅ Integrated                                                               │ Sent to GPU via DepthParams (y, z, w).
   IsTransparent                                                               │ ✅ Integrated                                                               │ Sets Material::SetTransparent().
   UsesInfiniteFoamBuffer                                                      │ ✅ Integrated                                                               │ Determines whether global toroidal foam compute runs.
   GenerateSeabed, SeabedDepth                                                 │ ✅ Integrated                                                               │ Spawns a physical seabed mesh below the water plane.
   LocalBoundsMin/Max, PrevWorldBoundsMin/Max                                  │ ✅ Integrated                                                               │ Used for WaterField dirty-region tracking and culling.
   QuadTree Buffers (NodeBufferA/B, etc.)                                      │ ✅ Integrated                                                               │ Used for GPU compute culling and LOD selection.
   LocalFoamTextureA                                                           │ ❌ NOT INTEGRATED                                                           │ Declared in header only; never referenced in engine/shaders.
   LocalFoamTextureB                                                           │ ❌ NOT INTEGRATED                                                           │ Declared in header only; never referenced in engine/shaders.
   LocalFoamSize                                                               │ ❌ NOT INTEGRATED                                                           │ Declared in header only; never referenced in engine/shaders.
   LocalFoamDecayRate                                                          │ ❌ NOT INTEGRATED                                                           │ Declared in header only; never referenced in engine/shaders.
  ──────
  ### 4. WaterSurfaceComponent
  
  All 23 optical, foam, and normal properties are ✅ Fully Integrated into the shaders and compute pipeline:
  
   Property                                                                                                           │ GPU / Shader Destination
  ────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┼───────────────────────────────────────────────────────────────────────────────────────────────────────────────────
   ShallowColor, DeepColor                                                                                            │ data.ShallowColor, data.DeepColor (Water.frag)
   NormalDriftA, NormalDriftB                                                                                         │ FlowParams.xy, FlowParams.zw (Water.frag)
   ShoreFoamDrift, ShoreFoamTiling                                                                                    │ ShoreFoamParams.xy, ShoreFoamParams.z (Water.frag)
   ShoreFoamDistance, ShoreFoamIntensity                                                                              │ FoamParams.w, ShoreFoamParams.w (Water.frag)
   DepthExtinctionCoeff                                                                                               │ DepthParams.x (Water.frag)
   NormalTilingA, NormalTilingB, NormalStrength                                                                       │ NormalParams.x, NormalParams.y, NormalParams.z (Water.frag)
   CrestFoamThreshold, Intensity, Falloff                                                                             │ FoamParams.x, FoamParams.y, FoamParams.z (Water.frag)
   CausticDrift, CausticTiling, CausticDepthFade                                                                      │ CausticParams.xy, CausticParams.z, CausticParams.w (Water.frag)
   CausticIntensity                                                                                                   │ FFTBlend.w (Water.frag)
   FoamViewDistanceFade                                                                                               │ NormalParams.w (Water.frag)
   ShoreFoamInjectionRate                                                                                             │ Uniform u_ShoreFoamInjectionRate (FoamCompute.glsl)
   FlowMapTextureID                                                                                                   │ Bound to texture unit 8 (Water.frag)
  ──────
  ### 5. Other Components
  
  #### WaveProfileComponent & GerstnerWave
  
  • ✅ Integrated: ActiveGerstnerCount, UseGlobalFFT, FFTBlend, and Waves (up to 8 waves evaluated in Water.vert and Water.frag).
  
  #### BuoyancyComponent
  
  • ✅ Integrated: Handled in Scene.cpp:83–115. Samples surface height via WaterSystem::GetHeightAt() for every probe point and computes buoyant force, drag, gravity, and velocities.
  
  #### RiverSplineComponent & RiverSplinePoint
  
  • ✅ Points: Integrated in GenerateRiverMesh.cpp and GenerateRiverFlowMap.
  • ❌ BankFalloff: NOT INTEGRATED. The bank fade in Water.frag:694 is hardcoded to 0.45 (smoothstep(0.45, 0.5, abs(v_FlowUV.x))).
  • ❌ IsWaterfall: NOT INTEGRATED. Field exists but is never checked.
  
  #### WaterfallComponent
  
  • ✅ Width, DropHeight: Integrated into GenerateWaterfallMesh().
  • ✅ FlowSpeed: Integrated into vertex colors (vert.Color.r), driving UV animation in Water.vert.
  • ❌ FoamIntensity: NOT INTEGRATED. Not sent to GPU or material.
  • ❌ Turbulence: NOT INTEGRATED. Hardcoded to 0.2 in Water.vert:267:
    float turbulence = sin(a_Position.x * 5.0 + u_Time * 5.0) * cos(a_Position.y * 3.0 - u_Time * 10.0) * 0.2;
  
  • ❌ BaseMistEmitterEntityID: NOT INTEGRATED. Particle/mist system hook is unused.
  ──────
  ### Summary Checklist of Missing Items to Hook Up
  
  1. CreateLakePreset() bug: Replace .push_back(...) with p.Waves[0] = { ... } so the 10m lake wave is actually evaluated instead of the 120m ocean swell.
  2. Local Foam Buffer: LocalFoamTextureA/B, LocalFoamSize, LocalFoamDecayRate are unused (only the global infinite foam system is active).
  3. BankFalloff: Hardcoded to 0.45 in Water.frag.
  4. Waterfall Params: Turbulence (hardcoded to 0.2), FoamIntensity, and BaseMistEmitterEntityID are not connected.
  5. Body Types: Stream (3) and Custom (4) have no handling.

*/