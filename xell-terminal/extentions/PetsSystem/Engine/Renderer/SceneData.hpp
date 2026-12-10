#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <cstddef>

namespace HuntEngine {

// Scalar values (like enabled state or attenuation factors) are packed into the components
// to maintain strict std140 / std430 alignment.

struct MaterialData {
    alignas(16) glm::vec4 albedo; // xyz = color, w = unused
    
    // x = metallic, y = roughness, z = hasAlbedoMap, w = hasMetallicRoughnessMap
    alignas(16) glm::vec4 params;
    
    // x = hasNormalMap, y = hasAOMap, z = normalScale, w = aoValue
    alignas(16) glm::vec4 params2;
    
    // Bindless Handles (uint64_t is 8-byte aligned)
    alignas(8) uint64_t albedoMap;
    alignas(8) uint64_t metallicRoughnessMap;
    alignas(8) uint64_t normalMap;
    alignas(8) uint64_t aoMap;
    
    // Fallback: Texture Array Layer Indices and UV Scales
    // x = albedoLayer, y = metallicRoughnessLayer, z = normalLayer, w = aoLayer
    alignas(16) glm::ivec4 fallbackIndices;
    alignas(16) glm::vec4 uvScale;  // x,y = albedo scale, z,w = metallicRoughness scale
    alignas(16) glm::vec4 uvScale2; // x,y = normal scale, z,w = ao scale
};
static_assert(sizeof(MaterialData) == 128, "MaterialData size must be a multiple of 16 bytes");

struct DirectionalLightData {
    alignas(16) glm::vec4 direction; // xyz = direction, w = enabled (1.0 = true, 0.0 = false)
    alignas(16) glm::vec4 ambient;
    alignas(16) glm::vec4 diffuse;
    alignas(16) glm::vec4 specular;
};
static_assert(sizeof(DirectionalLightData) == 64, "DirectionalLightData size must be a multiple of 16 bytes");

struct PointLightData {
    alignas(16) glm::vec4 position; // xyz = position, w = enabled (1.0 = true, 0.0 = false)
    alignas(16) glm::vec4 ambient;
    alignas(16) glm::vec4 diffuse;
    alignas(16) glm::vec4 specular;
    alignas(16) glm::vec4 attenuation; // x = constant, y = linear, z = quadratic, w = unused
    alignas(16) glm::vec4 shadowParams; // x = castsShadows, y = shadowIndex, z = farPlane, w = unused
};
static_assert(sizeof(PointLightData) == 96, "PointLightData size must be a multiple of 16 bytes");

struct SpotLightData {
    alignas(16) glm::vec4 position; // xyz = position, w = enabled (1.0 = true, 0.0 = false)
    alignas(16) glm::vec4 direction; // xyz = direction, w = unused
    alignas(16) glm::vec4 ambient;
    alignas(16) glm::vec4 diffuse;
    alignas(16) glm::vec4 specular;
    alignas(16) glm::vec4 attenuation; // x = constant, y = linear, z = quadratic, w = unused
    alignas(16) glm::vec4 cutoffs; // x = cutOff (cos), y = outerCutOff (cos), z = unused, w = unused
    alignas(16) glm::mat4 lightSpaceMatrix;
    alignas(16) glm::vec4 shadowParams; // x = castsShadows, y = shadowIndex, z = unused, w = unused
};
static_assert(sizeof(SpotLightData) == 192, "SpotLightData size must be a multiple of 16 bytes");

// Bound to Binding 0 (Uniform Buffer)
struct CameraEnvData {
    alignas(16) glm::mat4 ViewProjection;
    alignas(16) glm::mat4 PrevViewProjection;
    alignas(16) glm::mat4 UnjitteredViewProjection;
    alignas(16) glm::mat4 UnjitteredViewProjectionInverse;
    alignas(16) glm::mat4 UnjitteredRotOnlyViewProjInverse;
    alignas(16) glm::mat4 PrevRotOnlyViewProj;
    alignas(16) glm::vec4 Jitter; // xy = jitter, zw = unused
    
    alignas(16) glm::vec4 ViewPosition; // xyz = position, w = unused
    
    alignas(16) glm::ivec4 LightCounts; // x = point, y = spot
    
    DirectionalLightData dirLight;
    
    alignas(16) glm::vec4 EnvironmentParams; // x = Wetness, y = LightningFlash, z = unused, w = unused
    alignas(16) glm::vec4 WindDirection;     // xyz = direction, w = strength

    alignas(16) glm::mat4 LightSpaceMatrices[4];
    alignas(16) glm::vec4 CascadeDistances;
    alignas(16) glm::ivec4 ShadowParams; // x = enabled, y = numCascades, z = resolution, w = padding
};
static_assert(sizeof(CameraEnvData) == 816, "CameraEnvData size mismatch! Check alignment and padding.");

// Bound to Binding 3 (Shader Storage Buffer)
struct InstanceData {
    alignas(16) glm::mat4 ModelMatrix;
    alignas(16) glm::mat4 PrevModelMatrix;
    alignas(16) glm::mat4 NormalMatrix; // Sent as mat4 to ensure std430 alignment, cast to mat3 in shader
    uint32_t MaterialIndex;
    uint32_t Padding[3]; // Pad to 16 bytes
};
static_assert(sizeof(InstanceData) == 208, "InstanceData size mismatch! Check alignment and padding.");

// Binding index for the per-water-body Uniform Buffer — single source of truth used by both C++ and GLSL
constexpr uint32_t WATER_BODY_UBO_BINDING = 4;

// Mirrors layout(std140, binding=4) uniform WaterBodyData in Water.frag EXACTLY.
constexpr uint32_t WATER_REGISTRY_SSBO_BINDING = 9;

struct alignas(16) WaterBodyGPUData {
    glm::vec4 TransmittanceColor;     // xyz = surviving light spectrum, w = unused
    glm::vec4 ScatterColor;        // xyz = deep water albedo, w = unused
    glm::vec4 FoamParams;          // x = crestThreshold, y = intensity, z = falloff, w = shoreDistance
    glm::vec4 NormalParams;        // x = tilingA, y = tilingB, z = strength, w = unused
    glm::vec4 FlowParams;          // xy = driftA, zw = driftB
    glm::vec4 ShoreFoamParams;     // xy = drift, z = tiling, w = intensity
    glm::vec4 CausticParams;       // xy = drift, z = tiling, w = depthFade
    glm::vec4 DepthParams;         // x = extinctionCoeff, y = waveDepthFalloff, z = uniformDepth, w = surfaceZ
    glm::vec4 GerstnerDir[8];      // xy = dir, z = wavelength, w = amplitude
    glm::vec4 GerstnerSteep[8];    // [i].x = steepness; [0].y = Transparency; [0].z = RefractionStrength; [0].w = SurfaceRoughness; [1].y = SunIrradianceScale; [1].z = DistanceFogDensity; [1].w = UnderwaterFogDensity; [2].yzw = UnderwaterTint; [3].yzw = UnderwaterScatteringColor; [4].yzw = UnderwaterExtinctionColor
    glm::vec4 FFTBlend;            // x = startDist, y = endDist, z = amplitudeScale, w = unused
    glm::vec4 BoundsXZ;            // xy = minXZ, zw = maxXZ
    glm::ivec4 BodyMeta;           // x = type, y = priority, z = activeGerstnerCount, w = useFFT
};
static_assert(sizeof(WaterBodyGPUData) == 432, "WaterBodyGPUData layout mismatch!");
static_assert(offsetof(WaterBodyGPUData, TransmittanceColor) == 0, "TransmittanceColor offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, ScatterColor) == 16, "ScatterColor offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, FoamParams) == 32, "FoamParams offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, NormalParams) == 48, "NormalParams offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, FlowParams) == 64, "FlowParams offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, ShoreFoamParams) == 80, "ShoreFoamParams offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, CausticParams) == 96, "CausticParams offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, DepthParams) == 112, "DepthParams offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, GerstnerDir) == 128, "GerstnerDir offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, GerstnerSteep) == 256, "GerstnerSteep offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, FFTBlend) == 384, "FFTBlend offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, BoundsXZ) == 400, "BoundsXZ offset mismatch!");
static_assert(offsetof(WaterBodyGPUData, BodyMeta) == 416, "BodyMeta offset mismatch!");

} // namespace HuntEngine
