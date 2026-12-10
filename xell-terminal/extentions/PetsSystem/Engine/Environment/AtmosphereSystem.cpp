#include "Environment/AtmosphereSystem.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <glad/glad.h>

#include "Shaders/Shader.hpp"
#include "Texture/Texture.hpp"

namespace HuntEngine {

namespace {

constexpr float kDirChangeEpsilon = 1e-4f;
constexpr float kAltChangeThresholdKm = 0.005f; // 5 meters
constexpr float kParamEpsilon = 1e-6f;

bool NearEqual(float a, float b, float eps = kParamEpsilon)
{
    return std::fabs(a - b) <= eps;
}

bool NearEqualVec3(const glm::vec3& a, const glm::vec3& b, float eps = kParamEpsilon)
{
    return NearEqual(a.x, b.x, eps) && NearEqual(a.y, b.y, eps) && NearEqual(a.z, b.z, eps);
}

bool TransmittanceSettingsChanged(const AtmosphereSettings& a, const AtmosphereSettings& b)
{
    return !NearEqual(a.PlanetRadiusKm, b.PlanetRadiusKm)
        || !NearEqual(a.AtmosphereHeightKm, b.AtmosphereHeightKm)
        || !NearEqualVec3(a.RayleighScattering, b.RayleighScattering)
        || !NearEqual(a.RayleighScaleHeightKm, b.RayleighScaleHeightKm)
        || !NearEqual(a.MieScattering, b.MieScattering)
        || !NearEqual(a.MieExtinction, b.MieExtinction)
        || !NearEqual(a.MieScaleHeightKm, b.MieScaleHeightKm)
        || !NearEqualVec3(a.GroundAlbedo, b.GroundAlbedo);
}

bool SkyViewSettingsChanged(const AtmosphereSettings& a, const AtmosphereSettings& b)
{
    return !NearEqual(a.MieAnisotropy, b.MieAnisotropy)
        || !NearEqual(a.SunIntensity, b.SunIntensity)
        || !NearEqual(a.MoonIntensity, b.MoonIntensity);
}

float RayIntersectSphereNearestCPU(const glm::vec3& ro, const glm::vec3& rd, float rad)
{
    float b = glm::dot(ro, rd);
    float c = glm::dot(ro, ro) - rad * rad;
    if (c > 0.0f && b > 0.0f) return -1.0f;
    float discr = b * b - c;
    if (discr < 0.0f) return -1.0f;
    float sqrtDiscr = std::sqrt(discr);
    float t0 = -b - sqrtDiscr;
    if (t0 >= 0.0f) return t0;
    float t1 = -b + sqrtDiscr;
    return (t1 >= 0.0f) ? t1 : -1.0f;
}

} // namespace

bool AtmosphereSystem::InitResources()
{
    if (m_Initialized) return true;
    if (m_InitFailed) return false;

    m_TransmittanceShader = Shader::CreateCompute("Utility/shader/sky/AtmosTransmittance.comp", true);
    m_MultiScatterShader  = Shader::CreateCompute("Utility/shader/sky/AtmosMultiScatter.comp", true);
    m_SkyViewShader       = Shader::CreateCompute("Utility/shader/sky/AtmosSkyView.comp", true);

    if (!m_TransmittanceShader || !m_TransmittanceShader->isValid() ||
        !m_MultiScatterShader  || !m_MultiScatterShader->isValid()  ||
        !m_SkyViewShader       || !m_SkyViewShader->isValid()) {
        std::cerr << "[AtmosphereSystem] Failed to compile one or more atmosphere compute shaders.\n";
        m_InitFailed = true;
        return false;
    }

    auto createLUT = [](int w, int h, TextureWrap wrapS, TextureWrap wrapT) {
        auto tex = std::make_shared<Texture2D>(w, h, TextureFormat::RGBA16F);
        tex->setMinFilter(TextureFilter::Linear);
        tex->setMagFilter(TextureFilter::Linear);
        tex->setWrapS(wrapS);
        tex->setWrapT(wrapT);
        return tex;
    };

    m_TransmittanceLUT = createLUT(kTransmittanceWidth, kTransmittanceHeight, TextureWrap::ClampToEdge, TextureWrap::ClampToEdge);
    m_MultiScatterLUT  = createLUT(kMultiScatterSize,   kMultiScatterSize,    TextureWrap::ClampToEdge, TextureWrap::ClampToEdge);
    m_SkyViewLUT       = createLUT(kSkyViewWidth,       kSkyViewHeight,       TextureWrap::Repeat,      TextureWrap::ClampToEdge);

    m_Initialized = true;
    m_TransmittanceDirty = true;
    m_SkyViewDirty = true;
    return true;
}

void AtmosphereSystem::Update(
    const AtmosphereSettings& settings,
    const glm::vec3& sunDir,
    const glm::vec3& moonDir,
    float cameraAltitudeMeters)
{
    m_LastLUTUpdateCount = 0;

    if (!m_Initialized && !InitResources()) {
        return;
    }

    const glm::vec3 normSun = glm::length(sunDir) > 1e-5f ? glm::normalize(sunDir) : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 normMoon = glm::length(moonDir) > 1e-5f ? glm::normalize(moonDir) : glm::vec3(0.0f, -1.0f, 0.0f);
    const float camAltKm = std::max(cameraAltitudeMeters * 0.001f, 0.001f);

    if (TransmittanceSettingsChanged(m_CachedSettings, settings)) {
        m_TransmittanceDirty = true;
        m_SkyViewDirty = true;
    } else if (SkyViewSettingsChanged(m_CachedSettings, settings)) {
        m_SkyViewDirty = true;
    }

    if (glm::length(normSun - m_CachedSunDir) > kDirChangeEpsilon ||
        glm::length(normMoon - m_CachedMoonDir) > kDirChangeEpsilon ||
        std::fabs(camAltKm - m_CachedCameraAltitudeKm) > kAltChangeThresholdKm) {
        m_SkyViewDirty = true;
    }

    if (m_TransmittanceDirty) {
        // 1. Transmittance LUT (256 x 64)
        m_TransmittanceShader->use();
        m_TransmittanceShader->setFloat("u_PlanetRadiusKm", settings.PlanetRadiusKm);
        m_TransmittanceShader->setFloat("u_AtmosphereHeightKm", settings.AtmosphereHeightKm);
        m_TransmittanceShader->setVec3("u_RayleighScattering", settings.RayleighScattering);
        m_TransmittanceShader->setFloat("u_RayleighScaleHeightKm", settings.RayleighScaleHeightKm);
        m_TransmittanceShader->setFloat("u_MieExtinction", settings.MieExtinction);
        m_TransmittanceShader->setFloat("u_MieScaleHeightKm", settings.MieScaleHeightKm);

        glBindImageTexture(0, m_TransmittanceLUT->getRendererID(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        m_TransmittanceShader->dispatchCompute((kTransmittanceWidth + 7) / 8, (kTransmittanceHeight + 7) / 8, 1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);

        // 2. Multi-Scattering LUT (32 x 32)
        m_MultiScatterShader->use();
        m_MultiScatterShader->setFloat("u_PlanetRadiusKm", settings.PlanetRadiusKm);
        m_MultiScatterShader->setFloat("u_AtmosphereHeightKm", settings.AtmosphereHeightKm);
        m_MultiScatterShader->setVec3("u_RayleighScattering", settings.RayleighScattering);
        m_MultiScatterShader->setFloat("u_RayleighScaleHeightKm", settings.RayleighScaleHeightKm);
        m_MultiScatterShader->setFloat("u_MieScattering", settings.MieScattering);
        m_MultiScatterShader->setFloat("u_MieExtinction", settings.MieExtinction);
        m_MultiScatterShader->setFloat("u_MieScaleHeightKm", settings.MieScaleHeightKm);
        m_MultiScatterShader->setVec3("u_GroundAlbedo", settings.GroundAlbedo);
        m_TransmittanceLUT->bind(0);
        m_MultiScatterShader->setInt("u_TransmittanceLUT", 0);

        glBindImageTexture(0, m_MultiScatterLUT->getRendererID(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        m_MultiScatterShader->dispatchCompute((kMultiScatterSize + 7) / 8, (kMultiScatterSize + 7) / 8, 1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);

        m_TransmittanceDirty = false;
        m_TransmittanceUpdateCount++;
        m_LastLUTUpdateCount += 2;
    }

    if (m_SkyViewDirty) {
        // 3. Sky-View LUT (192 x 108)
        m_SkyViewShader->use();
        m_SkyViewShader->setFloat("u_PlanetRadiusKm", settings.PlanetRadiusKm);
        m_SkyViewShader->setFloat("u_AtmosphereHeightKm", settings.AtmosphereHeightKm);
        m_SkyViewShader->setVec3("u_RayleighScattering", settings.RayleighScattering);
        m_SkyViewShader->setFloat("u_RayleighScaleHeightKm", settings.RayleighScaleHeightKm);
        m_SkyViewShader->setFloat("u_MieScattering", settings.MieScattering);
        m_SkyViewShader->setFloat("u_MieExtinction", settings.MieExtinction);
        m_SkyViewShader->setFloat("u_MieScaleHeightKm", settings.MieScaleHeightKm);
        m_SkyViewShader->setFloat("u_MieAnisotropy", settings.MieAnisotropy);
        m_SkyViewShader->setVec3("u_SunDirection", normSun);
        m_SkyViewShader->setVec3("u_MoonDirection", normMoon);
        m_SkyViewShader->setFloat("u_CameraAltitudeKm", camAltKm);
        m_SkyViewShader->setFloat("u_SunIntensity", settings.SunIntensity);
        m_SkyViewShader->setFloat("u_MoonIntensity", settings.MoonIntensity);

        m_TransmittanceLUT->bind(0);
        m_SkyViewShader->setInt("u_TransmittanceLUT", 0);
        m_MultiScatterLUT->bind(1);
        m_SkyViewShader->setInt("u_MultiScatterLUT", 1);

        glBindImageTexture(0, m_SkyViewLUT->getRendererID(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        m_SkyViewShader->dispatchCompute((kSkyViewWidth + 7) / 8, (kSkyViewHeight + 7) / 8, 1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);

        m_SkyViewDirty = false;
        m_SkyViewUpdateCount++;
        m_LastLUTUpdateCount += 1;
    }

    m_CachedSettings = settings;
    m_CachedSunDir = normSun;
    m_CachedMoonDir = normMoon;
    m_CachedCameraAltitudeKm = camAltKm;
}

glm::vec3 AtmosphereSystem::ComputeTransmittance(
    const AtmosphereSettings& settings,
    float altitudeKm,
    float cosZenith)
{
    const float Rg = settings.PlanetRadiusKm;
    const float Ra = Rg + settings.AtmosphereHeightKm;
    const float r = std::clamp(Rg + std::max(altitudeKm, 0.0f), Rg, Ra);
    const float mu = std::clamp(cosZenith, -1.0f, 1.0f);

    // Horizon limb cosine: below this angle the ray intersects the planet
    const float sinHorizonSq = std::max(0.0f, 1.0f - (Rg * Rg) / (r * r));
    const float muHorizon = -std::sqrt(sinHorizonSq);
    if (mu < muHorizon - 1e-4f) {
        return glm::vec3(0.0f);
    }

    const glm::vec3 ro(0.0f, r, 0.0f);
    const glm::vec3 rd(std::sqrt(std::max(0.0f, 1.0f - mu * mu)), mu, 0.0f);
    const float d = std::max(0.0f, RayIntersectSphereNearestCPU(ro, rd, Ra));
    if (d <= 0.0f) {
        return glm::vec3(1.0f);
    }

    constexpr int kSteps = 40;
    const float dt = d / static_cast<float>(kSteps);

    float odRayleigh = 0.0f;
    float odMie = 0.0f;
    float odOzone = 0.0f;

    for (int i = 0; i < kSteps; ++i) {
        const float t = (static_cast<float>(i) + 0.5f) * dt;
        const glm::vec3 p = ro + rd * t;
        const float altKm = glm::length(p) - Rg;

        odRayleigh += std::exp(-std::max(altKm, 0.0f) / std::max(settings.RayleighScaleHeightKm, 1e-4f)) * dt;
        odMie      += std::exp(-std::max(altKm, 0.0f) / std::max(settings.MieScaleHeightKm, 1e-4f)) * dt;
        odOzone    += std::max(0.0f, 1.0f - std::fabs(altKm - 25.0f) / 15.0f) * dt;
    }

    const glm::vec3 ozoneAbsorption(0.650e-3f, 1.881e-3f, 0.085e-3f);
    const glm::vec3 tau = settings.RayleighScattering * odRayleigh
                        + glm::vec3(settings.MieExtinction) * odMie
                        + ozoneAbsorption * odOzone;

    return glm::exp(-tau);
}

} // namespace HuntEngine
