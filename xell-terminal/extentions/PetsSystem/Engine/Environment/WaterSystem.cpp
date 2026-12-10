#include <glad/glad.h>
#include "WaterSystem.hpp"
#include <chrono>
#include "Shaders/Shader.hpp"
#include "Camera/Camera.hpp"
#include "Object/Scene.hpp"
#include "Object/GameObject.hpp"
#include "Object/WaterComponents.hpp"
#include "Object/Components.hpp"
#include "Resource/ResourceManager.hpp"
#include "Renderer/SceneData.hpp"
#include "Renderer/UniformBuffer.hpp"
#include "Renderer/Renderer.hpp"
#include "Mesh/Mesh.hpp"
#include "Mesh/Generators/MeshGenerators.hpp"
#include <algorithm>
#include <complex>
#include <random>
#include <cmath>
#include <iostream>
#include <unordered_map>

namespace HuntEngine {


float WaterSystem::s_Time = 0.0f;
float WaterSystem::s_LastDeltaTime = 0.0166f;
static double s_SimTime = 0.0;
float WaterSystem::s_GlobalFoamDecayRate = WaterBodyComponent::kDefaultFoamDecayRate;
float WaterSystem::s_OceanLength = 200.0f;
float WaterSystem::s_LoopDuration = 200.0f;

void WaterSystem::SetTime(float t) {
    s_SimTime = (double)t;
    if (s_LoopDuration > 0.0f) {
        s_SimTime = std::fmod(s_SimTime, (double)s_LoopDuration);
        if (s_SimTime < 0.0) s_SimTime += (double)s_LoopDuration;
    }
    s_Time = static_cast<float>(s_SimTime);
}

void WaterSystem::SetLoopDuration(float duration) {
    if (duration <= 0.0f) return;
    if (std::abs(s_LoopDuration - duration) > 1e-4f) {
        s_LoopDuration = duration;
        if (s_SimTime >= (double)s_LoopDuration) {
            s_SimTime = std::fmod(s_SimTime, (double)s_LoopDuration);
            s_Time = static_cast<float>(s_SimTime);
        }
        RegenerateAllSpectra();
    }
}

int WaterSystem::s_FFTSize = 256;
WaterScalabilitySettings WaterSystem::s_ScalabilitySettings;
bool WaterSystem::s_ScalabilityDirty = false;
static bool s_WaterPerfEnabled = false;
static WaterSystem::WaterPerfTimings s_LastWaterTimings{};

void WaterSystem::SetPerfProfiling(bool enabled) { s_WaterPerfEnabled = enabled; }
WaterSystem::WaterPerfTimings WaterSystem::GetLastWaterPerfTimings() { return s_LastWaterTimings; }

WaterScalabilitySettings WaterScalabilitySettings::FromQualityLevel(WaterQualityLevel level) {
    WaterScalabilitySettings s;
    s.QualityLevel = level;
    switch (level) {
        case WaterQualityLevel::Low:
            s.MaxQuadtreeDepth = 5;
            s.TileLODBias = 1.5f;
            s.FFTResolution = 64;
            s.FFTCascadeCount = 1;
            s.MaxDirtyRegionsPerFrame = 1;
            s.WaterFieldResolution = 512;
            s.WaterFieldExtent = 256.0f;
            s.EnableSSR = false;
            s.SSRMaxSteps = 0;
            s.SSRMaxDistance = 150.0f;
            s.EnableFoam = false;
            s.FoamBufferResolution = 256;
            s.FoamUpdateInterval = 1;
            s.EnableUnderwater = false;
            s.EnableWaterfallEffects = false;
            break;
        case WaterQualityLevel::Medium:
            s.MaxQuadtreeDepth = 6;
            s.TileLODBias = 1.2f;
            s.FFTResolution = 128;
            s.FFTCascadeCount = 2;
            s.MaxDirtyRegionsPerFrame = 2;
            s.WaterFieldResolution = 512;
            s.WaterFieldExtent = 384.0f;
            s.EnableSSR = true;
            s.SSRMaxSteps = 32;
            s.SSRMaxDistance = 250.0f;
            s.EnableFoam = true;
            s.FoamBufferResolution = 256;
            s.FoamUpdateInterval = 2;
            s.EnableUnderwater = true;
            s.EnableWaterfallEffects = true;
            break;
        case WaterQualityLevel::High:
            s.MaxQuadtreeDepth = 7;
            s.TileLODBias = 1.0f;
            s.FFTResolution = 256;
            s.FFTCascadeCount = 3;
            s.MaxDirtyRegionsPerFrame = 4;
            s.WaterFieldResolution = 512;
            s.WaterFieldExtent = 512.0f;
            s.EnableSSR = true;
            s.SSRMaxSteps = 64;
            s.SSRMaxDistance = 400.0f;
            s.EnableFoam = true;
            s.FoamBufferResolution = 512;
            s.FoamUpdateInterval = 2;
            s.EnableUnderwater = true;
            s.EnableVolumetricFog = true;
            s.VolumetricStepCount = 24;
            s.VolumetricQuality = 1;
            break;
        case WaterQualityLevel::Ultra:
            s.MaxQuadtreeDepth = 8;
            s.TileLODBias = 0.8f;
            s.FFTResolution = 512;
            s.FFTCascadeCount = 3;
            s.MaxDirtyRegionsPerFrame = 8;
            s.WaterFieldResolution = 2048;
            s.WaterFieldExtent = 512.0f;
            s.EnableSSR = true;
            s.SSRMaxSteps = 128;
            s.SSRMaxDistance = 600.0f;
            s.EnableFoam = true;
            s.FoamBufferResolution = 1024;
            s.FoamUpdateInterval = 1;
            s.EnableUnderwater = true;
            s.EnableVolumetricFog = true;
            s.VolumetricStepCount = 32;
            s.VolumetricQuality = 2;
            break;
    }
    return s;
}

void WaterSystem::SetScalabilitySettings(const WaterScalabilitySettings& settings) {
    if (s_ScalabilitySettings.FFTResolution != settings.FFTResolution || 
        s_ScalabilitySettings.FFTCascadeCount != settings.FFTCascadeCount || 
        s_ScalabilitySettings.WaterFieldResolution != settings.WaterFieldResolution ||
        s_ScalabilitySettings.FoamBufferResolution != settings.FoamBufferResolution) {
        s_ScalabilityDirty = true;
    }
    s_ScalabilitySettings = settings;
}

const WaterScalabilitySettings& WaterSystem::GetScalabilitySettings() {
    return s_ScalabilitySettings;
}

void WaterSystem::ApplyPendingScalabilityChanges() {
    if (!s_ScalabilityDirty) return;
    
    // In a real implementation, we would clean up the old GL textures here before reallocating.
    // Clean up FFT textures
    for (auto& cascade : s_Cascades) {
        glDeleteTextures(1, &cascade.H0TexID);
        glDeleteTextures(1, &cascade.H0MinusTexID);
        glDeleteTextures(1, &cascade.HktDispTexID);
        glDeleteTextures(1, &cascade.HktDerivTexID);
        glDeleteTextures(1, &cascade.DispPingTexID);
        glDeleteTextures(1, &cascade.DispPongTexID);
        if (cascade.PrevDispTexID) glDeleteTextures(1, &cascade.PrevDispTexID);
        glDeleteTextures(1, &cascade.DerivPingTexID);
        glDeleteTextures(1, &cascade.DerivPongTexID);
    }
    s_Cascades.clear();
    
    if (s_WaterFieldTexture != 0) {
        glDeleteTextures(1, &s_WaterFieldTexture);
        s_WaterFieldTexture = 0;
    }
    
    if (s_FoamBufferA != 0) {
        glDeleteTextures(1, &s_FoamBufferA);
        s_FoamBufferA = 0;
    }
    if (s_FoamBufferB != 0) {
        glDeleteTextures(1, &s_FoamBufferB);
        s_FoamBufferB = 0;
    }
    
    s_FFTSharedHorizShader.reset();
    s_FFTSharedVertShader.reset();

    Init(); // Re-initialize the expensive resources
    s_ScalabilityDirty = false;
}


std::vector<WaterSystem::FFTCascade> WaterSystem::s_Cascades;

uint32_t WaterSystem::s_FoamBufferA = 0;
uint32_t WaterSystem::s_FoamBufferB = 0;
std::shared_ptr<Shader> WaterSystem::s_FoamComputeShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_OceanPointQueryShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_WaterSSRShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_WaterSSRCompositeShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_UnderwaterProbeShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_UnderwaterVolumetricShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_UnderwaterCompositeShader = nullptr;
std::shared_ptr<ShaderStorageBuffer> WaterSystem::s_UnderwaterProbeSSBO = nullptr;
uint32_t WaterSystem::s_VolScatterTex = 0;
uint32_t WaterSystem::s_VolTransTex = 0;
int WaterSystem::s_VolTexWidth = 0;
int WaterSystem::s_VolTexHeight = 0;
std::array<std::shared_ptr<Shader>, WaterSystem::kWaterShaderVariantCount> WaterSystem::s_WaterVariants{};
uint32_t WaterSystem::s_ShadowSampler = 0;
glm::vec2 WaterSystem::s_PrevCameraXZ = glm::vec2(0.0f);
bool WaterSystem::s_FoamInitialized = false;
float WaterSystem::s_FoamAccumulatedDt = 0.0f;
int WaterSystem::s_FoamFrameCounter = 0;

std::shared_ptr<ShaderStorageBuffer> WaterSystem::s_WaterRegistrySSBO = nullptr;
std::vector<WaterBodyGPUData> WaterSystem::s_GPUDataCache;
uint32_t WaterSystem::s_NextBodyIndex = 0;

uint32_t WaterSystem::GetWaterBodyCount() {
    return static_cast<uint32_t>(s_GPUDataCache.size());
}

uint32_t WaterSystem::s_WaterFieldTexture = 0;
std::vector<WaterSystem::WaterDirtyRegion> WaterSystem::s_DirtyRegions;
glm::vec2 WaterSystem::s_WaterFieldGridOrigin = glm::vec2(0.0f);
glm::ivec2 WaterSystem::s_WaterFieldTexOffset = glm::ivec2(0);

std::shared_ptr<Shader> WaterSystem::s_WaterFieldComputeShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_SpectrumInitShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_SpectrumUpdateShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_FFTSharedHorizShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_FFTSharedVertShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_FFTDownsampleShader = nullptr;
WaterSystem::WaterDebugSettings WaterSystem::s_DebugSettings;
WaterSystem::WaterFFTSettings WaterSystem::s_FFTSettings;

void WaterSystem::RegenerateSpectrum(size_t i) {
    if (i >= s_Cascades.size() || !s_SpectrumInitShader) return;
    auto& cascade = s_Cascades[i];
    if (cascade.H0TexID == 0 || cascade.H0MinusTexID == 0) return;

    s_SpectrumInitShader->use();
    glBindImageTexture(0, cascade.H0TexID, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    glBindImageTexture(1, cascade.H0MinusTexID, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    
    s_SpectrumInitShader->setInt("u_N", s_FFTSize);
    s_SpectrumInitShader->setFloat("u_Length", cascade.Length);
    s_SpectrumInitShader->setFloat("u_AmplitudeScale", cascade.AmplitudeScale);
    s_SpectrumInitShader->setFloat("u_WindSpeed", cascade.WindSpeed);
    glm::vec2 windDir = (glm::dot(s_FFTSettings.WindDirection, s_FFTSettings.WindDirection) > 1e-6f)
        ? glm::normalize(s_FFTSettings.WindDirection)
        : glm::normalize(glm::vec2(1.0f, 1.0f));
    float baseAngle = std::atan2(windDir.y, windDir.x) + glm::radians(s_FFTSettings.CascadeAngleOffsetsDeg[i % 3]);
    s_SpectrumInitShader->setVec2("u_WindDir", glm::vec2(std::cos(baseAngle), std::sin(baseAngle)));
    s_SpectrumInitShader->setFloat("u_LoopDuration", s_LoopDuration);
    s_SpectrumInitShader->setInt("u_Seed", s_FFTSettings.BaseSeed + static_cast<int>(i) * 1337);
    
    s_SpectrumInitShader->dispatchCompute(s_FFTSize / 16, s_FFTSize / 16, 1);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
}

void WaterSystem::RegenerateAllSpectra() {
    for (size_t i = 0; i < s_Cascades.size(); ++i) {
        RegenerateSpectrum(i);
    }
}

void WaterSystem::SetFFTSettings(const WaterFFTSettings& settings) {
    bool globalWindChanged =
        (glm::length(s_FFTSettings.WindDirection - settings.WindDirection) > 1e-4f) ||
        (s_FFTSettings.BaseSeed != settings.BaseSeed);
    s_OceanLength = settings.CascadeLengths.x;
    WaterFFTSettings prev = s_FFTSettings;
    s_FFTSettings = settings;

    for (size_t i = 0; i < s_Cascades.size() && i < 3; ++i) {
        bool cascadeChanged = globalWindChanged ||
            (std::abs(s_Cascades[i].WindSpeed - settings.WindSpeed[i]) > 1e-4f) ||
            (std::abs(s_Cascades[i].Length - settings.CascadeLengths[i]) > 1e-4f) ||
            (std::abs(s_Cascades[i].AmplitudeScale - settings.CascadeAmplitudeScales[i]) > 1e-4f) ||
            (std::abs(prev.CascadeAngleOffsetsDeg[i] - settings.CascadeAngleOffsetsDeg[i]) > 1e-4f);
        if (cascadeChanged) {
            s_Cascades[i].WindSpeed = settings.WindSpeed[i];
            s_Cascades[i].Length = settings.CascadeLengths[i];
            s_Cascades[i].AmplitudeScale = settings.CascadeAmplitudeScales[i];
            RegenerateSpectrum(i);
        }
    }
}

std::shared_ptr<Mesh> WaterSystem::s_BaseTileMesh = nullptr;
std::shared_ptr<Shader> WaterSystem::s_ResetQuadtreeShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_CullAndLODShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_PrepareDispatchShader = nullptr;
uint32_t WaterSystem::s_DispatchArgsBuffer = 0;

uint32_t WaterSystem::s_RippleNormalMap = 0;
std::shared_ptr<Shader> WaterSystem::s_GenerateRippleMapShader = nullptr;
std::shared_ptr<Shader> WaterSystem::s_GenerateRippleMipmapShader = nullptr;
uint32_t WaterSystem::s_CausticsLUT = 0;
std::shared_ptr<Shader> WaterSystem::s_GenerateCausticsLUTShader = nullptr;

void WaterSystem::InitRippleNormalMap() {
    if (s_RippleNormalMap != 0) return;

    s_GenerateRippleMapShader = Shader::CreateCompute("Utility/shader/water/GenerateRippleNormalMap.comp");
    s_GenerateRippleMipmapShader = Shader::CreateCompute("Utility/shader/water/GenerateRippleMipmap.comp");

    uint32_t levels = 1 + static_cast<uint32_t>(std::floor(std::log2(kRippleNormalMapSize)));

    glCreateTextures(GL_TEXTURE_2D, 1, &s_RippleNormalMap);
    glTextureStorage2D(s_RippleNormalMap, levels, GL_RGBA16F, kRippleNormalMapSize, kRippleNormalMapSize);
    glTextureParameteri(s_RippleNormalMap, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTextureParameteri(s_RippleNormalMap, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(s_RippleNormalMap, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTextureParameteri(s_RippleNormalMap, GL_TEXTURE_WRAP_T, GL_REPEAT);

    float maxAniso = 1.0f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &maxAniso);
    glTextureParameterf(s_RippleNormalMap, GL_TEXTURE_MAX_ANISOTROPY, std::min(8.0f, maxAniso));

    if (s_GenerateRippleMapShader && s_GenerateRippleMapShader->isValid()) {
        s_GenerateRippleMapShader->use();
        glBindImageTexture(0, s_RippleNormalMap, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        s_GenerateRippleMapShader->dispatchCompute(kRippleNormalMapSize / 16, kRippleNormalMapSize / 16, 1, false);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    } else {
        std::cerr << "[WaterSystem] ERROR: Failed to load or compile Utility/shader/water/GenerateRippleNormalMap.comp; clearing ripple normal map mip 0 to neutral.\n";
        const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        glClearTexImage(s_RippleNormalMap, 0, GL_RGBA, GL_FLOAT, clearColor);
    }

    if (s_GenerateRippleMipmapShader && s_GenerateRippleMipmapShader->isValid()) {
        s_GenerateRippleMipmapShader->use();
        const GLint dstSizeLoc = glGetUniformLocation(s_GenerateRippleMipmapShader->getID(), "u_DstSize");
        for (uint32_t mip = 1; mip < levels; ++mip) {
            int dstSize = std::max(1, kRippleNormalMapSize >> mip);
            glBindImageTexture(0, s_RippleNormalMap, mip - 1, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA16F);
            glBindImageTexture(1, s_RippleNormalMap, mip, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
            glUniform2i(dstSizeLoc, dstSize, dstSize);
            int groups = (dstSize + 15) / 16;
            s_GenerateRippleMipmapShader->dispatchCompute(groups, groups, 1, false);
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
        }
    } else {
        std::cerr << "[WaterSystem] ERROR: Failed to load or compile Utility/shader/water/GenerateRippleMipmap.comp; falling back to glGenerateTextureMipmap.\n";
        glGenerateTextureMipmap(s_RippleNormalMap);
    }

    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void WaterSystem::InitCausticsLUT() {
    if (s_CausticsLUT != 0) return;

    s_GenerateCausticsLUTShader = Shader::CreateCompute("Utility/shader/water/GenerateCausticsLUT.comp", true);

    uint32_t levels = 1 + static_cast<uint32_t>(std::floor(std::log2(kCausticsLUTSize)));

    glCreateTextures(GL_TEXTURE_2D, 1, &s_CausticsLUT);
    glTextureStorage2D(s_CausticsLUT, levels, GL_RG16F, kCausticsLUTSize, kCausticsLUTSize);
    glTextureParameteri(s_CausticsLUT, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTextureParameteri(s_CausticsLUT, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(s_CausticsLUT, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTextureParameteri(s_CausticsLUT, GL_TEXTURE_WRAP_T, GL_REPEAT);

    float maxAniso = 1.0f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &maxAniso);
    glTextureParameterf(s_CausticsLUT, GL_TEXTURE_MAX_ANISOTROPY, std::min(8.0f, maxAniso));

    if (s_GenerateCausticsLUTShader && s_GenerateCausticsLUTShader->isValid()) {
        s_GenerateCausticsLUTShader->use();
        glBindImageTexture(0, s_CausticsLUT, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RG16F);
        s_GenerateCausticsLUTShader->dispatchCompute(kCausticsLUTSize / 16, kCausticsLUTSize / 16, 1, false);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    } else {
        std::cerr << "[WaterSystem] ERROR: Failed to load or compile Utility/shader/water/GenerateCausticsLUT.comp; clearing caustics LUT mip 0.\n";
        const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        glClearTexImage(s_CausticsLUT, 0, GL_RG, GL_FLOAT, clearColor);
    }

    glGenerateTextureMipmap(s_CausticsLUT);
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void WaterSystem::EnsureUnderwaterVolumetricTextures(int lowW, int lowH) {
    if (lowW <= 0 || lowH <= 0) return;
    if (lowW == s_VolTexWidth && lowH == s_VolTexHeight && s_VolScatterTex != 0 && s_VolTransTex != 0) {
        return;
    }

    if (s_VolScatterTex != 0) {
        glDeleteTextures(1, &s_VolScatterTex);
        s_VolScatterTex = 0;
    }
    if (s_VolTransTex != 0) {
        glDeleteTextures(1, &s_VolTransTex);
        s_VolTransTex = 0;
    }

    auto createVolTex = [lowW, lowH]() -> uint32_t {
        uint32_t tex = 0;
        glCreateTextures(GL_TEXTURE_2D, 1, &tex);
        glTextureStorage2D(tex, 1, GL_RGBA16F, lowW, lowH);
        glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return tex;
    };

    s_VolScatterTex = createVolTex();
    s_VolTransTex = createVolTex();
    s_VolTexWidth = lowW;
    s_VolTexHeight = lowH;
}

void WaterSystem::InitWaterShaderVariants() {
    struct VariantSpec {
        WaterShaderVariant Variant;
        const char* Name;
        std::vector<std::string> Defines;
    };

    const VariantSpec specs[] = {
        { WaterShaderVariant::OceanAboveWater, "OceanAboveWater",
          { "WATER_TYPE_OCEAN" } },
        { WaterShaderVariant::OceanUnderwater, "OceanUnderwater",
          { "WATER_TYPE_OCEAN", "WATER_UNDERWATER_PATH" } },
        { WaterShaderVariant::Lake, "Lake",
          { "WATER_TYPE_LAKE", "WATER_UNDERWATER_PATH" } },
        { WaterShaderVariant::River, "River",
          { "WATER_TYPE_RIVER", "WATER_UNDERWATER_PATH" } },
        { WaterShaderVariant::Waterfall, "Waterfall",
          { "WATER_TYPE_WATERFALL" } },
        { WaterShaderVariant::WaterDebug, "WaterDebug",
          { "WATER_TYPE_OCEAN", "WATER_TYPE_LAKE", "WATER_TYPE_RIVER", "WATER_TYPE_WATERFALL", "WATER_UNDERWATER_PATH", "WATER_ENABLE_DEBUG" } },
    };

    for (const auto& spec : specs) {
        const size_t idx = static_cast<size_t>(spec.Variant);
        if (idx >= s_WaterVariants.size()) continue;
        if (s_WaterVariants[idx] && s_WaterVariants[idx]->isValid()) continue;

        auto shader = std::make_shared<Shader>(
            "Utility/shader/Water.vert",
            "Utility/shader/Water.frag",
            true,
            spec.Defines);
        if (!shader || !shader->isValid()) {
            std::cerr << "[WaterSystem] ERROR: Failed to compile Water.frag variant '"
                      << spec.Name << "'\n";
            s_WaterVariants[idx].reset();
            continue;
        }
        s_WaterVariants[idx] = std::move(shader);
    }
}

std::shared_ptr<Shader> WaterSystem::SelectWaterShaderVariant(
    WaterBodyType bodyType,
    bool isCameraNearOrBelowWater) {
    WaterShaderVariant variant = WaterShaderVariant::OceanAboveWater;
    if (s_DebugSettings.ActiveModes != 0) {
        variant = WaterShaderVariant::WaterDebug;
    } else {
        switch (bodyType) {
            case WaterBodyType::Waterfall:
                variant = WaterShaderVariant::Waterfall;
                break;
            case WaterBodyType::River:
                variant = WaterShaderVariant::River;
                break;
            case WaterBodyType::Lake:
                variant = WaterShaderVariant::Lake;
                break;
            case WaterBodyType::Ocean:
            default:
                variant = isCameraNearOrBelowWater
                    ? WaterShaderVariant::OceanUnderwater
                    : WaterShaderVariant::OceanAboveWater;
                break;
        }
    }

    const size_t idx = static_cast<size_t>(variant);
    if (idx < s_WaterVariants.size()) {
        const auto& shader = s_WaterVariants[idx];
        if (shader && shader->isValid()) {
            return shader;
        }
    }
    return nullptr;
}

void WaterSystem::Init() {
    // If setting overrides aren't active, initialize to High
    if (s_ScalabilitySettings.FFTResolution == 0) {
        s_ScalabilitySettings = WaterScalabilitySettings::FromQualityLevel(WaterQualityLevel::High);
    }
    s_FFTSize = s_ScalabilitySettings.FFTResolution;
    auto isPowerOfTwo = [](int n) { return n > 0 && (n & (n - 1)) == 0; };
    if (s_FFTSize < 64 || s_FFTSize > 512 || !isPowerOfTwo(s_FFTSize)) {
        std::cerr << "[WaterSystem] ERROR: Invalid FFTResolution (" << s_FFTSize
                  << "); must be a power of two in [64, 512]. Falling back to 256.\n";
        s_FFTSize = 256;
    }
    
    if (!s_WaterRegistrySSBO) {
        s_WaterRegistrySSBO = std::make_shared<ShaderStorageBuffer>(sizeof(WaterBodyGPUData) * 32, WATER_REGISTRY_SSBO_BINDING); // Pre-allocate up to 32 bodies
    }
    if (!s_UnderwaterProbeSSBO) {
        s_UnderwaterProbeSSBO = std::make_shared<ShaderStorageBuffer>(16, 11);
    }

    if (!s_CullAndLODShader) {
        s_CullAndLODShader = Shader::CreateCompute("Utility/shader/water_tiles/cull_and_lod.comp");
        s_PrepareDispatchShader = Shader::CreateCompute("Utility/shader/water_tiles/prepare_dispatch.comp");
    }
    if (!s_ResetQuadtreeShader) {
        s_ResetQuadtreeShader = Shader::CreateCompute("Utility/shader/water_tiles/reset_quadtree.comp", true);
    }
    
    // Create base tile mesh (a flat 64x64 quad)
    if (!s_BaseTileMesh) s_BaseTileMesh = GeneratePlane(1.0f, 1.0f, 64, 64); // 1x1 plane, scaled by Instance Data

    if (s_DispatchArgsBuffer == 0) {
        glCreateBuffers(1, &s_DispatchArgsBuffer);
        glNamedBufferStorage(s_DispatchArgsBuffer, 3 * sizeof(uint32_t), nullptr, GL_DYNAMIC_STORAGE_BIT);
    }

    // Note: Since FFT now properly applies 1/N^2 scaling and bit-reversal,
    // the old empirical hacks (e.g. 0.0002f) have been restored to their proper magnitude.
    // The previous values were tuned for N=256 without 1/N^2, meaning they were artificially small.
    // We scale them by N^4 (256^4 = 4.29e9) to maintain the exact same visual height.
    // Non-harmonic cascade lengths (200m, 43m, 9m) prevent periodic grid alignment;
    // AmplitudeScale is calibrated for 200m domain so waves stay steep without folding.
    s_OceanLength = s_FFTSettings.CascadeLengths.x;
    s_Cascades.push_back({s_FFTSettings.CascadeLengths.x, s_FFTSettings.CascadeAmplitudeScales.x, s_FFTSettings.WindSpeed.x, 0, 0, 0, 0, 0, 0, 0, 0, 0, false}); // Cascade 0: Macro
    if (s_ScalabilitySettings.FFTCascadeCount > 1) {
        s_Cascades.push_back({s_FFTSettings.CascadeLengths.y, s_FFTSettings.CascadeAmplitudeScales.y, s_FFTSettings.WindSpeed.y, 0, 0, 0, 0, 0, 0, 0, 0, 0, false}); // Cascade 1: Mid/Choppy
    }
    if (s_ScalabilitySettings.FFTCascadeCount > 2) {
        s_Cascades.push_back({s_FFTSettings.CascadeLengths.z, s_FFTSettings.CascadeAmplitudeScales.z, s_FFTSettings.WindSpeed.z, 0, 0, 0, 0, 0, 0, 0, 0, 0, false}); // Cascade 2: Fine Detail
    }


    
    s_SpectrumInitShader = Shader::CreateCompute("Utility/shader/water_fft/spectrum_init.comp");
    s_SpectrumUpdateShader = Shader::CreateCompute("Utility/shader/water_fft/spectrum_update.comp");
    const std::string fftSizeDefine = "FFT_SIZE=" + std::to_string(s_FFTSize);
    s_FFTSharedHorizShader = Shader::CreateCompute(
        "Utility/shader/water_fft/fft_shared.comp", true, { fftSizeDefine, "FFT_PASS_HORIZONTAL" });
    s_FFTSharedVertShader = Shader::CreateCompute(
        "Utility/shader/water_fft/fft_shared.comp", true, { fftSizeDefine });
    s_FFTDownsampleShader = Shader::CreateCompute("Utility/shader/water_fft/fft_downsample.comp", true);

    if (!s_SpectrumInitShader || !s_SpectrumInitShader->isValid()) {
        std::cerr << "[WaterSystem] ERROR: Failed to compile Utility/shader/water_fft/spectrum_init.comp\n";
    }
    if (!s_SpectrumUpdateShader || !s_SpectrumUpdateShader->isValid()) {
        std::cerr << "[WaterSystem] ERROR: Failed to compile Utility/shader/water_fft/spectrum_update.comp\n";
    }
    if (!s_FFTSharedHorizShader || !s_FFTSharedHorizShader->isValid()) {
        std::cerr << "[WaterSystem] ERROR: Failed to compile Utility/shader/water_fft/fft_shared.comp (FFT_PASS_HORIZONTAL, "
                  << fftSizeDefine << ")\n";
    }
    if (!s_FFTSharedVertShader || !s_FFTSharedVertShader->isValid()) {
        std::cerr << "[WaterSystem] ERROR: Failed to compile Utility/shader/water_fft/fft_shared.comp (vertical, "
                  << fftSizeDefine << ")\n";
    }
    if (!s_FFTDownsampleShader || !s_FFTDownsampleShader->isValid()) {
        std::cerr << "[WaterSystem] ERROR: Failed to compile Utility/shader/water_fft/fft_downsample.comp\n";
    }

    uint32_t levels = 1 + static_cast<uint32_t>(std::floor(std::log2(s_FFTSize)));
    
    for (int i = 0; i < s_Cascades.size(); ++i) {
        auto& cascade = s_Cascades[i];
        
        auto create_tex = [&](uint32_t& id, GLenum internalFormat, bool mips) {
            glCreateTextures(GL_TEXTURE_2D, 1, &id);
            glTextureStorage2D(id, mips ? levels : 1, internalFormat, s_FFTSize, s_FFTSize);
            glTextureParameteri(id, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
            glTextureParameteri(id, GL_TEXTURE_MAG_FILTER, mips ? GL_LINEAR : GL_NEAREST);
            glTextureParameteri(id, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTextureParameteri(id, GL_TEXTURE_WRAP_T, GL_REPEAT);
            
            if (mips) {
                float maxAnisotropy = 1.0f;
                glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &maxAnisotropy);
                glTextureParameterf(id, GL_TEXTURE_MAX_ANISOTROPY, std::min(4.0f, maxAnisotropy));
            }
        };
        
        create_tex(cascade.H0TexID, GL_RGBA32F, false);
        create_tex(cascade.H0MinusTexID, GL_RGBA32F, false);
        create_tex(cascade.HktDispTexID, GL_RGBA32F, false);
        create_tex(cascade.HktDerivTexID, GL_RGBA32F, false);
        create_tex(cascade.DispPingTexID, GL_RGBA16F, true);
        create_tex(cascade.DispPongTexID, GL_RGBA16F, true);
        create_tex(cascade.PrevDispTexID, GL_RGBA16F, true);
        create_tex(cascade.DerivPingTexID, GL_RGBA16F, true);
        create_tex(cascade.DerivPongTexID, GL_RGBA16F, true);

        RegenerateSpectrum(static_cast<size_t>(i));
    }
    
// --- Phase 6.2: Foam Ping-Pong Initialization ---
    int foamRes = std::max(s_ScalabilitySettings.FoamBufferResolution, 64);
    auto createFoamBuffer = [foamRes]() -> uint32_t {
        uint32_t id;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R16F, foamRes, foamRes, 0, GL_RED, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        
        // Clear to 0 to prevent NaN from uninitialized memory!
        float clearColor = 0.0f;
        glClearTexImage(id, 0, GL_RED, GL_FLOAT, &clearColor);
        
        return id;
    };
    
    s_FoamBufferA = createFoamBuffer();
    s_FoamBufferB = createFoamBuffer();
    
    s_FoamComputeShader = Shader::CreateCompute("Utility/shader/FoamCompute.glsl", true);
    if (!s_UnderwaterProbeShader) {
        s_UnderwaterProbeShader = Shader::CreateCompute("Utility/shader/water/UnderwaterCameraProbe.comp", true);
        if (!s_UnderwaterProbeShader || !s_UnderwaterProbeShader->isValid()) {
            std::cerr << "[WaterSystem] ERROR: Failed to load Utility/shader/water/UnderwaterCameraProbe.comp\n";
        }
    }
    if (!s_UnderwaterVolumetricShader) {
        s_UnderwaterVolumetricShader = Shader::CreateCompute("Utility/shader/water/UnderwaterVolumetric.comp", true);
        if (!s_UnderwaterVolumetricShader || !s_UnderwaterVolumetricShader->isValid()) {
            std::cerr << "[WaterSystem] ERROR: Failed to load Utility/shader/water/UnderwaterVolumetric.comp\n";
        }
    }
    if (!s_UnderwaterCompositeShader) {
        s_UnderwaterCompositeShader = Shader::CreateCompute("Utility/shader/water/UnderwaterComposite.comp", true);
        if (!s_UnderwaterCompositeShader || !s_UnderwaterCompositeShader->isValid()) {
            std::cerr << "[WaterSystem] ERROR: Failed to load Utility/shader/water/UnderwaterComposite.comp\n";
        }
    }
    s_OceanPointQueryShader = Shader::CreateCompute("Utility/shader/water_fft/ocean_point_query.comp", true);
    if (!s_WaterSSRShader) {
        s_WaterSSRShader = Shader::CreateCompute("Utility/shader/water/WaterSSR.comp");
        if (!s_WaterSSRShader || !s_WaterSSRShader->isValid()) {
            std::cerr << "[WaterSystem] WARNING: Failed to load Utility/shader/water/WaterSSR.comp; falling back to inline SSR.\n";
        }
    }
    if (!s_WaterSSRCompositeShader) {
        s_WaterSSRCompositeShader = Shader::CreateCompute("Utility/shader/water/WaterSSRComposite.comp");
        if (!s_WaterSSRCompositeShader || !s_WaterSSRCompositeShader->isValid()) {
            std::cerr << "[WaterSystem] WARNING: Failed to load Utility/shader/water/WaterSSRComposite.comp; falling back to inline SSR.\n";
        }
    }

    if (s_ShadowSampler == 0) {
        glCreateSamplers(1, &s_ShadowSampler);
        glSamplerParameteri(s_ShadowSampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glSamplerParameteri(s_ShadowSampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(s_ShadowSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glSamplerParameteri(s_ShadowSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        float borderColor[] = { 1.0f, 1.0f, 1.0f, 1.0f };
        glSamplerParameterfv(s_ShadowSampler, GL_TEXTURE_BORDER_COLOR, borderColor);
        glSamplerParameteri(s_ShadowSampler, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glSamplerParameteri(s_ShadowSampler, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    }
    
    // --- Phase 1.4: WaterField Initialization ---
    
    // --- Phase 1.4: WaterField Initialization ---
    glCreateTextures(GL_TEXTURE_2D, 1, &s_WaterFieldTexture);
    glTextureStorage2D(s_WaterFieldTexture, 1, GL_RGBA16F, s_ScalabilitySettings.WaterFieldResolution, s_ScalabilitySettings.WaterFieldResolution);

    glTextureParameteri(s_WaterFieldTexture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(s_WaterFieldTexture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(s_WaterFieldTexture, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTextureParameteri(s_WaterFieldTexture, GL_TEXTURE_WRAP_T, GL_REPEAT);

    s_WaterFieldComputeShader = Shader::CreateCompute("Utility/shader/WaterFieldCompute.glsl", true);

    InitRippleNormalMap();
    InitCausticsLUT();
    InitWaterShaderVariants();

    // Initial full update to populate WaterField on startup
    MarkRegionDirty(glm::vec2(-FLT_MAX), glm::vec2(FLT_MAX));

    std::cout << "[WaterSystem] Initialized 3D FFT Textures natively.\n";
}
GameObject WaterSystem::CreateWaterBody(Scene& scene, const std::string& name, const glm::vec3& position, 
                                      const WaterBodyComponent& body, const WaterSurfaceComponent& surface, const WaveProfileComponent& wave) {
    if (body.UsesInfiniteFoamBuffer) {
        auto existing = scene.GetRegistry().view<WaterBodyComponent>();
        for (auto e : existing) {
            if (existing.get<WaterBodyComponent>(e).UsesInfiniteFoamBuffer) {
                std::cerr << "[WaterSystem] WARNING: Creating a second UsesInfiniteFoamBuffer water body.\n";
                break;
            }
        }
    }
    auto waterMat = std::make_shared<Material>(ResourceManager::GetWaterShader());

    auto waterObj = scene.CreateGameObject(name);
    
    WaterBodyComponent b = body;
    b.BodyIndex = s_NextBodyIndex++;
    
    // Phase 3.1: GPU-Driven Quadtree buffers (Ocean only)
    if (b.Type == WaterBodyType::Ocean) {
        glCreateBuffers(1, &b.NodeBufferA);
        glCreateBuffers(1, &b.NodeBufferB);
        glCreateBuffers(1, &b.InstanceBuffer);
        glCreateBuffers(1, &b.IndirectDrawBuffer);
        glNamedBufferStorage(b.NodeBufferA, 16 + kMaxQuadtreeNodes * 16, nullptr, GL_DYNAMIC_STORAGE_BIT);
        glNamedBufferStorage(b.NodeBufferB, 16 + kMaxQuadtreeNodes * 16, nullptr, GL_DYNAMIC_STORAGE_BIT);
        glNamedBufferStorage(b.InstanceBuffer, kMaxQuadtreeNodes * 16, nullptr, GL_DYNAMIC_STORAGE_BIT);
        glNamedBufferStorage(b.IndirectDrawBuffer, 20, nullptr, GL_DYNAMIC_STORAGE_BIT);
        b.IsQuadTreeInitialized = true;
        b.ResourceLifetime = std::shared_ptr<void>(nullptr, [na=b.NodeBufferA, nb=b.NodeBufferB, ib=b.InstanceBuffer, idb=b.IndirectDrawBuffer](void*) {
            if (na) glDeleteBuffers(1, &na);
            if (nb) glDeleteBuffers(1, &nb);
            if (ib) glDeleteBuffers(1, &ib);
            if (idb) glDeleteBuffers(1, &idb);
        });
    }
    
    waterObj.AddComponent<WaterBodyComponent>(b);

    WaterSurfaceComponent s = surface;
    s.MeshData = s_BaseTileMesh; // Phase 3.1: Base Tile Mesh
    s.MaterialData = waterMat;
    waterObj.AddComponent<WaterSurfaceComponent>(s);
    
    waterObj.AddComponent<WaveProfileComponent>(wave);

    waterObj.GetTransform().LocalTransform.SetPosition(position);
    waterObj.GetTransform().IsDirty = true;

    if (body.GenerateSeabed) {
        auto seabedMat = std::make_shared<Material>(ResourceManager::GetDefaultShader());
        seabedMat->SetAlbedo(glm::vec4(0.6f, 0.6f, 0.5f, 1.0f));
        auto bottomObj = scene.CreateGameObject(name + "_Bottom");
        bottomObj.AddComponent<MeshRendererComponent>(GeneratePlane(100.0f, 100.0f, 10, 10), seabedMat);
        bottomObj.GetTransform().LocalTransform.SetPosition(position + glm::vec3(0.0f, body.SeabedDepth, 0.0f));
        bottomObj.GetTransform().LocalTransform.SetRotation(glm::vec3(glm::radians(-5.0f), 0.0f, 0.0f));
        bottomObj.GetTransform().IsDirty = true;
    }
    return waterObj;
}
void WaterSystem::UpdateGPUQuadTree(Scene* scene, const Camera* camera) {
    if (!scene || !camera || !s_CullAndLODShader || !s_PrepareDispatchShader) return;
    auto view = scene->GetRegistry().view<WaterBodyComponent, TransformComponent>();
    
    // Clear the dispatch args just once in case
    for (auto entity : view) {
        auto& body = view.get<WaterBodyComponent>(entity);
        if (body.Type != WaterBodyType::Ocean || !body.IsQuadTreeInitialized) continue;
        
        auto& transform = view.get<TransformComponent>(entity);
        glm::vec3 worldMin = transform.LocalTransform.GetPosition() + body.LocalBoundsMin;
        glm::vec3 worldMax = transform.LocalTransform.GetPosition() + body.LocalBoundsMax;
        
        // Root node
        glm::vec2 centerXZ = glm::vec2((worldMin.x + worldMax.x) * 0.5f, (worldMin.z + worldMax.z) * 0.5f);
        float halfExtentX = (worldMax.x - worldMin.x) * 0.5f;
        float halfExtentZ = (worldMax.z - worldMin.z) * 0.5f;
        float halfExtent = glm::max(halfExtentX, halfExtentZ);
        
        if (body.Type == WaterBodyType::Ocean) {
            // Infinite ocean: snap root center to a coarse grid so tile vertices don't swim with camera motion
            const float snapStep = 512.0f;
            centerXZ = glm::floor(glm::vec2(camera->getPosition().x, camera->getPosition().z) / snapStep) * snapStep;
            halfExtent = 16384.0f; // Large enough
        } else {
            // Give it some padding
            halfExtent += 10.0f;
        }
        // 1. Reset buffers on GPU to avoid CPU-to-GPU buffer sync stalls
        constexpr int kBaseTileIndexCount = 64 * 64 * 6;
        if (s_ResetQuadtreeShader && s_ResetQuadtreeShader->isValid()) {
            s_ResetQuadtreeShader->use();
            s_ResetQuadtreeShader->setVec2("u_RootCenterXZ", centerXZ);
            s_ResetQuadtreeShader->setFloat("u_RootHalfExtent", halfExtent);
            s_ResetQuadtreeShader->setInt("u_RootLODLevel", s_ScalabilitySettings.MaxQuadtreeDepth);
            s_ResetQuadtreeShader->setInt("u_BaseIndexCount", kBaseTileIndexCount);

            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, body.NodeBufferA);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, body.NodeBufferB);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, body.IndirectDrawBuffer);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, s_DispatchArgsBuffer);

            glDispatchCompute(1, 1, 1);
            glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);
        } else {
            struct QuadNode { glm::vec2 CenterXZ; float HalfExtent; uint32_t LODLevel; };

            uint32_t countA = 1;
            QuadNode rootNode = { centerXZ, halfExtent, (uint32_t)s_ScalabilitySettings.MaxQuadtreeDepth };

            glNamedBufferSubData(body.NodeBufferA, 0, sizeof(uint32_t), &countA);
            glNamedBufferSubData(body.NodeBufferA, 16, sizeof(QuadNode), &rootNode);

            uint32_t zero = 0;
            glNamedBufferSubData(body.NodeBufferB, 0, sizeof(uint32_t), &zero);

            // Reset IndirectDrawBuffer: { count, instanceCount(0), firstIndex(0), baseVertex(0), baseInstance(0) }
            // Base mesh is a 64x64 grid which means 64*64*6 indices
            uint32_t drawCmd[5] = { static_cast<uint32_t>(kBaseTileIndexCount), 0, 0, 0, 0 };
            glNamedBufferSubData(body.IndirectDrawBuffer, 0, sizeof(drawCmd), drawCmd);

            uint32_t dispatchArgs[3] = { 1, 1, 1 };
            glNamedBufferSubData(s_DispatchArgsBuffer, 0, sizeof(dispatchArgs), dispatchArgs);
        }

        // 2. GPU LOD Loop
        
        for (int lod = s_ScalabilitySettings.MaxQuadtreeDepth; lod >= 0; --lod) {
            s_CullAndLODShader->use();
            s_CullAndLODShader->setVec3("u_CameraPos", camera->getPosition());
            s_CullAndLODShader->setMat4("u_ViewProj", camera->getProjectionMatrix() * camera->getViewMatrix());
            s_CullAndLODShader->setFloat("u_LODScale", s_ScalabilitySettings.TileLODBias);
            s_CullAndLODShader->setFloat("u_SurfaceZ", body.SurfaceZ);
            
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, body.NodeBufferA);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, body.NodeBufferB);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, body.IndirectDrawBuffer);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, body.InstanceBuffer);
            
            glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER, s_DispatchArgsBuffer);
            glDispatchComputeIndirect(0);
            
            glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_ATOMIC_COUNTER_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);
            
            if (lod > 0) {
                // Prepare dispatch for next iteration
                s_PrepareDispatchShader->use();
                // Bindings A and B remain the same for prepare dispatch
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, body.NodeBufferA);
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, body.NodeBufferB);
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, s_DispatchArgsBuffer);
                
                glDispatchCompute(1, 1, 1);
                glMemoryBarrier(GL_COMMAND_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT);
                
                // Swap A and B IDs for the C++ loop
                std::swap(body.NodeBufferA, body.NodeBufferB);
            }
        }
    }
}
    struct CachedRiverData {
        RiverSplineComponent Spline;
        glm::mat4 WorldMatrix = glm::mat4(1.0f);
        bool Valid = false;
    };
    static std::vector<CachedRiverData> s_RiverCache;

    // --- Tier 2: Async Ocean FFT Point Query Ring Buffer ---
    struct OceanPointQueryInGPU {
        glm::vec2 WorldXZ;
        uint32_t QueryID;
        int32_t BodyIndex;
    };
    struct OceanPointQueryOutGPU {
        glm::vec4 NormalAndHeight; // xyz = Normal, w = Height
        glm::uvec4 Meta;           // x = QueryID, y = Valid (1/0)
    };
    struct CompletedOceanSample {
        glm::vec2 SubmittedXZ = glm::vec2(0.0f);
        float Height = 0.0f;
        float SmoothedHeight = 0.0f;
        float SubmissionTime = 0.0f;
        glm::vec3 Normal = glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec3 SmoothedNormal = glm::vec3(0.0f, 1.0f, 0.0f);
        uint64_t Seq = 0;
        bool HasSmoothed = false;
        bool Valid = false;
    };
    struct PointQueryRingSlot {
        uint32_t InputSSBO = 0;
        uint32_t OutputSSBO = 0;
        uint32_t Capacity = 0;
        uint32_t Count = 0;
        uint64_t SubmissionSeq = 0;
        float SubmissionTime = 0.0f;
        GLsync Fence = nullptr;
        bool InFlight = false;
        std::vector<glm::vec2> SubmittedXZ;
    };

    constexpr size_t kPointQueryRingSize = 3;
    static PointQueryRingSlot s_PointQueryRing[kPointQueryRingSize];
    static size_t s_PointQueryRingCursor = 0;
    static uint64_t s_PointQuerySeqCounter = 0;
    static uint32_t s_FrameQueryBatchIndex = 0;
    // Bit 0x80000000u is reserved for legacy (queryKeys == nullptr) callers; stable keys use 1..0x7FFFFFFFu.
    static std::unordered_map<uint64_t, uint32_t> s_StableKeyToQueryID;
    static uint32_t s_NextStableQueryID = 1;
    static std::vector<OceanPointQueryInGPU> s_PendingOceanQueries;
    static std::unordered_map<uint32_t, CompletedOceanSample> s_CompletedOceanQueries;

    void WaterSystem::SyncWaterBodyCache(Scene& scene) {
        auto view = scene.GetRegistry().view<WaterBodyComponent, WaterSurfaceComponent, WaveProfileComponent, TransformComponent>();
        uint32_t maxIndex = s_NextBodyIndex;
        for (auto entity : view) {
            auto& body = view.get<WaterBodyComponent>(entity);
            if (body.BodyIndex + 1 > maxIndex) maxIndex = body.BodyIndex + 1;
        }
        s_GPUDataCache.clear();
        s_GPUDataCache.resize(maxIndex);
        s_RiverCache.clear();
        s_RiverCache.resize(maxIndex);

        for (auto entity : view) {
            auto [body, surface, wave, transform] = view.get<WaterBodyComponent, WaterSurfaceComponent, WaveProfileComponent, TransformComponent>(entity);
            if (body.BodyIndex >= s_GPUDataCache.size()) continue;

            glm::vec3 worldMin = transform.WorldMatrix * glm::vec4(body.LocalBoundsMin, 1.0f);
            glm::vec3 worldMax = transform.WorldMatrix * glm::vec4(body.LocalBoundsMax, 1.0f);

            WaterBodyGPUData data = {};
            data.TransmittanceColor = surface.TransmittanceColor;
            data.ScatterColor = surface.ScatterColor;
            data.FoamParams = glm::vec4(surface.CrestFoamThreshold, surface.CrestFoamIntensity, surface.CrestFoamFalloff, surface.ShoreFoamDistance);
            data.NormalParams = glm::vec4(surface.NormalTilingA, surface.NormalTilingB, surface.NormalStrength, surface.FoamViewDistanceFade);
            data.FlowParams = glm::vec4(surface.NormalDriftA.x, surface.NormalDriftA.y, surface.NormalDriftB.x, surface.NormalDriftB.y);
            data.ShoreFoamParams = glm::vec4(surface.ShoreFoamDrift.x, surface.ShoreFoamDrift.y, surface.ShoreFoamTiling, surface.ShoreFoamIntensity);
            data.CausticParams = glm::vec4(surface.CausticDrift.x, surface.CausticDrift.y, surface.CausticTiling, surface.CausticDepthFade);
            data.DepthParams = glm::vec4(surface.DepthExtinctionCoeff, body.WaveDepthFalloff, body.UniformDepth, body.SurfaceZ);

            for (size_t i = 0; i < 8; ++i) {
                if (i < wave.Waves.size()) {
                    data.GerstnerDir[i] = glm::vec4(wave.Waves[i].Direction.x, wave.Waves[i].Direction.y, wave.Waves[i].Wavelength, wave.Waves[i].Amplitude);
                    data.GerstnerSteep[i] = glm::vec4(wave.Waves[i].Steepness, 0.0f, 0.0f, 0.0f);
                } else {
                    data.GerstnerDir[i] = glm::vec4(1.0f, 0.0f, 1.0f, 0.0f);
                    data.GerstnerSteep[i] = glm::vec4(0.0f);
                }
            }
            data.GerstnerSteep[0].y = glm::clamp(body.Transparency, 0.001f, 1.0f);
            data.GerstnerSteep[0].z = surface.RefractionStrength;
            data.GerstnerSteep[0].w = surface.SurfaceRoughness;
            data.GerstnerSteep[1].y = surface.SunIrradianceScale;
            data.GerstnerSteep[1].z = surface.DistanceFogDensity;
            data.GerstnerSteep[1].w = surface.UnderwaterFogDensity;
            data.GerstnerSteep[2].y = surface.UnderwaterTint.r;
            data.GerstnerSteep[2].z = surface.UnderwaterTint.g;
            data.GerstnerSteep[2].w = surface.UnderwaterTint.b;
            data.GerstnerSteep[3].y = surface.UnderwaterScatteringColor.r;
            data.GerstnerSteep[3].z = surface.UnderwaterScatteringColor.g;
            data.GerstnerSteep[3].w = surface.UnderwaterScatteringColor.b;
            data.GerstnerSteep[4].y = surface.UnderwaterExtinctionColor.r;
            data.GerstnerSteep[4].z = surface.UnderwaterExtinctionColor.g;
            data.GerstnerSteep[4].w = surface.UnderwaterExtinctionColor.b;
            data.GerstnerSteep[5].y = surface.NormalFadeDist;
            data.GerstnerSteep[5].z = surface.FarRoughness;
            data.FFTBlend = glm::vec4(wave.FFTBlend.x, wave.FFTBlend.y, wave.FFTBlend.z, surface.CausticIntensity);
            data.BodyMeta = glm::ivec4(static_cast<int>(body.Type), body.Priority, wave.ActiveGerstnerCount, wave.UseGlobalFFT ? 1 : 0);
            data.BoundsXZ = glm::vec4(worldMin.x, worldMin.z, worldMax.x, worldMax.z);
            s_GPUDataCache[body.BodyIndex] = data;

            if (body.Type == WaterBodyType::River) {
                if (auto* river = scene.GetRegistry().try_get<RiverSplineComponent>(entity)) {
                    s_RiverCache[body.BodyIndex] = { *river, transform.WorldMatrix, true };
                }
            }
        }
    }

    void WaterSystem::Update(float dt, Scene* scene, const Camera* camera, uint32_t sceneDepthTexture) {
    auto cpuStart = std::chrono::high_resolution_clock::now();
    GLuint ts[7] = { 0, 0, 0, 0, 0, 0, 0 };
    if (s_WaterPerfEnabled) {
        glGenQueries(7, ts);
        glQueryCounter(ts[0], GL_TIMESTAMP);
    }

    s_LastDeltaTime = (dt > 0.0f) ? dt : 0.0f;
    s_SimTime += (double)dt;
    if (s_LoopDuration > 0.0f) {
        s_SimTime = std::fmod(s_SimTime, (double)s_LoopDuration);
        if (s_SimTime < 0.0) s_SimTime += (double)s_LoopDuration;
    }
    s_Time = static_cast<float>(s_SimTime);

    if (!camera || !sceneDepthTexture || !s_FoamComputeShader) return;

    // --- Build GPU Data Cache ---
    if (scene) {
        UpdateGPUQuadTree(scene, camera);
        if (s_WaterPerfEnabled) glQueryCounter(ts[1], GL_TIMESTAMP);
        
        s_GPUDataCache.clear();
        s_GPUDataCache.resize(s_NextBodyIndex);
        s_RiverCache.clear();
        s_RiverCache.resize(s_NextBodyIndex);
        auto view = scene->GetRegistry().view<WaterBodyComponent, WaterSurfaceComponent, WaveProfileComponent, TransformComponent>();
        
        bool globalFoamDispatched = false;
        float globalInjectionRate = 0.1f;
        float globalShoreDistance = 1.0f;
        float globalCrestThreshold = 0.25f;
        float globalCrestIntensity = 0.7f;
        float globalCrestFalloff = 0.15f;
        float globalTotalAmp = 1.0f;
        float globalChoppiness = 1.0f;
        
        for (auto entity : view) {
            auto [body, surface, wave, transform] = view.get<WaterBodyComponent, WaterSurfaceComponent, WaveProfileComponent, TransformComponent>(entity);
            if (body.BodyIndex >= s_GPUDataCache.size()) continue;
            
            glm::vec3 worldMin = transform.WorldMatrix * glm::vec4(body.LocalBoundsMin, 1.0f);
            glm::vec3 worldMax = transform.WorldMatrix * glm::vec4(body.LocalBoundsMax, 1.0f);
            
            // Fix min/max logic to handle rotation
            glm::vec3 trueWorldMin = glm::min(worldMin, worldMax);
            glm::vec3 trueWorldMax = glm::max(worldMin, worldMax);
            
            if (transform.IsDirty) {
                // Invalidate old bounds
                MarkRegionDirty(glm::vec2(body.PrevWorldBoundsMin.x, body.PrevWorldBoundsMin.z), 
                                glm::vec2(body.PrevWorldBoundsMax.x, body.PrevWorldBoundsMax.z));
                // Invalidate new bounds
                MarkRegionDirty(glm::vec2(trueWorldMin.x, trueWorldMin.z), 
                                glm::vec2(trueWorldMax.x, trueWorldMax.z));
                                
                // We shouldn't clear transform.IsDirty here because other systems might need it,
                // but we should update PrevWorldBounds
                // Note: body is a copy or reference? The view.get returns references!
            }
            body.PrevWorldBoundsMin = trueWorldMin;
            body.PrevWorldBoundsMax = trueWorldMax;
            
            WaterBodyGPUData data = {};
            data.TransmittanceColor = surface.TransmittanceColor;
            data.ScatterColor = surface.ScatterColor;
            data.FoamParams = glm::vec4(surface.CrestFoamThreshold, surface.CrestFoamIntensity, surface.CrestFoamFalloff, surface.ShoreFoamDistance);
            data.NormalParams = glm::vec4(surface.NormalTilingA, surface.NormalTilingB, surface.NormalStrength, surface.FoamViewDistanceFade);
            data.FlowParams = glm::vec4(surface.NormalDriftA.x, surface.NormalDriftA.y, surface.NormalDriftB.x, surface.NormalDriftB.y);
            data.ShoreFoamParams = glm::vec4(surface.ShoreFoamDrift.x, surface.ShoreFoamDrift.y, surface.ShoreFoamTiling, surface.ShoreFoamIntensity);
            data.CausticParams = glm::vec4(surface.CausticDrift.x, surface.CausticDrift.y, surface.CausticTiling, surface.CausticDepthFade);
            data.DepthParams = glm::vec4(surface.DepthExtinctionCoeff, body.WaveDepthFalloff, body.UniformDepth, body.SurfaceZ);
            
            for (size_t i = 0; i < 8; ++i) {
                if (i < wave.Waves.size()) {
                    data.GerstnerDir[i] = glm::vec4(wave.Waves[i].Direction.x, wave.Waves[i].Direction.y, wave.Waves[i].Wavelength, wave.Waves[i].Amplitude);
                    data.GerstnerSteep[i] = glm::vec4(wave.Waves[i].Steepness, 0.0f, 0.0f, 0.0f);
                } else {
                    data.GerstnerDir[i] = glm::vec4(1.0f, 0.0f, 1.0f, 0.0f);
                    data.GerstnerSteep[i] = glm::vec4(0.0f);
                }
            }
            data.GerstnerSteep[0].y = glm::clamp(body.Transparency, 0.001f, 1.0f);
            data.GerstnerSteep[0].z = surface.RefractionStrength;
            data.GerstnerSteep[0].w = surface.SurfaceRoughness;
            data.GerstnerSteep[1].y = surface.SunIrradianceScale;
            data.GerstnerSteep[1].z = surface.DistanceFogDensity;
            data.GerstnerSteep[1].w = surface.UnderwaterFogDensity;
            data.GerstnerSteep[2].y = surface.UnderwaterTint.r;
            data.GerstnerSteep[2].z = surface.UnderwaterTint.g;
            data.GerstnerSteep[2].w = surface.UnderwaterTint.b;
            data.GerstnerSteep[3].y = surface.UnderwaterScatteringColor.r;
            data.GerstnerSteep[3].z = surface.UnderwaterScatteringColor.g;
            data.GerstnerSteep[3].w = surface.UnderwaterScatteringColor.b;
            data.GerstnerSteep[4].y = surface.UnderwaterExtinctionColor.r;
            data.GerstnerSteep[4].z = surface.UnderwaterExtinctionColor.g;
            data.GerstnerSteep[4].w = surface.UnderwaterExtinctionColor.b;
            data.GerstnerSteep[5].y = surface.NormalFadeDist;
            data.GerstnerSteep[5].z = surface.FarRoughness;
            data.FFTBlend = glm::vec4(wave.FFTBlend.x, wave.FFTBlend.y, wave.FFTBlend.z, surface.CausticIntensity);
            data.BodyMeta = glm::ivec4(static_cast<int>(body.Type), body.Priority, wave.ActiveGerstnerCount, wave.UseGlobalFFT ? 1 : 0);
            
            // worldMin and worldMax are already computed above using WorldMatrix
            data.BoundsXZ = glm::vec4(worldMin.x, worldMin.z, worldMax.x, worldMax.z);
            
            s_GPUDataCache[body.BodyIndex] = data;

            if (body.Type == WaterBodyType::River) {
                if (auto* river = scene->GetRegistry().try_get<RiverSplineComponent>(entity)) {
                    s_RiverCache[body.BodyIndex] = { *river, transform.WorldMatrix, true };
                }
            }

            if (body.UsesInfiniteFoamBuffer && !globalFoamDispatched) {
                globalFoamDispatched = true;
                globalInjectionRate = surface.ShoreFoamInjectionRate;
                globalShoreDistance = surface.ShoreFoamDistance;
                globalCrestThreshold = surface.CrestFoamThreshold;
                globalCrestIntensity = surface.CrestFoamIntensity;
                globalCrestFalloff = surface.CrestFoamFalloff;
                globalTotalAmp = wave.FFTBlend.z * s_FFTSettings.GlobalAmplitude * s_DebugSettings.WaveAmpScale;
                globalChoppiness = s_FFTSettings.Choppiness * s_DebugSettings.WaveLambda;
                s_GlobalFoamDecayRate = body.LocalFoamDecayRate;
            }
        }
        
        if (!s_GPUDataCache.empty()) {
            if (!s_WaterRegistrySSBO || s_GPUDataCache.size() * sizeof(WaterBodyGPUData) > s_WaterRegistrySSBO->GetCapacity()) {
                size_t newSize = std::max((size_t)32, s_GPUDataCache.size() * 2);
                s_WaterRegistrySSBO = std::make_shared<ShaderStorageBuffer>(newSize * sizeof(WaterBodyGPUData), WATER_REGISTRY_SSBO_BINDING);
            }
            s_WaterRegistrySSBO->SetData(s_GPUDataCache.data(), s_GPUDataCache.size() * sizeof(WaterBodyGPUData));
        }
        // --- Phase 1.4: WaterField Compute Dispatch ---
        if (s_WaterPerfEnabled) glQueryCounter(ts[2], GL_TIMESTAMP);
        
        // GPU FFT Update
        if (s_SpectrumUpdateShader && s_SpectrumUpdateShader->isValid()) {
            s_SpectrumUpdateShader->use();
            s_SpectrumUpdateShader->setInt("u_N", s_FFTSize);
            s_SpectrumUpdateShader->setFloat("u_Time", s_Time);
            for (auto& cascade : s_Cascades) {
                glBindImageTexture(0, cascade.H0TexID, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
                glBindImageTexture(1, cascade.H0MinusTexID, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
                glBindImageTexture(2, cascade.HktDispTexID, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
                glBindImageTexture(3, cascade.HktDerivTexID, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
                s_SpectrumUpdateShader->setFloat("u_Length", cascade.Length);
                s_SpectrumUpdateShader->dispatchCompute(s_FFTSize / 16, s_FFTSize / 16, 1, false);
            }
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
        }

        if (s_FFTSharedHorizShader && s_FFTSharedHorizShader->isValid() &&
            s_FFTSharedVertShader && s_FFTSharedVertShader->isValid()) {
            for (auto& cascade : s_Cascades) {
                if (cascade.PrevDispValid && cascade.PrevDispTexID != 0) {
                    std::swap(cascade.PrevDispTexID, cascade.DispPingTexID);
                }
            }

            // Pass 1: Horizontal shared-memory IFFT (RGBA32F spectrum -> RGBA16F scratch)
            s_FFTSharedHorizShader->use();
            for (auto& cascade : s_Cascades) {
                glBindImageTexture(0, cascade.HktDispTexID, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
                glBindImageTexture(1, cascade.DispPongTexID, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
                s_FFTSharedHorizShader->dispatchCompute(1, s_FFTSize, 1, false);

                glBindImageTexture(0, cascade.HktDerivTexID, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
                glBindImageTexture(1, cascade.DerivPongTexID, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
                s_FFTSharedHorizShader->dispatchCompute(1, s_FFTSize, 1, false);
            }
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

            // Pass 2: Vertical shared-memory IFFT (RGBA16F scratch -> RGBA16F spatial mip 0)
            s_FFTSharedVertShader->use();
            for (auto& cascade : s_Cascades) {
                glBindImageTexture(0, cascade.DispPongTexID, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA16F);
                glBindImageTexture(1, cascade.DispPingTexID, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
                s_FFTSharedVertShader->dispatchCompute(s_FFTSize, 1, 1, false);

                glBindImageTexture(0, cascade.DerivPongTexID, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA16F);
                glBindImageTexture(1, cascade.DerivPingTexID, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
                s_FFTSharedVertShader->dispatchCompute(s_FFTSize, 1, 1, false);
            }
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);

            const uint32_t levels = 1u + static_cast<uint32_t>(std::floor(std::log2(s_FFTSize)));
            std::vector<uint32_t> mipTargets;
            mipTargets.reserve(s_Cascades.size() * 3);
            bool copiedPrevDisp = false;
            for (auto& cascade : s_Cascades) {
                mipTargets.push_back(cascade.DispPingTexID);
                mipTargets.push_back(cascade.DerivPingTexID);
                if (!cascade.PrevDispValid && cascade.PrevDispTexID != 0) {
                    glCopyImageSubData(cascade.DispPingTexID, GL_TEXTURE_2D, 0, 0, 0, 0,
                                       cascade.PrevDispTexID, GL_TEXTURE_2D, 0, 0, 0, 0,
                                       s_FFTSize, s_FFTSize, 1);
                    mipTargets.push_back(cascade.PrevDispTexID);
                    cascade.PrevDispValid = true;
                    copiedPrevDisp = true;
                }
            }
            if (copiedPrevDisp) {
                glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
            }

            if (s_FFTDownsampleShader && s_FFTDownsampleShader->isValid()) {
                s_FFTDownsampleShader->use();
                const GLint dstSizeLoc = glGetUniformLocation(s_FFTDownsampleShader->getID(), "u_DstSize");
                GLint workGroupSize[3] = { 16, 16, 1 };
                glGetProgramiv(s_FFTDownsampleShader->getID(), GL_COMPUTE_WORK_GROUP_SIZE, workGroupSize);
                const int wgX = std::max(1, workGroupSize[0]);
                const int wgY = std::max(1, workGroupSize[1]);
                for (uint32_t mip = 1; mip < levels; ++mip) {
                    const int dstSize = std::max(1, s_FFTSize >> mip);
                    const int groupsX = (dstSize + wgX - 1) / wgX;
                    const int groupsY = (dstSize + wgY - 1) / wgY;
                    glUniform2i(dstSizeLoc, dstSize, dstSize);
                    for (uint32_t texID : mipTargets) {
                        glBindImageTexture(0, texID, static_cast<GLint>(mip - 1), GL_FALSE, 0, GL_READ_ONLY, GL_RGBA16F);
                        glBindImageTexture(1, texID, static_cast<GLint>(mip), GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
                        s_FFTDownsampleShader->dispatchCompute(groupsX, groupsY, 1, false);
                    }
                    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
                }
            } else {
                for (uint32_t texID : mipTargets) {
                    glGenerateTextureMipmap(texID);
                }
            }
            glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
        }

        // --- Tier 2: Harvest completed async ocean point queries & dispatch new batch ---
        if (s_WaterPerfEnabled) glQueryCounter(ts[3], GL_TIMESTAMP);
        for (size_t s = 0; s < kPointQueryRingSize; ++s) {
            PointQueryRingSlot& slot = s_PointQueryRing[s];
            if (!slot.InFlight || !slot.Fence) continue;
            GLenum waitRes = glClientWaitSync(slot.Fence, 0, 0);
            if (waitRes == GL_ALREADY_SIGNALED || waitRes == GL_CONDITION_SATISFIED) {
                if (slot.Count > 0 && slot.OutputSSBO != 0) {
                    std::vector<OceanPointQueryOutGPU> readback(slot.Count);
                    glGetNamedBufferSubData(slot.OutputSSBO, 0,
                        slot.Count * sizeof(OceanPointQueryOutGPU), readback.data());
                    for (uint32_t k = 0; k < slot.Count; ++k) {
                        const auto& res = readback[k];
                        const glm::vec2 subXZ = (k < slot.SubmittedXZ.size()) ? slot.SubmittedXZ[k] : glm::vec2(0.0f);
                        auto existing = s_CompletedOceanQueries.find(res.Meta.x);
                        if (existing == s_CompletedOceanQueries.end() || slot.SubmissionSeq >= existing->second.Seq) {
                            const glm::vec3 rawN(res.NormalAndHeight.x, res.NormalAndHeight.y, res.NormalAndHeight.z);
                            const float nLenSq = glm::dot(rawN, rawN);
                            const glm::vec3 unitN = (nLenSq > 1e-8f) ? (rawN / std::sqrt(nLenSq)) : glm::vec3(0.0f, 1.0f, 0.0f);
                            const float rawH = res.NormalAndHeight.w;

                            CompletedOceanSample entry;
                            entry.SubmittedXZ = subXZ;
                            entry.Height = rawH;
                            entry.SubmissionTime = slot.SubmissionTime;
                            entry.Normal = unitN;
                            entry.Seq = slot.SubmissionSeq;
                            entry.Valid = (res.Meta.y != 0);

                            // Smoothly blend new GPU arrivals with the previous smoothed state
                            // so frame-to-frame readback jitter never causes a sudden snap.
                            if (existing != s_CompletedOceanQueries.end() && existing->second.HasSmoothed && entry.Valid) {
                                const float blend = 1.0f - std::exp(-std::max(s_LastDeltaTime, 0.001f) / 0.045f);
                                entry.SmoothedHeight = glm::mix(existing->second.SmoothedHeight, rawH, blend);
                                glm::vec3 mixedN = glm::mix(existing->second.SmoothedNormal, unitN, blend);
                                float mLenSq = glm::dot(mixedN, mixedN);
                                entry.SmoothedNormal = (mLenSq > 1e-8f) ? (mixedN / std::sqrt(mLenSq)) : unitN;
                                entry.HasSmoothed = true;
                            } else {
                                entry.SmoothedHeight = rawH;
                                entry.SmoothedNormal = unitN;
                                entry.HasSmoothed = entry.Valid;
                            }
                            s_CompletedOceanQueries[res.Meta.x] = entry;
                        }
                    }
                }
                glDeleteSync(slot.Fence);
                slot.Fence = nullptr;
                slot.InFlight = false;
            }
        }

        if (!s_PendingOceanQueries.empty() && s_OceanPointQueryShader && !s_Cascades.empty() && s_WaterRegistrySSBO) {
            PointQueryRingSlot* freeSlot = nullptr;
            for (size_t attempt = 0; attempt < kPointQueryRingSize; ++attempt) {
                size_t idx = (s_PointQueryRingCursor + attempt) % kPointQueryRingSize;
                if (!s_PointQueryRing[idx].InFlight) {
                    freeSlot = &s_PointQueryRing[idx];
                    s_PointQueryRingCursor = (idx + 1) % kPointQueryRingSize;
                    break;
                }
            }
            if (freeSlot) {
                const uint32_t count = static_cast<uint32_t>(s_PendingOceanQueries.size());
                if (freeSlot->Capacity < count) {
                    const uint32_t newCap = std::max(count, 256u);
                    if (freeSlot->InputSSBO == 0) glCreateBuffers(1, &freeSlot->InputSSBO);
                    if (freeSlot->OutputSSBO == 0) glCreateBuffers(1, &freeSlot->OutputSSBO);
                    glNamedBufferData(freeSlot->InputSSBO, newCap * sizeof(OceanPointQueryInGPU), nullptr, GL_DYNAMIC_DRAW);
                    glNamedBufferData(freeSlot->OutputSSBO, newCap * sizeof(OceanPointQueryOutGPU), nullptr, GL_STREAM_READ);
                    freeSlot->Capacity = newCap;
                }
                glNamedBufferSubData(freeSlot->InputSSBO, 0, count * sizeof(OceanPointQueryInGPU), s_PendingOceanQueries.data());
                freeSlot->Count = count;
                freeSlot->SubmittedXZ.resize(count);
                for (uint32_t k = 0; k < count; ++k) {
                    freeSlot->SubmittedXZ[k] = s_PendingOceanQueries[k].WorldXZ;
                }

                s_OceanPointQueryShader->use();
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, freeSlot->InputSSBO);
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, freeSlot->OutputSSBO);
                s_WaterRegistrySSBO->Bind();

                glBindTextureUnit(0, s_Cascades[0].DispPingTexID);
                glBindTextureUnit(3, s_Cascades[0].DerivPingTexID);
                if (s_Cascades.size() >= 2) {
                    glBindTextureUnit(1, s_Cascades[1].DispPingTexID);
                    glBindTextureUnit(4, s_Cascades[1].DerivPingTexID);
                } else {
                    glBindTextureUnit(1, 0);
                    glBindTextureUnit(4, 0);
                }
                if (s_Cascades.size() >= 3) {
                    glBindTextureUnit(2, s_Cascades[2].DispPingTexID);
                    glBindTextureUnit(5, s_Cascades[2].DerivPingTexID);
                } else {
                    glBindTextureUnit(2, 0);
                    glBindTextureUnit(5, 0);
                }

                s_OceanPointQueryShader->setInt("u_QueryCount", static_cast<int>(count));
                s_OceanPointQueryShader->setFloat("u_CascadeLength0", s_Cascades[0].Length);
                s_OceanPointQueryShader->setFloat("u_CascadeLength1", s_Cascades.size() >= 2 ? s_Cascades[1].Length : 0.0f);
                s_OceanPointQueryShader->setFloat("u_CascadeLength2", s_Cascades.size() >= 3 ? s_Cascades[2].Length : 0.0f);
                s_OceanPointQueryShader->setVec3("u_CascadeAmpMultiplier", s_FFTSettings.AmpMultiplier);
                s_OceanPointQueryShader->setFloat("u_GlobalAmpMultiplier", s_FFTSettings.GlobalAmplitude);
                s_OceanPointQueryShader->setFloat("u_Choppiness", s_FFTSettings.Choppiness);

                const uint32_t groups = (count + 63u) / 64u;
                s_OceanPointQueryShader->dispatchCompute(groups, 1, 1, false);
                glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT);

                freeSlot->Fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
                freeSlot->SubmissionSeq = ++s_PointQuerySeqCounter;
                freeSlot->SubmissionTime = s_Time;
                freeSlot->InFlight = true;
            }
        }
        s_PendingOceanQueries.clear();
        s_FrameQueryBatchIndex = 0;

        if (s_WaterPerfEnabled) glQueryCounter(ts[4], GL_TIMESTAMP);
        RefreshWaterField(camera, false);
        if (s_WaterPerfEnabled) glQueryCounter(ts[5], GL_TIMESTAMP);
        if (globalFoamDispatched && s_ScalabilitySettings.EnableFoam) {
            glm::vec2 currentCameraXZ = glm::vec2(camera->getPosition().x, camera->getPosition().z);
            int foamRes = std::max(s_ScalabilitySettings.FoamBufferResolution, 64);
            float foamAreaSize = std::max(s_ScalabilitySettings.FoamAreaSize, 1.0f);
            float texelWorldSize = foamAreaSize / static_cast<float>(foamRes);

            bool firstFoamFrame = !s_FoamInitialized;
            if (firstFoamFrame) {
                s_PrevCameraXZ = currentCameraXZ;
                s_FoamInitialized = true;
            }

            s_FoamAccumulatedDt += std::max(dt, 0.0f);
            s_FoamFrameCounter++;

            int foamInterval = std::max(s_ScalabilitySettings.FoamUpdateInterval, 1);
            // Force dispatch if the snapped foam grid origin shifted so WaterFoam.glsl stays aligned with s_FoamBufferA
            bool cameraGridChanged =
                (glm::floor(currentCameraXZ / texelWorldSize) != glm::floor(s_PrevCameraXZ / texelWorldSize));

            if (firstFoamFrame || foamInterval <= 1 || s_FoamFrameCounter >= foamInterval || cameraGridChanged) {
                float foamDt = s_FoamAccumulatedDt;
                s_FoamAccumulatedDt = 0.0f;
                s_FoamFrameCounter = 0;

                const float wfExtent = std::max(s_ScalabilitySettings.WaterFieldExtent, 1.0f);
                s_FoamComputeShader->use();
                s_FoamComputeShader->setVec2("u_CameraXZ", currentCameraXZ);
                s_FoamComputeShader->setVec2("u_PrevCameraXZ", s_PrevCameraXZ);
                s_FoamComputeShader->setFloat("u_FoamAreaSize", foamAreaSize);
                s_FoamComputeShader->setVec4("u_WaterFieldBounds", glm::vec4(
                    s_WaterFieldGridOrigin.x - wfExtent * 0.5f,
                    s_WaterFieldGridOrigin.y - wfExtent * 0.5f,
                    wfExtent,
                    wfExtent));
                s_FoamComputeShader->setVec2("u_WaterFieldTexOffset", glm::vec2(
                    s_WaterFieldTexOffset.x / (float)s_ScalabilitySettings.WaterFieldResolution,
                    s_WaterFieldTexOffset.y / (float)s_ScalabilitySettings.WaterFieldResolution));
                s_FoamComputeShader->setFloat("u_DeltaTime", foamDt);
                s_FoamComputeShader->setFloat("u_DecayRate", s_GlobalFoamDecayRate);
                s_FoamComputeShader->setFloat("u_ShoreFoamInjectionRate", globalInjectionRate);
                s_FoamComputeShader->setFloat("u_ShoreFoamDistance", globalShoreDistance);
                s_FoamComputeShader->setFloat("u_CrestFoamThreshold", globalCrestThreshold);
                s_FoamComputeShader->setFloat("u_CrestFoamIntensity", globalCrestIntensity);
                s_FoamComputeShader->setFloat("u_CrestFoamFalloff", globalCrestFalloff);
                s_FoamComputeShader->setFloat("u_CascadeLength0", s_Cascades.empty() ? 50.0f : s_Cascades[0].Length);
                s_FoamComputeShader->setFloat("u_CascadeLength1", s_Cascades.size() > 1 ? s_Cascades[1].Length : 0.0f);
                s_FoamComputeShader->setVec3("u_CascadeAmpMultiplier", s_FFTSettings.AmpMultiplier);
                s_FoamComputeShader->setFloat("u_TotalAmp", globalTotalAmp);
                s_FoamComputeShader->setFloat("u_Choppiness", globalChoppiness);

                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, s_WaterFieldTexture);
                s_FoamComputeShader->setInt("u_WaterFieldTexture", 1);

                glActiveTexture(GL_TEXTURE2);
                glBindTexture(GL_TEXTURE_2D, s_Cascades.empty() ? 0 : s_Cascades[0].DerivPingTexID);
                s_FoamComputeShader->setInt("u_OceanDerivTexture0", 2);

                glActiveTexture(GL_TEXTURE4);
                glBindTexture(GL_TEXTURE_2D, s_Cascades.size() > 1 ? s_Cascades[1].DerivPingTexID : 0);
                s_FoamComputeShader->setInt("u_OceanDerivTexture1", 4);

                glActiveTexture(GL_TEXTURE3);
                glBindTexture(GL_TEXTURE_2D, s_FoamBufferA);
                s_FoamComputeShader->setInt("u_FoamIn", 3);

                glBindImageTexture(1, s_FoamBufferB, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R16F);

                int foamGroups = (foamRes + 15) / 16;
                s_FoamComputeShader->dispatchCompute(foamGroups, foamGroups, 1, false);
                glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

                std::swap(s_FoamBufferA, s_FoamBufferB);
                s_PrevCameraXZ = currentCameraXZ;
            }
        } else {
            s_FoamAccumulatedDt = 0.0f;
            s_FoamFrameCounter = 0;
        }
    }
    if (s_WaterPerfEnabled) {
        auto cpuEnd = std::chrono::high_resolution_clock::now();
        s_LastWaterTimings.UpdateCpuMs = std::chrono::duration<double, std::milli>(cpuEnd - cpuStart).count();
        glQueryCounter(ts[6], GL_TIMESTAMP);
        uint64_t t[7] = { 0 };
        for (int i = 0; i < 7; ++i) {
            glGetQueryObjectui64v(ts[i], GL_QUERY_RESULT, &t[i]);
        }
        glDeleteQueries(7, ts);
        s_LastWaterTimings.QuadTreeGpuMs   = static_cast<double>(t[1] - t[0]) * 1e-6;
        s_LastWaterTimings.FFTGpuMs        = static_cast<double>(t[3] - t[2]) * 1e-6;
        s_LastWaterTimings.PointQueryGpuMs = static_cast<double>(t[4] - t[3]) * 1e-6;
        s_LastWaterTimings.WaterFieldGpuMs = static_cast<double>(t[5] - t[4]) * 1e-6;
        s_LastWaterTimings.FoamGpuMs       = static_cast<double>(t[6] - t[5]) * 1e-6;
        s_LastWaterTimings.UpdateTotalGpuMs = static_cast<double>(t[6] - t[0]) * 1e-6;
    }
}
void WaterSystem::RefreshWaterField(const Camera* camera, bool forceFullUpdate) {
    if (!camera || !s_WaterFieldComputeShader || !s_WaterFieldTexture || !s_WaterRegistrySSBO) return;

    if (forceFullUpdate) {
        s_DirtyRegions.clear();
        s_DirtyRegions.push_back({glm::vec2(-FLT_MAX), glm::vec2(FLT_MAX)});
    }

    glm::vec2 currentCameraXZ = glm::vec2(camera->getPosition().x, camera->getPosition().z);
    float extent = std::max(s_ScalabilitySettings.WaterFieldExtent, 1.0f);
    int wfRes = std::max(s_ScalabilitySettings.WaterFieldResolution, 1);
    float texelSize = extent / (float)wfRes;

    // Grid snapping
    glm::vec2 snappedCamera = glm::floor(currentCameraXZ / texelSize) * texelSize;
    glm::vec4 zoneBounds = glm::vec4(snappedCamera.x - extent * 0.5f, snappedCamera.y - extent * 0.5f, extent, extent);

    // If camera moved, we have new regions to update
    if (snappedCamera != s_WaterFieldGridOrigin) {
        glm::vec2 diff = snappedCamera - s_WaterFieldGridOrigin;
        glm::ivec2 texDiff = glm::ivec2(glm::round(diff / texelSize));

        s_WaterFieldGridOrigin = snappedCamera;
        s_WaterFieldTexOffset = (s_WaterFieldTexOffset + texDiff) % wfRes;
        if (s_WaterFieldTexOffset.x < 0) s_WaterFieldTexOffset.x += wfRes;
        if (s_WaterFieldTexOffset.y < 0) s_WaterFieldTexOffset.y += wfRes;

        if (!forceFullUpdate) {
            if (glm::abs(texDiff.x) >= wfRes || glm::abs(texDiff.y) >= wfRes) {
                MarkRegionDirty(glm::vec2(-FLT_MAX), glm::vec2(FLT_MAX));
            } else {
                if (texDiff.x > 0) {
                    MarkRegionDirty(glm::vec2(zoneBounds.x + extent - texDiff.x * texelSize, zoneBounds.y),
                                    glm::vec2(zoneBounds.x + extent, zoneBounds.y + extent));
                } else if (texDiff.x < 0) {
                    MarkRegionDirty(glm::vec2(zoneBounds.x, zoneBounds.y),
                                    glm::vec2(zoneBounds.x - texDiff.x * texelSize, zoneBounds.y + extent));
                }

                if (texDiff.y > 0) {
                    MarkRegionDirty(glm::vec2(zoneBounds.x, zoneBounds.y + extent - texDiff.y * texelSize),
                                    glm::vec2(zoneBounds.x + extent, zoneBounds.y + extent));
                } else if (texDiff.y < 0) {
                    MarkRegionDirty(glm::vec2(zoneBounds.x, zoneBounds.y),
                                    glm::vec2(zoneBounds.x + extent, zoneBounds.y - texDiff.y * texelSize));
                }
            }
        }
    }

    if (s_DirtyRegions.empty()) return;

    s_WaterFieldComputeShader->use();
    s_WaterFieldComputeShader->setVec4("u_ZoneBounds", zoneBounds);
    s_WaterFieldComputeShader->setInt("u_BodyCount", (int)s_GPUDataCache.size());
    glUniform2i(glGetUniformLocation(s_WaterFieldComputeShader->getID(), "u_TexOffset"), s_WaterFieldTexOffset.x, s_WaterFieldTexOffset.y);

    const uint32_t groundDepthTex = Renderer::GetWaterGroundDepthTexture();
    const bool hasGroundDepth = (groundDepthTex != 0) && Renderer::IsWaterGroundDepthValid();
    s_WaterFieldComputeShader->setBool("u_HasGroundDepth", hasGroundDepth);
    if (hasGroundDepth) {
        s_WaterFieldComputeShader->setVec4("u_GroundDepthBounds", Renderer::GetWaterGroundDepthBounds());
        s_WaterFieldComputeShader->setVec2("u_GroundDepthRange", Renderer::GetWaterGroundDepthRange());
        glBindTextureUnit(1, groundDepthTex);
        s_WaterFieldComputeShader->setInt("u_WaterGroundDepthTex", 1);
    }

    s_WaterRegistrySSBO->Bind();
    glBindImageTexture(0, s_WaterFieldTexture, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);

    int regionsProcessed = 0;
    std::vector<WaterDirtyRegion> remainingRegions;

    for (const auto& region : s_DirtyRegions) {
        if (regionsProcessed >= s_ScalabilitySettings.MaxDirtyRegionsPerFrame) {
            remainingRegions.push_back(region);
            continue;
        }

        float rMinX = glm::max(region.MinXZ.x, zoneBounds.x);
        float rMinZ = glm::max(region.MinXZ.y, zoneBounds.y);
        float rMaxX = glm::min(region.MaxXZ.x, zoneBounds.x + extent);
        float rMaxZ = glm::min(region.MaxXZ.y, zoneBounds.y + extent);

        if (rMinX >= rMaxX || rMinZ >= rMaxZ) continue;

        int tMinX = glm::max(0, (int)glm::floor((rMinX - zoneBounds.x) / texelSize));
        int tMinZ = glm::max(0, (int)glm::floor((rMinZ - zoneBounds.y) / texelSize));
        int tMaxX = glm::min(wfRes, (int)glm::ceil((rMaxX - zoneBounds.x) / texelSize));
        int tMaxZ = glm::min(wfRes, (int)glm::ceil((rMaxZ - zoneBounds.y) / texelSize));

        if (tMinX >= tMaxX || tMinZ >= tMaxZ) continue;

        glUniform2i(glGetUniformLocation(s_WaterFieldComputeShader->getID(), "u_UpdateMin"), tMinX, tMinZ);
        glUniform2i(glGetUniformLocation(s_WaterFieldComputeShader->getID(), "u_UpdateMax"), tMaxX, tMaxZ);

        int dispX = (tMaxX - tMinX + 15) / 16;
        int dispY = (tMaxZ - tMinZ + 15) / 16;

        s_WaterFieldComputeShader->dispatchCompute(dispX, dispY, 1, false);
        regionsProcessed++;
    }

    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    if (hasGroundDepth) {
        glBindTextureUnit(1, 0);
    }
    s_DirtyRegions = remainingRegions;
}

void WaterSystem::Draw(Scene* scene, const Camera* camera, uint32_t sceneDepthTex, uint32_t sceneColorTex) {
    if (!scene || !camera || !s_WaterRegistrySSBO) return;
    auto cpuStart = std::chrono::high_resolution_clock::now();
    GLuint ts[2] = { 0, 0 };
    if (s_WaterPerfEnabled) {
        glGenQueries(2, ts);
        glQueryCounter(ts[0], GL_TIMESTAMP);
    }

    auto view = scene->GetRegistry().view<WaterBodyComponent, WaterSurfaceComponent, TransformComponent>();
    if (view.begin() == view.end()) return;

    if (Renderer::ConsumeWaterGroundDepthUpdated()) {
        RefreshWaterField(camera, true);
    }

    const bool useDeferredHalfResSSR =
        s_ScalabilitySettings.EnableSSR &&
        s_ScalabilitySettings.SSRMaxSteps > 0 &&
        ((s_DebugSettings.ActiveModes & (1u << 12)) == 0) &&
        s_WaterSSRShader && s_WaterSSRShader->isValid() &&
        s_WaterSSRCompositeShader && s_WaterSSRCompositeShader->isValid();

    if (useDeferredHalfResSSR) {
        Renderer::BuildHiZPyramid();
        Renderer::BeginWaterSSRAttachments();
    }

    s_WaterRegistrySSBO->Bind();
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    
    // MED-02: Stencil tagging
    glEnable(GL_STENCIL_TEST);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glStencilFunc(GL_ALWAYS, STENCIL_WATER, 0xFF);
    glStencilMask(0xFF);

    uint32_t finalDepth = sceneDepthTex ? sceneDepthTex : Renderer::GetSceneDepthCopy();
    uint32_t finalColor = sceneColorTex ? sceneColorTex : Renderer::GetSceneColorCopy();

    // Conservative crest margin (meters) + near-plane padding (meters) so Ocean switches
    // to the underwater-capable variant before wave troughs/crests clip the near plane.
    constexpr float kUnderwaterVariantAmplitudeMultiplier = 4.0f;
    constexpr float kUnderwaterVariantMinCrestMeters = 1.5f;
    constexpr float kUnderwaterVariantSafetyMarginMeters = 0.5f;

    const float camY = camera->getPosition().y;
    const float camSurfaceY = WaterSystem::GetHeightAt(
        glm::vec2(camera->getPosition().x, camera->getPosition().z),
        s_Time,
        scene);
    const float maxWaveMargin =
        std::max(s_FFTSettings.GlobalAmplitude * kUnderwaterVariantAmplitudeMultiplier,
                 kUnderwaterVariantMinCrestMeters) +
        kUnderwaterVariantSafetyMarginMeters;
    const bool isCamUnderwater = (camY < camSurfaceY);
    const bool isCameraNearOrBelowWater = (camY <= camSurfaceY + maxWaveMargin);

    for (auto entity : view) {
        auto [body, surface, transform] = view.get<WaterBodyComponent, WaterSurfaceComponent, TransformComponent>(entity);
        if (!surface.MeshData || !surface.MaterialData) continue;
        
        static bool firstDraw = true;
        if (firstDraw) { std::cout << "[WaterSystem] DRAWING WATER ENTITY!\n"; firstDraw = false; }
        auto shader = SelectWaterShaderVariant(body.Type, isCameraNearOrBelowWater);
        if (!shader) {
            shader = surface.MaterialData->GetShader();
            static bool loggedFallback = false;
            if (!loggedFallback) {
                std::cerr << "[WaterSystem] WARNING: Selected Water.frag variant unavailable; "
                             "falling back to Material shader.\n";
                loggedFallback = true;
            }
        }
        if (!shader || !shader->isValid()) continue;

        shader->use();
        shader->setMat4("u_ViewMatrix", camera->getViewMatrix());
        shader->setMat4("u_ProjectionMatrix", camera->getProjectionMatrix());
        shader->setBool("u_EnableSSR", s_ScalabilitySettings.EnableSSR);
        shader->setInt("u_SSRMaxSteps", s_ScalabilitySettings.SSRMaxSteps);
        shader->setFloat("u_SSRMaxDistance", s_ScalabilitySettings.SSRMaxDistance);
        shader->setBool("u_UseDeferredSSR", useDeferredHalfResSSR);
        shader->setBool("u_EnableFoam", s_ScalabilitySettings.EnableFoam);
        shader->setFloat("u_LODScale", s_ScalabilitySettings.TileLODBias);
        // Surface shader uses full body extinction (1.0) so shallow submerged objects
        // viewed from above show proper absorption; UnderwaterPostProcess scales by UnderwaterVisibility.
        shader->setFloat("u_UnderwaterVisibility", 1.0f);
        
        shader->setBool("u_CameraIsUnderwater", isCamUnderwater);
        shader->setFloat("u_DebugWaveAmpScale", s_DebugSettings.WaveAmpScale);
        shader->setFloat("u_DebugWaveLambda", s_DebugSettings.WaveLambda);
        shader->setVec3("u_CascadeAmpMultiplier", s_FFTSettings.AmpMultiplier);
        shader->setFloat("u_GlobalAmpMultiplier", s_FFTSettings.GlobalAmplitude);
        shader->setFloat("u_Choppiness", s_FFTSettings.Choppiness);
        shader->setFloat("u_FFTResolution", static_cast<float>(s_FFTSize));
        
        if (s_Cascades.size() > 0) {
            shader->setFloat("u_CascadeLength0", s_Cascades[0].Length);
        }
        if (s_Cascades.size() > 1) {
            shader->setFloat("u_CascadeLength1", s_Cascades[1].Length);
        }
        if (s_Cascades.size() > 2) {
            shader->setFloat("u_CascadeLength2", s_Cascades[2].Length);
        }
        if (scene && scene->GetEnvironment()) {
            shader->setVec3("u_SunDirection", scene->GetEnvironment()->GetSunDirection());
        } else {
            shader->setVec3("u_SunDirection", glm::normalize(glm::vec3(0.4f, 0.7f, 0.3f)));
        }

        float wfExtent = std::max(s_ScalabilitySettings.WaterFieldExtent, 1.0f);
        shader->setVec4("u_WaterFieldBounds", glm::vec4(s_WaterFieldGridOrigin.x - wfExtent * 0.5f, s_WaterFieldGridOrigin.y - wfExtent * 0.5f, wfExtent, wfExtent));
        shader->setVec2("u_WaterFieldTexOffset", glm::vec2(s_WaterFieldTexOffset.x / (float)s_ScalabilitySettings.WaterFieldResolution, s_WaterFieldTexOffset.y / (float)s_ScalabilitySettings.WaterFieldResolution));
        shader->setFloat("u_FoamAreaSize", s_ScalabilitySettings.FoamAreaSize);
        shader->setFloat("u_DeltaTime", s_LastDeltaTime);
        
        // Apply material bindings using the active variant shader (avoid overriding GL program)
        surface.MaterialData->Apply(shader);
        
        // Fix texture bindings that might have been overwritten by Material::Apply
        // Water system has a fixed binding layout for the first 9 slots.
        auto normTex = surface.MaterialData->GetTexture("u_NormalMap");
        if (normTex) {
            glBindTextureUnit(10, normTex->getRendererID());
            shader->setInt("u_NormalMap", 10);
            shader->setInt("WATER_NORMAL_MAP", 1);
        } else {
            shader->setInt("WATER_NORMAL_MAP", 0);
        }
        
        // Re-bind fixed water textures just in case Material::Apply touched them
        if (s_Cascades.size() > 0) {
            glBindTextureUnit(0, s_Cascades[0].DispPingTexID);
            glBindTextureUnit(1, s_Cascades[0].DerivPingTexID);
            glBindTextureUnit(13, s_Cascades[0].PrevDispTexID);
        }
        if (s_Cascades.size() >= 2) {
            glBindTextureUnit(2, s_Cascades[1].DispPingTexID);
            glBindTextureUnit(3, s_Cascades[1].DerivPingTexID);
            glBindTextureUnit(14, s_Cascades[1].PrevDispTexID);
        }
        if (s_Cascades.size() >= 3) {
            glBindTextureUnit(11, s_Cascades[2].DispPingTexID);
            glBindTextureUnit(12, s_Cascades[2].DerivPingTexID);
            glBindTextureUnit(15, s_Cascades[2].PrevDispTexID);
        }
        glBindTextureUnit(4, s_WaterFieldTexture);
        glBindTextureUnit(5, s_FoamBufferA);
        glBindTextureUnit(6, finalColor);
        glBindTextureUnit(7, finalDepth);
        glBindTextureUnit(9, s_RippleNormalMap);
        glBindTextureUnit(16, s_CausticsLUT);
        
        // Pass body index
        shader->setInt("u_BodyIndex", body.BodyIndex);
        
        // Pass debug flags
        shader->setInt("u_DebugModes", static_cast<int>(s_DebugSettings.ActiveModes));
        if (body.Type == WaterBodyType::River && surface.FlowMapTextureID != 0) {
            glBindTextureUnit(8, surface.FlowMapTextureID);
        }
        auto* river = scene->GetRegistry().try_get<RiverSplineComponent>(entity);
        auto* waterfall = scene->GetRegistry().try_get<WaterfallComponent>(entity);
        shader->setFloat("u_RiverBankFalloff", river ? river->BankFalloff : 0.45f);
        shader->setFloat("u_WaterfallTurbulence", waterfall ? waterfall->Turbulence : 0.2f);
        shader->setFloat("u_WaterfallFoamIntensity", waterfall ? waterfall->FoamIntensity : 1.0f);
        shader->setFloat("u_Time", s_Time);
        shader->setVec2("u_CameraNearFar", glm::vec2(camera->getNear(), camera->getFar()));
        
        // standard matrices
        shader->setMat4("u_ModelMatrix", transform.WorldMatrix);
        shader->setMat4("u_PrevModelMatrix", transform.PrevWorldMatrix);
        
        surface.MeshData->GetVertexArray()->Bind();
        if (body.Type == WaterBodyType::Waterfall || body.Type == WaterBodyType::Lake || body.Type == WaterBodyType::River) {
            glDrawElements(GL_TRIANGLES, surface.MeshData->GetVertexArray()->GetIndexBuffer()->GetCount(), GL_UNSIGNED_INT, 0);
        } else {
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, body.IndirectDrawBuffer);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, body.InstanceBuffer);
            glDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, (void*)0);
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        }
        surface.MeshData->GetVertexArray()->Unbind();
    }
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    
    // Disable stencil or reset
    glStencilMask(0x00);
    glDisable(GL_STENCIL_TEST);

    if (useDeferredHalfResSSR) {
        Renderer::EndWaterSSRAttachments();
        glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT);

        const uint32_t fullW = Renderer::GetWidth();
        const uint32_t fullH = Renderer::GetHeight();
        if (fullW > 0 && fullH > 0) {
            const int halfW = std::max(1, static_cast<int>(fullW / 2));
            const int halfH = std::max(1, static_cast<int>(fullH / 2));

            // 1. Half-res Hi-Z SSR raymarch
            s_WaterSSRShader->use();
            glBindImageTexture(0, Renderer::GetHalfResSSRTexture(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
            glBindTextureUnit(1, Renderer::GetWaterSSRAuxTexture());
            glBindTextureUnit(2, Renderer::GetMainDepthTexture());
            glBindTextureUnit(3, Renderer::GetHiZDepthTexture());
            glBindTextureUnit(4, finalDepth);
            glBindTextureUnit(5, finalColor);

            const glm::mat4 viewMat = camera->getViewMatrix();
            const glm::mat4 projMat = camera->getProjectionMatrix();
            s_WaterSSRShader->setMat4("u_ViewMatrix", viewMat);
            s_WaterSSRShader->setMat4("u_ProjectionMatrix", projMat);
            s_WaterSSRShader->setMat4("u_InvViewProj", glm::inverse(projMat * viewMat));
            s_WaterSSRShader->setVec2("u_CameraNearFar", glm::vec2(camera->getNear(), camera->getFar()));
            glUniform2i(glGetUniformLocation(s_WaterSSRShader->getID(), "u_HalfResSize"), halfW, halfH);
            s_WaterSSRShader->setInt("u_HiZMipCount", Renderer::GetHiZMipCount());
            s_WaterSSRShader->setInt("u_SSRMaxSteps", s_ScalabilitySettings.SSRMaxSteps);
            s_WaterSSRShader->setFloat("u_SSRMaxDistance", s_ScalabilitySettings.SSRMaxDistance);

            s_WaterSSRShader->dispatchCompute((halfW + 7) / 8, (halfH + 7) / 8, 1, false);
            glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

            // 2. Full-res bilateral SSR composite into MainColor
            s_WaterSSRCompositeShader->use();
            glBindImageTexture(0, Renderer::GetMainColorTexture(), 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA16F);
            glBindTextureUnit(1, Renderer::GetHalfResSSRTexture());
            glBindTextureUnit(2, Renderer::GetWaterSSRAuxTexture());
            glBindTextureUnit(3, Renderer::GetWaterEnvFallbackTexture());

            s_WaterSSRCompositeShader->dispatchCompute(
                (static_cast<int>(fullW) + 15) / 16,
                (static_cast<int>(fullH) + 15) / 16,
                1,
                false);
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT);
            glBindImageTexture(0, 0, 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA16F);
        }
    }

    if (s_WaterPerfEnabled) {
        auto cpuEnd = std::chrono::high_resolution_clock::now();
        s_LastWaterTimings.DrawCpuMs = std::chrono::duration<double, std::milli>(cpuEnd - cpuStart).count();
        glQueryCounter(ts[1], GL_TIMESTAMP);
        uint64_t t[2] = { 0, 0 };
        glGetQueryObjectui64v(ts[0], GL_QUERY_RESULT, &t[0]);
        glGetQueryObjectui64v(ts[1], GL_QUERY_RESULT, &t[1]);
        glDeleteQueries(2, ts);
        s_LastWaterTimings.DrawGpuMs = static_cast<double>(t[1] - t[0]) * 1e-6;
    }
}
namespace {
int SelectActiveWaterBody(const std::vector<WaterBodyGPUData>& cache, const glm::vec2& worldXZ) {
    int bestBodyIndex = -1;
    int bestPriority = -999999;

    for (size_t i = 0; i < cache.size(); ++i) {
        const auto& body = cache[i];
        int bodyType = body.BodyMeta.x;
        if (bodyType == 5) continue; // Exclude waterfalls

        bool inside = true;
        if (bodyType != 0) { // Not ocean
            glm::vec4 bounds = body.BoundsXZ;
            float pad = 1.0f;
            if (worldXZ.x < bounds.x - pad || worldXZ.x > bounds.z + pad ||
                worldXZ.y < bounds.y - pad || worldXZ.y > bounds.w + pad) {
                inside = false;
            }
        }

        int priority = body.BodyMeta.y;
        bool takesPriority = false;
        if (priority > bestPriority) {
            takesPriority = true;
        } else if (priority == bestPriority) {
            if (bestBodyIndex < 0 || static_cast<int>(i) < bestBodyIndex) {
                takesPriority = true;
            }
        }

        if (inside && takesPriority) {
            bestPriority = priority;
            bestBodyIndex = static_cast<int>(i);
        }
    }
    return bestBodyIndex;
}

// CPU Gerstner evaluation must stay in sync with EvaluateGerstnerSwell and EvaluateGerstnerNormal in WaterCommon.glsl / Water.vert.
void EvaluateGerstnerAtRestXZ(
    const WaterBodyGPUData& body,
    const glm::vec2& restXZ,
    float time,
    glm::vec3& outDisp,
    glm::vec3& outNormal)
{
    constexpr float kPi = 3.14159265f;
    constexpr float kTwoPi = 2.0f * kPi;
    constexpr float kGravity = 9.81f;
    constexpr float kMaxTroughDepth = 1.25f;

    outDisp = glm::vec3(0.0f);
    glm::vec3 binormal(1.0f, 0.0f, 0.0f);
    glm::vec3 tangent(0.0f, 0.0f, 1.0f);

    const int waveCount = body.BodyMeta.z;
    const float depth = (body.DepthParams.z >= 0.0f) ? body.DepthParams.z : 100.0f;
    const float safeDepth = std::max(depth, 0.0f);
    const float falloff = std::max(0.01f, body.DepthParams.y);
    const float scale = std::max(falloff * 0.1f, 0.5f);
    const float expAtten = 1.0f - std::exp(-safeDepth / scale);
    const float tSafety = std::clamp(safeDepth / 1.5f, 0.0f, 1.0f);
    const float shoreSafety = tSafety * tSafety * (3.0f - 2.0f * tSafety);
    const float attenuation = expAtten * shoreSafety;

    for (int i = 0; i < waveCount; ++i) {
        const glm::vec4 dirData = body.GerstnerDir[i];
        const float wavelength = dirData.z;
        if (wavelength <= 0.01f) continue;

        const glm::vec2 rawDir(dirData.x, dirData.y);
        const float dirLenSq = glm::dot(rawDir, rawDir);
        const glm::vec2 dir = (dirLenSq > 1e-8f) ? (rawDir / std::sqrt(dirLenSq)) : glm::vec2(1.0f, 0.0f);

        const float steepness = body.GerstnerSteep[i].x;
        const float amp = dirData.w * attenuation;

        const float k = kTwoPi / wavelength;
        const float speed = std::sqrt(kGravity * k);
        const float phase = glm::dot(restXZ, dir) * k - time * speed;

        const float s = std::sin(phase);
        const float c = std::cos(phase);

        const float dy = c * amp;
        const float shapedY = (dy >= 0.0f) ? dy : -kMaxTroughDepth * (1.0f - std::exp(dy / kMaxTroughDepth));
        const float reshapeSlope = (dy >= 0.0f) ? 1.0f : std::exp(dy / kMaxTroughDepth);

        outDisp.x += -dir.x * s * amp * steepness;
        outDisp.y += shapedY;
        outDisp.z += -dir.y * s * amp * steepness;

        const float dY = amp * k * s * reshapeSlope;
        const float dXZ = steepness * amp * k * c;

        binormal.x -= dir.x * dir.x * dXZ;
        binormal.y -= dir.x * dY;
        binormal.z -= dir.x * dir.y * dXZ;

        tangent.x -= dir.x * dir.y * dXZ;
        tangent.y -= dir.y * dY;
        tangent.z -= dir.y * dir.y * dXZ;
    }

    const glm::vec3 crossN = glm::cross(tangent, binormal);
    const float crossLenSq = glm::dot(crossN, crossN);
    outNormal = (crossLenSq > 1e-10f) ? (crossN / std::sqrt(crossLenSq)) : glm::vec3(0.0f, 1.0f, 0.0f);
}

void EvaluateRiverAtXZ(
    int bodyIndex,
    const glm::vec2& worldXZ,
    glm::vec2& outFlowVelocity,
    glm::vec3& outPlaneNormal)
{
    outFlowVelocity = glm::vec2(0.0f);
    outPlaneNormal = glm::vec3(0.0f, 1.0f, 0.0f);

    if (bodyIndex < 0 || static_cast<size_t>(bodyIndex) >= s_RiverCache.size()) return;
    const CachedRiverData& cached = s_RiverCache[bodyIndex];
    if (!cached.Valid || cached.Spline.Points.size() < 2) return;

    float minDistSq = FLT_MAX;
    glm::vec2 bestFlow(0.0f);
    glm::vec3 bestNormal(0.0f, 1.0f, 0.0f);

    for (size_t i = 0; i + 1 < cached.Spline.Points.size(); ++i) {
        const auto& pt1 = cached.Spline.Points[i];
        const auto& pt2 = cached.Spline.Points[i + 1];

        const glm::vec3 p1W = glm::vec3(cached.WorldMatrix * glm::vec4(pt1.Position, 1.0f));
        const glm::vec3 p2W = glm::vec3(cached.WorldMatrix * glm::vec4(pt2.Position, 1.0f));

        const glm::vec2 p1XZ(p1W.x, p1W.z);
        const glm::vec2 p2XZ(p2W.x, p2W.z);
        const glm::vec2 segXZ = p2XZ - p1XZ;
        const float segLenSq = glm::dot(segXZ, segXZ);
        if (segLenSq < 1e-8f) continue;

        const float t = glm::clamp(glm::dot(worldXZ - p1XZ, segXZ) / segLenSq, 0.0f, 1.0f);
        const glm::vec2 closestXZ = p1XZ + segXZ * t;
        const glm::vec2 diff = worldXZ - closestXZ;
        const float distSq = glm::dot(diff, diff);

        if (distSq < minDistSq) {
            minDistSq = distSq;
            const glm::vec2 tangentXZ = segXZ / std::sqrt(segLenSq);
            const float speed = glm::mix(pt1.FlowSpeed, pt2.FlowSpeed, t);
            bestFlow = tangentXZ * speed;

            const glm::vec3 seg3D = p2W - p1W;
            const float len3DSq = glm::dot(seg3D, seg3D);
            if (len3DSq > 1e-8f) {
                const glm::vec3 tangent3D = seg3D / std::sqrt(len3DSq);
                const glm::vec3 right = glm::cross(tangent3D, glm::vec3(0.0f, 1.0f, 0.0f));
                const float rightLenSq = glm::dot(right, right);
                if (rightLenSq > 1e-8f) {
                    const glm::vec3 n = glm::cross(right / std::sqrt(rightLenSq), tangent3D);
                    const float nLenSq = glm::dot(n, n);
                    if (nLenSq > 1e-8f) {
                        bestNormal = n / std::sqrt(nLenSq);
                    }
                }
            }
        }
    }

    outFlowVelocity = bestFlow;
    outPlaneNormal = bestNormal;
}

WaterSystem::WaterSurfaceSample EvaluateBodyTier1Sample(
    const std::vector<WaterBodyGPUData>& cache,
    const glm::vec2& worldXZ,
    float time)
{
    WaterSystem::WaterSurfaceSample sample;
    sample.BodyIndex = SelectActiveWaterBody(cache, worldXZ);
    if (sample.BodyIndex < 0) return sample;

    const WaterBodyGPUData& body = cache[sample.BodyIndex];
    const float surfaceZ = body.DepthParams.w;

    // Solve restXZ = worldXZ - disp(restXZ).xz via Picard fixed-point iteration
    // (capped at 6 iterations or 1e-5 m horizontal tolerance).
    constexpr int kMaxPicardIters = 6;
    constexpr float kPicardTolSq = 1e-10f;

    glm::vec2 restXZ = worldXZ;
    glm::vec3 disp(0.0f);
    glm::vec3 normal(0.0f, 1.0f, 0.0f);

    if (body.BodyMeta.z > 0) {
        for (int iter = 0; iter < kMaxPicardIters; ++iter) {
            EvaluateGerstnerAtRestXZ(body, restXZ, time, disp, normal);
            const glm::vec2 nextRestXZ = worldXZ - glm::vec2(disp.x, disp.z);
            const glm::vec2 delta = nextRestXZ - restXZ;
            restXZ = nextRestXZ;
            if (glm::dot(delta, delta) < kPicardTolSq) break;
        }
        // Final evaluation at converged restXZ so height and normal share one consistent sample.
        EvaluateGerstnerAtRestXZ(body, restXZ, time, disp, normal);
    }

    sample.Height = surfaceZ + disp.y;
    sample.Normal = normal;

    if (body.BodyMeta.x == 2) { // WaterBodyType::River
        glm::vec2 flowVel(0.0f);
        glm::vec3 riverPlaneN(0.0f, 1.0f, 0.0f);
        EvaluateRiverAtXZ(sample.BodyIndex, worldXZ, flowVel, riverPlaneN);
        sample.FlowVelocity = flowVel;
        if (body.BodyMeta.z == 0) {
            sample.Normal = riverPlaneN;
        }
    }

    sample.Valid = true;
    return sample;
}
} // namespace

uint32_t WaterSystem::GetOrCreateStableQueryID(uint64_t stableKey) {
    auto it = s_StableKeyToQueryID.find(stableKey);
    if (it != s_StableKeyToQueryID.end()) {
        return it->second;
    }
    const uint32_t id = s_NextStableQueryID++;
    if (s_NextStableQueryID > 0x7FFFFFFFu || s_NextStableQueryID == 0) {
        s_NextStableQueryID = 1;
    }
    s_StableKeyToQueryID.emplace(stableKey, id);
    return id;
}

void WaterSystem::QueryWaterSurface(const glm::vec2* worldXZ, WaterSurfaceSample* out, size_t count, float time, const uint64_t* queryKeys) {
    if (!worldXZ || !out || count == 0) return;

    if (s_GPUDataCache.empty()) {
        for (size_t i = 0; i < count; ++i) {
            out[i] = WaterSurfaceSample{};
        }
        return;
    }

    const uint32_t batchIdx = (queryKeys == nullptr) ? s_FrameQueryBatchIndex++ : 0;
    constexpr float kMaxQueryDriftMeters = 2.0f;

    for (size_t i = 0; i < count; ++i) {
        // Tier 1 fallback (also resolves BodyIndex, River FlowVelocity, and non-Ocean bodies)
        WaterSurfaceSample sample = EvaluateBodyTier1Sample(s_GPUDataCache, worldXZ[i], time);

        if (sample.Valid && sample.BodyIndex >= 0 &&
            static_cast<size_t>(sample.BodyIndex) < s_GPUDataCache.size()) {
            const WaterBodyGPUData& body = s_GPUDataCache[sample.BodyIndex];
            // Tier 2: Ocean with FFT enabled uses async GPU point query results when ready
            if (body.BodyMeta.x == 0 && body.BodyMeta.w != 0 && s_OceanPointQueryShader) {
                const uint32_t queryID = (queryKeys != nullptr)
                    ? GetOrCreateStableQueryID(queryKeys[i])
                    : (0x80000000u | ((batchIdx << 16) | static_cast<uint32_t>(i & 0xFFFFu)));

                // Queue this point for the next GPU dispatch (update if same QueryID already queued)
                bool updatedExisting = false;
                for (auto& pending : s_PendingOceanQueries) {
                    if (pending.QueryID == queryID) {
                        pending.WorldXZ = worldXZ[i];
                        pending.BodyIndex = sample.BodyIndex;
                        updatedExisting = true;
                        break;
                    }
                }
                if (!updatedExisting) {
                    s_PendingOceanQueries.push_back(OceanPointQueryInGPU{ worldXZ[i], queryID, sample.BodyIndex });
                }

                // Match completed GPU result by stable QueryID with spatial drift guard
                auto it = s_CompletedOceanQueries.find(queryID);
                if (it != s_CompletedOceanQueries.end() && it->second.Valid) {
                    const glm::vec2 deltaXZ = worldXZ[i] - it->second.SubmittedXZ;
                    const float drift = glm::length(deltaXZ);
                    if (drift <= kMaxQueryDriftMeters) {
                        const glm::vec3& n = it->second.SmoothedNormal;
                        // Spatial slope correction for horizontal object motion between submission and arrival
                        float slopeCorrection = 0.0f;
                        if (n.y > 0.1f) {
                            const glm::vec2 slope(-n.x / n.y, -n.z / n.y);
                            slopeCorrection = glm::dot(slope, deltaXZ);
                        }
                        sample.Height = it->second.SmoothedHeight + slopeCorrection;
                        sample.Normal = n;
                    }
                }
            }
        }

        out[i] = sample;
    }
}

float WaterSystem::GetHeightAt(const glm::vec2& worldXZ, float time, Scene* scene) {
    WaterSurfaceSample sample;
    QueryWaterSurface(&worldXZ, &sample, 1, time);
    return sample.Valid ? sample.Height : -FLT_MAX;
}

WaterSystem::UnderwaterDiagnostics WaterSystem::GetUnderwaterDiagnostics(const Camera* camera) {
    UnderwaterDiagnostics diag;
    if (!camera) return diag;

    glm::vec3 camPos = camera->getPosition();
    diag.CameraY = camPos.y;

    const glm::vec2 camXZ(camPos.x, camPos.z);
    WaterSurfaceSample sample;
    QueryWaterSurface(&camXZ, &sample, 1, s_Time);
    diag.SelectedBodyIndex = sample.BodyIndex;
    if (sample.Valid) {
        diag.TrueWaterY = sample.Height; // Note: GPU shader adds FFT displacement with 3-iter fixed-point solve
        diag.CamYMinusWaterY = camPos.y - diag.TrueWaterY;

        float nearPlane = camera->getNear();
        float fovY = glm::radians(camera->getFoV());
        float tanY = std::tan(fovY * 0.5f);
        float tanX = tanY * camera->getAspectRatio();
        diag.SubmersionMargin = nearPlane * std::sqrt(1.0f + tanX * tanX + tanY * tanY);

        float margin = std::max(diag.SubmersionMargin, 0.01f);
        diag.SubmersionFactor = glm::clamp((diag.TrueWaterY + margin - camPos.y) / margin, 0.0f, 1.0f);
    }

    return diag;
}

WaterSystem::FFTStats WaterSystem::GetCascade0Stats() {
    FFTStats stats;
    stats.Resolution = s_FFTSize;
    if (s_Cascades.empty() || s_Cascades[0].DispPingTexID == 0) return stats;

    std::vector<float> dispData(s_FFTSize * s_FFTSize * 4);
    glGetTextureSubImage(s_Cascades[0].DispPingTexID, 0, 0, 0, 0,
                         s_FFTSize, s_FFTSize, 1, GL_RGBA, GL_FLOAT,
                         dispData.size() * sizeof(float), dispData.data());

    std::vector<float> derivData(s_FFTSize * s_FFTSize * 4);
    glGetTextureSubImage(s_Cascades[0].DerivPingTexID, 0, 0, 0, 0,
                         s_FFTSize, s_FFTSize, 1, GL_RGBA, GL_FLOAT,
                         derivData.size() * sizeof(float), derivData.data());

    double sumH2 = 0.0;
    double sumGrad2 = 0.0;
    size_t count = s_FFTSize * s_FFTSize;
    for (size_t i = 0; i < count; ++i) {
        float h = dispData[i * 4 + 1]; // Dy
        sumH2 += (double)(h * h);

        float dYdx = dispData[i * 4 + 3];
        float dYdz = derivData[i * 4 + 0];
        sumGrad2 += (double)(dYdx * dYdx + dYdz * dYdz);
    }
    stats.RMSHeight = (float)std::sqrt(sumH2 / count);
    stats.RMSGrad = (float)std::sqrt(sumGrad2 / count);
    return stats;
}

WaterSystem::FoamBufferStats WaterSystem::GetFoamBufferStats() {
    FoamBufferStats stats;
    if (s_FoamBufferA == 0) return stats;
    int foamRes = std::max(s_ScalabilitySettings.FoamBufferResolution, 64);
    std::vector<float> data(static_cast<size_t>(foamRes) * foamRes);
    glGetTextureSubImage(s_FoamBufferA, 0, 0, 0, 0,
                         foamRes, foamRes, 1, GL_RED, GL_FLOAT,
                         data.size() * sizeof(float), data.data());
    double sum = 0.0;
    float maxV = 0.0f;
    for (float v : data) {
        sum += (double)v;
        if (v > maxV) maxV = v;
    }
    stats.MeanFoam = (float)(sum / (double)data.size());
    stats.MaxFoam = maxV;
    return stats;
}

void WaterSystem::ResetFoamBuffer() {
    float zero = 0.0f;
    if (s_FoamBufferA) glClearTexImage(s_FoamBufferA, 0, GL_RED, GL_FLOAT, &zero);
    if (s_FoamBufferB) glClearTexImage(s_FoamBufferB, 0, GL_RED, GL_FLOAT, &zero);
    s_FoamInitialized = false;
    s_FoamAccumulatedDt = 0.0f;
    s_FoamFrameCounter = 0;
}

void WaterSystem::Shutdown() {
    s_WaterRegistrySSBO.reset();
    s_UnderwaterProbeSSBO.reset();
    s_GPUDataCache.clear();
    s_RiverCache.clear();
    s_NextBodyIndex = 0;

    for (auto& c : s_Cascades) {
        if (c.H0TexID) glDeleteTextures(1, &c.H0TexID);
        if (c.H0MinusTexID) glDeleteTextures(1, &c.H0MinusTexID);
        if (c.HktDispTexID) glDeleteTextures(1, &c.HktDispTexID);
        if (c.HktDerivTexID) glDeleteTextures(1, &c.HktDerivTexID);
        if (c.DispPingTexID) glDeleteTextures(1, &c.DispPingTexID);
        if (c.DispPongTexID) glDeleteTextures(1, &c.DispPongTexID);
        if (c.PrevDispTexID) glDeleteTextures(1, &c.PrevDispTexID);
        if (c.DerivPingTexID) glDeleteTextures(1, &c.DerivPingTexID);
        if (c.DerivPongTexID) glDeleteTextures(1, &c.DerivPongTexID);
    }
    s_Cascades.clear();

    s_SpectrumInitShader.reset();
    s_SpectrumUpdateShader.reset();
    s_FFTSharedHorizShader.reset();
    s_FFTSharedVertShader.reset();
    s_FFTDownsampleShader.reset();
    s_ResetQuadtreeShader.reset();
    s_CullAndLODShader.reset();
    s_PrepareDispatchShader.reset();
    s_WaterFieldComputeShader.reset();
    s_FoamComputeShader.reset();
    s_UnderwaterProbeShader.reset();
    s_UnderwaterVolumetricShader.reset();
    s_UnderwaterCompositeShader.reset();
    s_OceanPointQueryShader.reset();
    s_WaterSSRShader.reset();
    s_WaterSSRCompositeShader.reset();
    for (auto& variant : s_WaterVariants) {
        variant.reset();
    }

    for (size_t s = 0; s < kPointQueryRingSize; ++s) {
        PointQueryRingSlot& slot = s_PointQueryRing[s];
        if (slot.Fence) {
            glDeleteSync(slot.Fence);
            slot.Fence = nullptr;
        }
        if (slot.InputSSBO) {
            glDeleteBuffers(1, &slot.InputSSBO);
            slot.InputSSBO = 0;
        }
        if (slot.OutputSSBO) {
            glDeleteBuffers(1, &slot.OutputSSBO);
            slot.OutputSSBO = 0;
        }
        slot.Capacity = 0;
        slot.Count = 0;
        slot.InFlight = false;
        slot.SubmittedXZ.clear();
    }
    s_PointQueryRingCursor = 0;
    s_PointQuerySeqCounter = 0;
    s_FrameQueryBatchIndex = 0;
    s_StableKeyToQueryID.clear();
    s_NextStableQueryID = 1;
    s_PendingOceanQueries.clear();
    s_CompletedOceanQueries.clear();

    if (s_DispatchArgsBuffer) {
        glDeleteBuffers(1, &s_DispatchArgsBuffer);
        s_DispatchArgsBuffer = 0;
    }
    s_BaseTileMesh.reset();

    if (s_WaterFieldTexture) {
        glDeleteTextures(1, &s_WaterFieldTexture);
        s_WaterFieldTexture = 0;
    }
    s_DirtyRegions.clear();

    if (s_FoamBufferA) {
        glDeleteTextures(1, &s_FoamBufferA);
        s_FoamBufferA = 0;
    }
    if (s_FoamBufferB) {
        glDeleteTextures(1, &s_FoamBufferB);
        s_FoamBufferB = 0;
    }
    s_FoamInitialized = false;
    s_FoamAccumulatedDt = 0.0f;
    s_FoamFrameCounter = 0;

    if (s_ShadowSampler) {
        glDeleteSamplers(1, &s_ShadowSampler);
        s_ShadowSampler = 0;
    }

    if (s_RippleNormalMap) {
        glDeleteTextures(1, &s_RippleNormalMap);
        s_RippleNormalMap = 0;
    }
    s_GenerateRippleMapShader.reset();
    s_GenerateRippleMipmapShader.reset();

    if (s_CausticsLUT) {
        glDeleteTextures(1, &s_CausticsLUT);
        s_CausticsLUT = 0;
    }
    s_GenerateCausticsLUTShader.reset();

    if (s_VolScatterTex) {
        glDeleteTextures(1, &s_VolScatterTex);
        s_VolScatterTex = 0;
    }
    if (s_VolTransTex) {
        glDeleteTextures(1, &s_VolTransTex);
        s_VolTransTex = 0;
    }
    s_VolTexWidth = 0;
    s_VolTexHeight = 0;
}
GameObject WaterSystem::CreateLake(Scene& scene, const std::string& name, const glm::vec3& position, const std::vector<glm::vec2>& boundaryPolygon, const WaterSurfaceComponent& surface, const WaveProfileComponent& wave) {
    auto lakeMat = std::make_shared<Material>(ResourceManager::GetWaterShader());
    lakeMat->SetTransparent(true);
    auto lakeMesh = GenerateLakePolygonMesh(boundaryPolygon);
    auto lakeObj = scene.CreateGameObject(name);
    WaterBodyComponent b;
    b.Type = WaterBodyType::Lake;
    b.BodyIndex = s_NextBodyIndex++;
    b.UsesInfiniteFoamBuffer = false;
    b.GenerateSeabed = false;
    b.SurfaceZ = position.y;
    
    glm::vec2 minXZ(1e9f);
    glm::vec2 maxXZ(-1e9f);
    for (const auto& pt : boundaryPolygon) {
        minXZ = glm::min(minXZ, pt);
        maxXZ = glm::max(maxXZ, pt);
    }
    b.LocalBoundsMin = glm::vec3(minXZ.x, 0, minXZ.y);
    b.LocalBoundsMax = glm::vec3(maxXZ.x, 0, maxXZ.y);

    lakeObj.AddComponent<WaterBodyComponent>(b);
    WaterSurfaceComponent s = surface;
    s.MeshData = lakeMesh;
    s.MaterialData = lakeMat;
    lakeObj.AddComponent<WaterSurfaceComponent>(s);
    lakeObj.AddComponent<WaveProfileComponent>(wave);
    lakeObj.GetTransform().LocalTransform.SetPosition(position);
    lakeObj.GetTransform().IsDirty = true;
    return lakeObj;
}
GameObject WaterSystem::CreateRiver(Scene& scene, const std::string& name, const glm::vec3& position, const RiverSplineComponent& spline, const WaterSurfaceComponent& surface) {
    auto riverMat = std::make_shared<Material>(ResourceManager::GetWaterShader());
    riverMat->SetTransparent(true);
    auto riverMesh = GenerateRiverMesh(spline);
    auto riverObj = scene.CreateGameObject(name);
    auto& trans = riverObj.GetComponent<TransformComponent>();
    trans.LocalTransform.SetPosition(position);
    
    WaterBodyComponent b;
    b.Type = spline.IsWaterfall ? WaterBodyType::Waterfall : WaterBodyType::River;
    b.BodyIndex = s_NextBodyIndex++;
    b.UsesInfiniteFoamBuffer = false;
    b.GenerateSeabed = false;
    b.SurfaceZ = position.y;
    
    // Calculate bounds for WIT v2
    glm::vec2 minXZ(1e9f);
    glm::vec2 maxXZ(-1e9f);
    for (const auto& pt : spline.Points) {
        minXZ.x = glm::min(minXZ.x, pt.Position.x - pt.Width);
        minXZ.y = glm::min(minXZ.y, pt.Position.z - pt.Width);
        maxXZ.x = glm::max(maxXZ.x, pt.Position.x + pt.Width);
        maxXZ.y = glm::max(maxXZ.y, pt.Position.z + pt.Width);
    }
    b.LocalBoundsMin = glm::vec3(minXZ.x, 0, minXZ.y);
    b.LocalBoundsMax = glm::vec3(maxXZ.x, 0, maxXZ.y);

    riverObj.AddComponent<WaterBodyComponent>(b);
    
    WaterSurfaceComponent s = surface;
    s.MeshData = riverMesh;
    s.MaterialData = riverMat;
    
    // Generate flow map
    glm::vec3 worldMin = position + b.LocalBoundsMin;
    glm::vec3 worldMax = position + b.LocalBoundsMax;
    s.FlowMapTextureID = GenerateRiverFlowMap(spline, 512, 512, worldMin, worldMax);
    
    riverObj.AddComponent<WaterSurfaceComponent>(s);
    riverObj.AddComponent<RiverSplineComponent>(spline);
    
    WaveProfileComponent wave;
    wave.ActiveGerstnerCount = 0; // River uses flow map, no Gerstner
    wave.UseGlobalFFT = false;
    riverObj.AddComponent<WaveProfileComponent>(wave);
    
    return riverObj;
}
}

namespace HuntEngine {
namespace {
struct UnderwaterSharedUniforms {
    float CascadeLength0 = 0.0f;
    float CascadeLength1 = 0.0f;
    float CascadeLength2 = 0.0f;
    int BodyCount = 0;
    float Time = 0.0f;
    int DebugModes = 0;
    glm::vec3 CascadeAmpMultiplier = glm::vec3(1.0f);
    float GlobalAmpMultiplier = 1.0f;
    float Choppiness = 1.0f;
    float SubmersionMargin = 0.0f;
    glm::vec4 WaterFieldBounds = glm::vec4(0.0f);
    glm::vec2 WaterFieldTexOffset = glm::vec2(0.0f);
    glm::vec3 CameraPos = glm::vec3(0.0f);
    glm::mat4 InverseViewProj = glm::mat4(1.0f);
    glm::vec3 UnderwaterTint = glm::vec3(1.0f);
    float UnderwaterFogDensity = 0.0f;
    bool EnableVolumetricFog = true;
    int VolumetricStepCount = 24;
    float UnderwaterVisibility = 0.25f;
    glm::vec3 ScatteringColor = glm::vec3(0.04f, 0.52f, 0.48f);
    glm::vec3 ExtinctionColor = glm::vec3(0.35f, 0.07f, 0.02f);
    glm::vec2 UnderwaterHorizonFade = glm::vec2(26.0f, 45.0f);
    glm::vec3 SunColor = glm::vec3(1.0f);
    glm::vec3 SunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
    bool UseSunShadows = false;
    std::array<glm::mat4, 4> SunShadowMatrices{};
    glm::vec3 SunCascadeFar = glm::vec3(0.0f);
    glm::ivec2 FullResSize = glm::ivec2(0);
    glm::ivec2 LowResSize = glm::ivec2(0);
};

void BindUnderwaterSharedUniforms(Shader* shader, const UnderwaterSharedUniforms& u) {
    if (!shader || !shader->isValid()) return;

    shader->setFloat("u_CascadeLength0", u.CascadeLength0);
    shader->setFloat("u_CascadeLength1", u.CascadeLength1);
    shader->setFloat("u_CascadeLength2", u.CascadeLength2);
    shader->setInt("u_BodyCount", u.BodyCount);
    shader->setFloat("u_Time", u.Time);
    shader->setInt("u_DebugModes", u.DebugModes);
    shader->setVec3("u_CascadeAmpMultiplier", u.CascadeAmpMultiplier);
    shader->setFloat("u_GlobalAmpMultiplier", u.GlobalAmpMultiplier);
    shader->setFloat("u_Choppiness", u.Choppiness);
    shader->setFloat("u_SubmersionMargin", u.SubmersionMargin);
    shader->setVec4("u_WaterFieldBounds", u.WaterFieldBounds);
    shader->setVec2("u_WaterFieldTexOffset", u.WaterFieldTexOffset);
    shader->setVec3("u_CameraPos", u.CameraPos);
    shader->setMat4("u_InverseViewProj", u.InverseViewProj);
    shader->setVec3("u_UnderwaterTint", u.UnderwaterTint);
    shader->setFloat("u_UnderwaterFogDensity", u.UnderwaterFogDensity);
    shader->setBool("u_EnableVolumetricFog", u.EnableVolumetricFog);
    shader->setInt("u_VolumetricStepCount", u.VolumetricStepCount);
    shader->setFloat("u_UnderwaterVisibility", u.UnderwaterVisibility);
    shader->setVec3("u_ScatteringColor", u.ScatteringColor);
    shader->setVec3("u_ExtinctionColor", u.ExtinctionColor);
    shader->setVec2("u_UnderwaterHorizonFade", u.UnderwaterHorizonFade);
    shader->setVec3("u_SunColor", u.SunColor);
    shader->setVec3("u_SunDirection", u.SunDirection);
    shader->setBool("u_UseSunShadows", u.UseSunShadows);

    if (u.UseSunShadows) {
        static const std::string s_SunShadowMatrixNames[4] = {
            "u_SunShadowMatrices[0]",
            "u_SunShadowMatrices[1]",
            "u_SunShadowMatrices[2]",
            "u_SunShadowMatrices[3]"
        };
        for (int i = 0; i < 4; ++i) {
            shader->setMat4(s_SunShadowMatrixNames[i], u.SunShadowMatrices[i]);
        }
        shader->setVec3("u_SunCascadeFar", u.SunCascadeFar);
    }

    const GLuint progID = shader->getID();
    glProgramUniform2i(progID, glGetUniformLocation(progID, "u_FullResSize"), u.FullResSize.x, u.FullResSize.y);
    glProgramUniform2i(progID, glGetUniformLocation(progID, "u_LowResSize"), u.LowResSize.x, u.LowResSize.y);
}
} // namespace

void WaterSystem::DrawUnderwaterPostProcess(const Camera* camera, uint32_t colorTex, uint32_t depthTex, uint32_t width, uint32_t height) {
    if (!s_ScalabilitySettings.EnableUnderwater || !camera || colorTex == 0 || depthTex == 0 ||
        width == 0 || height == 0 || !s_WaterFieldTexture || !s_UnderwaterProbeSSBO) {
        return;
    }
    if (!s_UnderwaterProbeShader || !s_UnderwaterProbeShader->isValid() ||
        !s_UnderwaterVolumetricShader || !s_UnderwaterVolumetricShader->isValid() ||
        !s_UnderwaterCompositeShader || !s_UnderwaterCompositeShader->isValid()) {
        return;
    }

    // Early exit only if camera is well above the maximum possible FFT+Gerstner wave crest
    const bool debugVisualizerActive = (s_DebugSettings.ActiveModes & ((1 << 18) | (1 << 19) | (1 << 20))) != 0;
    const UnderwaterDiagnostics diag = GetUnderwaterDiagnostics(camera);
    if (!debugVisualizerActive) {
        const float maxFFTMargin = 3.0f * std::max(s_FFTSettings.GlobalAmplitude, 1.0f);
        if (diag.SubmersionFactor <= 0.0f && diag.CamYMinusWaterY > (diag.SubmersionMargin + maxFFTMargin)) {
            return;
        }
    }

    const int divisor = (s_ScalabilitySettings.VolumetricQuality >= 2) ? 2 : 4;
    const int lowW = std::max(1, static_cast<int>(width) / divisor);
    const int lowH = std::max(1, static_cast<int>(height) / divisor);
    EnsureUnderwaterVolumetricTextures(lowW, lowH);
    if (s_VolScatterTex == 0 || s_VolTransTex == 0) {
        return;
    }

    UnderwaterSharedUniforms shared{};
    shared.CascadeLength0 = (s_Cascades.size() > 0) ? s_Cascades[0].Length : 0.0f;
    shared.CascadeLength1 = (s_Cascades.size() > 1) ? s_Cascades[1].Length : 0.0f;
    shared.CascadeLength2 = (s_Cascades.size() > 2) ? s_Cascades[2].Length : 0.0f;
    shared.BodyCount = static_cast<int>(s_GPUDataCache.size());
    shared.Time = s_Time;
    shared.DebugModes = static_cast<int>(s_DebugSettings.ActiveModes);
    shared.CascadeAmpMultiplier = s_FFTSettings.AmpMultiplier;
    shared.GlobalAmpMultiplier = s_FFTSettings.GlobalAmplitude;
    shared.Choppiness = s_FFTSettings.Choppiness;

    // Margin computed from camera near plane and FOV: near * sqrt(1 + tanX^2 + tanY^2)
    const float nearPlane = camera->getNear();
    const float fovY = glm::radians(camera->getFoV());
    const float tanY = std::tan(fovY * 0.5f);
    const float tanX = tanY * camera->getAspectRatio();
    shared.SubmersionMargin = nearPlane * std::sqrt(1.0f + tanX * tanX + tanY * tanY);

    const float wfExtent = std::max(s_ScalabilitySettings.WaterFieldExtent, 1.0f);
    const float wfRes = static_cast<float>(std::max(s_ScalabilitySettings.WaterFieldResolution, 1));
    shared.WaterFieldBounds = glm::vec4(
        s_WaterFieldGridOrigin.x - wfExtent * 0.5f,
        s_WaterFieldGridOrigin.y - wfExtent * 0.5f,
        wfExtent,
        wfExtent);
    shared.WaterFieldTexOffset = glm::vec2(
        s_WaterFieldTexOffset.x / wfRes,
        s_WaterFieldTexOffset.y / wfRes);
    shared.CameraPos = camera->getPosition();
    shared.InverseViewProj = glm::inverse(camera->getProjectionMatrix() * camera->getViewMatrix());

    // Sample underwater optical parameters from the active water body (fallback to defaults)
    WaterSurfaceComponent defaultSurface;
    shared.UnderwaterTint = defaultSurface.UnderwaterTint;
    shared.UnderwaterFogDensity = defaultSurface.UnderwaterFogDensity;
    shared.ScatteringColor = defaultSurface.UnderwaterScatteringColor;
    shared.ExtinctionColor = defaultSurface.UnderwaterExtinctionColor;
    if (diag.SelectedBodyIndex >= 0 && static_cast<size_t>(diag.SelectedBodyIndex) < s_GPUDataCache.size()) {
        const auto& activeBody = s_GPUDataCache[diag.SelectedBodyIndex];
        shared.UnderwaterFogDensity = activeBody.GerstnerSteep[1].w;
        shared.UnderwaterTint = glm::vec3(activeBody.GerstnerSteep[2].y, activeBody.GerstnerSteep[2].z, activeBody.GerstnerSteep[2].w);
        shared.ScatteringColor = glm::vec3(activeBody.GerstnerSteep[3].y, activeBody.GerstnerSteep[3].z, activeBody.GerstnerSteep[3].w);
        shared.ExtinctionColor = glm::vec3(activeBody.GerstnerSteep[4].y, activeBody.GerstnerSteep[4].z, activeBody.GerstnerSteep[4].w);
    }

    shared.EnableVolumetricFog = s_ScalabilitySettings.EnableVolumetricFog;
    shared.VolumetricStepCount = s_ScalabilitySettings.VolumetricStepCount;
    shared.UnderwaterVisibility = s_ScalabilitySettings.UnderwaterVisibility;
    shared.UnderwaterHorizonFade = glm::vec2(
        s_ScalabilitySettings.UnderwaterHorizonFadeStart,
        s_ScalabilitySettings.UnderwaterHorizonFadeEnd);

    // Cascaded Shadow Map (CSM) & Sun Uniforms
    const uint32_t shadowTex = Renderer::GetShadowDepthTextureArray();
    const auto& envData = Renderer::GetCameraEnvData();
    const auto& cascadeLevels = Renderer::GetCascadeLevels();

    glm::vec3 sunDir(0.4f, 0.7f, 0.3f);
    glm::vec3 sunCol(1.0f, 1.0f, 1.0f);
    if (envData.dirLight.direction.w > 0.5f) {
        // envData.dirLight.direction is light travel direction; negate for vector toward the sun
        sunDir = glm::normalize(glm::vec3(-envData.dirLight.direction));
        sunCol = glm::vec3(envData.dirLight.diffuse);
    } else {
        sunDir = glm::normalize(sunDir);
    }
    shared.SunColor = sunCol;
    shared.SunDirection = sunDir;
    shared.UseSunShadows = (shadowTex != 0) && (envData.ShadowParams.x > 0) && (cascadeLevels.size() >= 3);
    if (shared.UseSunShadows) {
        for (int i = 0; i < 4; ++i) {
            shared.SunShadowMatrices[i] = envData.LightSpaceMatrices[i];
        }
        shared.SunCascadeFar = glm::vec3(cascadeLevels[0], cascadeLevels[1], cascadeLevels[2]);
    }
    shared.FullResSize = glm::ivec2(static_cast<int>(width), static_cast<int>(height));
    shared.LowResSize = glm::ivec2(lowW, lowH);

    // Shared SSBOs (9 = water body registry, 11 = underwater camera probe)
    if (s_WaterRegistrySSBO) {
        s_WaterRegistrySSBO->Bind();
    }
    s_UnderwaterProbeSSBO->Bind();

    // Shared texture units
    glBindTextureUnit(1, depthTex);
    glBindTextureUnit(2, s_WaterFieldTexture);
    glBindTextureUnit(3, (s_Cascades.size() > 0) ? s_Cascades[0].DispPingTexID : 0);
    glBindTextureUnit(7, (s_Cascades.size() > 0) ? s_Cascades[0].DerivPingTexID : 0);
    glBindTextureUnit(4, (s_Cascades.size() > 1) ? s_Cascades[1].DispPingTexID : 0);
    glBindTextureUnit(8, (s_Cascades.size() > 1) ? s_Cascades[1].DerivPingTexID : 0);
    glBindTextureUnit(5, (s_Cascades.size() > 2) ? s_Cascades[2].DispPingTexID : 0);
    glBindTextureUnit(10, (s_Cascades.size() > 2) ? s_Cascades[2].DerivPingTexID : 0);
    if (shared.UseSunShadows) {
        glBindTextureUnit(6, shadowTex);
        if (s_ShadowSampler != 0) {
            glBindSampler(6, s_ShadowSampler);
        }
    } else {
        glBindSampler(6, 0);
        glBindTextureUnit(6, 0);
    }
    glBindTextureUnit(16, s_CausticsLUT);

    auto cpuStart = std::chrono::high_resolution_clock::now();
    GLuint uTs[2] = { 0, 0 };
    if (s_WaterPerfEnabled) {
        glGenQueries(2, uTs);
        glQueryCounter(uTs[0], GL_TIMESTAMP);
    }

    // Pass 1: Camera Probe (1x1x1) -> writes SSBO binding 11
    s_UnderwaterProbeShader->use();
    BindUnderwaterSharedUniforms(s_UnderwaterProbeShader.get(), shared);
    glDispatchCompute(1, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    // Pass 2: Low-Res Volumetric Raymarch -> writes s_VolScatterTex (img 0) & s_VolTransTex (img 1)
    s_UnderwaterVolumetricShader->use();
    BindUnderwaterSharedUniforms(s_UnderwaterVolumetricShader.get(), shared);
    glBindImageTexture(0, s_VolScatterTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glBindImageTexture(1, s_VolTransTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glBindTextureUnit(9, colorTex);
    glDispatchCompute((lowW + 15) / 16, (lowH + 15) / 16, 1);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    glBindImageTexture(1, 0, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glBindTextureUnit(9, 0);

    // Pass 3: Full-Res Composite, Waterline, Meniscus & Floor Caustics -> colorTex (img 0)
    s_UnderwaterCompositeShader->use();
    BindUnderwaterSharedUniforms(s_UnderwaterCompositeShader.get(), shared);
    glBindImageTexture(0, colorTex, 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA16F);
    glBindTextureUnit(14, s_VolScatterTex);
    glBindTextureUnit(15, s_VolTransTex);
    glDispatchCompute((static_cast<int>(width) + 15) / 16, (static_cast<int>(height) + 15) / 16, 1);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT);

    if (s_WaterPerfEnabled) {
        auto cpuEnd = std::chrono::high_resolution_clock::now();
        s_LastWaterTimings.UnderwaterCpuMs = std::chrono::duration<double, std::milli>(cpuEnd - cpuStart).count();
        glQueryCounter(uTs[1], GL_TIMESTAMP);
        uint64_t ut[2] = { 0, 0 };
        glGetQueryObjectui64v(uTs[0], GL_QUERY_RESULT, &ut[0]);
        glGetQueryObjectui64v(uTs[1], GL_QUERY_RESULT, &ut[1]);
        glDeleteQueries(2, uTs);
        s_LastWaterTimings.UnderwaterGpuMs = static_cast<double>(ut[1] - ut[0]) * 1e-6;
    }

    // Unbind image, sampler, and texture units to prevent leaking into subsequent passes
    glBindImageTexture(0, 0, 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA16F);
    glBindSampler(6, 0);
    glBindTextureUnit(6, 0);
    glBindTextureUnit(7, 0);
    glBindTextureUnit(8, 0);
    glBindTextureUnit(10, 0);
    glBindTextureUnit(14, 0);
    glBindTextureUnit(15, 0);
    glBindTextureUnit(16, 0);
}

std::shared_ptr<Mesh> GenerateWaterfallMesh(const WaterfallComponent& waterfall) {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    
    int segmentsX = 20;
    int segmentsY = 40;
    
    float hw = waterfall.Width * 0.5f;
    float h = waterfall.DropHeight;
    
    for (int y = 0; y <= segmentsY; ++y) {
        float v = (float)y / segmentsY;
        
        float curveT = glm::min(v * 5.0f, 1.0f); 
        float zOffset = sin(curveT * 1.570796f) * 2.0f;
        
        float posZ = zOffset;
        float posY = -v * h;
        
        for (int x = 0; x <= segmentsX; ++x) {
            float u = (float)x / segmentsX;
            float posX = glm::mix(-hw, hw, u);
            
            Vertex vert;
            vert.Position = glm::vec3(posX, posY, posZ);
            vert.Normal = glm::normalize(glm::vec3(0.0f, cos(curveT * 1.570796f), sin(curveT * 1.570796f)));
            vert.TexCoord = glm::vec2(u * (waterfall.Width / 10.0f), v * (waterfall.DropHeight / 10.0f));
            vert.Color = glm::vec4(waterfall.FlowSpeed, 0.0f, 0.0f, 1.0f); 
            
            vertices.push_back(vert);
        }
    }
    
    for (int y = 0; y < segmentsY; ++y) {
        for (int x = 0; x < segmentsX; ++x) {
            int i0 = y * (segmentsX + 1) + x;
            int i1 = i0 + 1;
            int i2 = (y + 1) * (segmentsX + 1) + x;
            int i3 = i2 + 1;
            
            indices.push_back(i0);
            indices.push_back(i2);
            indices.push_back(i1);
            
            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i3);
        }
    }
    
    return std::make_shared<Mesh>(vertices, indices);
}

GameObject WaterSystem::CreateWaterfall(Scene& scene, const std::string& name, const glm::vec3& position, const WaterfallComponent& waterfall, const WaterSurfaceComponent& surface) {
    auto mat = std::make_shared<Material>(ResourceManager::GetWaterShader());
    mat->SetTransparent(true);
    auto mesh = GenerateWaterfallMesh(waterfall);
    
    auto obj = scene.CreateGameObject(name);
    auto& trans = obj.GetComponent<TransformComponent>();
    trans.LocalTransform.SetPosition(position);
    
    WaterBodyComponent b;
    b.Type = WaterBodyType::Waterfall;
    b.BodyIndex = s_NextBodyIndex++;
    b.UsesInfiniteFoamBuffer = false;
    b.GenerateSeabed = false;
    b.SurfaceZ = position.y;
    b.LocalBoundsMin = glm::vec3(-waterfall.Width * 0.5f, -waterfall.DropHeight, 0.0f);
    b.LocalBoundsMax = glm::vec3(waterfall.Width * 0.5f, 0.0f, 2.0f);
    
    WaterSurfaceComponent surf = surface;
    surf.MeshData = mesh;
    surf.MaterialData = mat;
    
    WaveProfileComponent wave;
    wave.ActiveGerstnerCount = 0;
    wave.UseGlobalFFT = false; // Waterfalls do not use ocean FFT!
    
    obj.AddComponent<WaterBodyComponent>(b);
    obj.AddComponent<WaterSurfaceComponent>(surf);
    obj.AddComponent<WaveProfileComponent>(wave);
    obj.AddComponent<WaterfallComponent>(waterfall);
    
    MarkBodyDirty(b, position);
    return obj;
}
} // namespace HuntEngine