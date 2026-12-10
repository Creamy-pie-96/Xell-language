#include "EnvironmentSystem.hpp"
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <cmath>

#include "Resource/ResourceManager.hpp"
#include "Renderer/Renderer.hpp"
#include "Environment/WaterSystem.hpp"
#include "Environment/AtmosphereSystem.hpp"

namespace HuntEngine {

EnvironmentSystem::EnvironmentSystem()
{
    m_ParticleEmitter = std::make_unique<ParticleEmitter>(20000); // 20k max particles
    auto particleMat = std::make_shared<Material>(ResourceManager::GetParticleShader());
    m_ParticleEmitter->SetMaterial(particleMat);

    m_CloudNoiseTexture = ResourceManager::GetCloudNoiseTexture();
    m_WeatherMapTexture = ResourceManager::GetWeatherMapTexture();
    m_CirrusLUTTexture = ResourceManager::GetCirrusLUTTexture();
    m_WindDirection = glm::length(m_Settings.Clouds.WindDirection) > 1e-5f
        ? glm::normalize(m_Settings.Clouds.WindDirection)
        : glm::vec3(1.0f, 0.0f, 0.0f);
    m_CloudCoverage = m_Settings.Clouds.Coverage;

    Recalculate();
}

EnvironmentSystem::~EnvironmentSystem() = default;

EnvironmentSystem& EnvironmentSystem::SetTimeOfDay(float time)
{
    m_TimeOfDay = time;
    Recalculate();
    return *this;
}

EnvironmentSystem& EnvironmentSystem::SetDayLengthMultiplier(float multiplier)
{
    m_DayLengthMultiplier = multiplier;
    return *this;
}

EnvironmentSystem& EnvironmentSystem::SetCloudCoverage(float coverage)
{
    m_CloudCoverage = glm::clamp(coverage, 0.0f, 1.0f);
    m_Settings.Clouds.Coverage = m_CloudCoverage;
    Recalculate();
    return *this;
}

EnvironmentSystem& EnvironmentSystem::SetPrecipitation(float precipitation)
{
    m_Precipitation = glm::clamp(precipitation, 0.0f, 1.0f);
    return *this;
}

EnvironmentSystem& EnvironmentSystem::SetTemperature(float temperature)
{
    m_Temperature = temperature;
    return *this;
}

EnvironmentSystem& EnvironmentSystem::SetWeather(const WeatherState& state)
{
    m_CloudCoverage = glm::clamp(state.CloudCoverage, 0.0f, 1.0f);
    m_Settings.Clouds.Coverage = m_CloudCoverage;
    m_Precipitation = glm::clamp(state.Precipitation, 0.0f, 1.0f);
    m_Temperature = state.Temperature;
    Recalculate();
    return *this;
}

EnvironmentSystem& EnvironmentSystem::SetWeather(float cloudCoverage, float precipitation, float temperature)
{
    m_CloudCoverage = glm::clamp(cloudCoverage, 0.0f, 1.0f);
    m_Settings.Clouds.Coverage = m_CloudCoverage;
    m_Precipitation = glm::clamp(precipitation, 0.0f, 1.0f);
    m_Temperature = temperature;
    Recalculate();
    return *this;
}

void EnvironmentSystem::SetSkySettings(const SkySettings& settings)
{
    m_HasBlendTarget = false;
    m_Settings = settings;
    m_CloudCoverage = glm::clamp(m_Settings.Clouds.Coverage, 0.0f, 1.0f);
    m_Settings.Clouds.Coverage = m_CloudCoverage;
    m_WindDirection = glm::length(m_Settings.Clouds.WindDirection) > 1e-5f
        ? glm::normalize(m_Settings.Clouds.WindDirection)
        : glm::vec3(1.0f, 0.0f, 0.0f);
    Recalculate();
}

void EnvironmentSystem::BlendToSettings(const SkySettings& target, float durationSec)
{
    if (durationSec <= 0.0f) {
        SetSkySettings(target);
        return;
    }

    m_BlendStartSettings = m_Settings;
    m_BlendStartSettings.Clouds.Coverage = m_CloudCoverage;
    m_BlendTargetSettings = target;
    m_BlendStartPrecipitation = m_Precipitation;
    m_TargetPrecipitation = m_Precipitation;
    m_TargetCloudType = target.Clouds.CloudType;
    m_BlendElapsed = 0.0f;
    m_BlendDuration = durationSec;
    m_HasBlendTarget = true;
}

void EnvironmentSystem::BlendWeather(float targetCoverage, float targetCloudType, float targetPrecipitation, float durationSec)
{
    SkySettings target = m_Settings;
    target.Clouds.Coverage = glm::clamp(targetCoverage, 0.0f, 1.0f);
    target.Clouds.CloudType = glm::clamp(targetCloudType, 0.0f, 1.0f);
    float clampedPrecip = glm::clamp(targetPrecipitation, 0.0f, 1.0f);

    if (durationSec <= 0.0f) {
        m_HasBlendTarget = false;
        m_Settings = target;
        m_CloudCoverage = target.Clouds.Coverage;
        m_Precipitation = clampedPrecip;
        Recalculate();
        return;
    }

    m_BlendStartSettings = m_Settings;
    m_BlendStartSettings.Clouds.Coverage = m_CloudCoverage;
    m_BlendTargetSettings = target;
    m_BlendStartPrecipitation = m_Precipitation;
    m_TargetPrecipitation = clampedPrecip;
    m_TargetCloudType = target.Clouds.CloudType;
    m_BlendElapsed = 0.0f;
    m_BlendDuration = durationSec;
    m_HasBlendTarget = true;
}

void EnvironmentSystem::UpdateParticles(float deltaTime, const Camera& camera)
{
    glm::vec3 camPos = camera.getPosition();
    auto diag = WaterSystem::GetUnderwaterDiagnostics(&camera);

    if (m_MarineSnowEnabled && diag.SubmersionFactor > 0.01f)
    {
        // Underwater Marine Snow: camera-local drifting suspended particulates
        m_ParticleEmitter->SetIsRain(false);

        // Sparse spawn rate scaling smoothly with camera submersion factor
        int marineSnowCount = static_cast<int>(diag.SubmersionFactor * 12.0f);

        for (int i = 0; i < marineSnowCount; i++) {
            ParticleProps p;

            // Spawn in a localized box region around the camera
            p.Position = camPos + glm::vec3(
                (rand() % 200 - 100) * 0.08f, // -8 to +8 m
                (rand() % 160 - 80) * 0.06f,  // -4.8 to +4.8 m
                (rand() % 200 - 100) * 0.08f  // -8 to +8 m
            );

            // Invariant: particles must not appear above the water surface
            if (p.Position.y > diag.TrueWaterY - 0.2f) {
                continue;
            }

            // Slow gentle drift with subtle random horizontal current and slow sinking
            p.Velocity = glm::vec3(
                (rand() % 100 - 50) * 0.002f,
                -0.12f,
                (rand() % 100 - 50) * 0.002f
            );
            p.VelocityVariation = glm::vec3(0.06f, 0.04f, 0.06f);

            // Small, soft, translucent speck fading smoothly with camera submersion factor
            float alpha = 0.35f * diag.SubmersionFactor;
            p.ColorBegin = glm::vec4(0.85f, 0.95f, 0.95f, alpha);
            p.ColorEnd = glm::vec4(0.85f, 0.95f, 0.95f, 0.0f);

            p.SizeBegin = 0.025f;
            p.SizeEnd = 0.020f;
            p.SizeVariation = 0.012f;
            p.LifeTime = 4.0f + (rand() % 20) * 0.1f;

            m_ParticleEmitter->Emit(p);
        }
    }
    else if (m_Precipitation > 0.01f)
    {
        bool isRain = m_Temperature > 0.0f; // Rain above freezing, snow below
        m_ParticleEmitter->SetIsRain(isRain);

        // Spawn rate scales with precipitation
        int spawnCount = static_cast<int>(m_Precipitation * 50.0f); 
        
        for (int i = 0; i < spawnCount; i++) {
            ParticleProps p;
            
            // Spawn in a box around/above camera (tighter horizontal radius)
            p.Position = camPos + glm::vec3(
                (rand() % 160 - 80) * 0.1f, // -8 to 8
                (rand() % 100) * 0.1f + 5.0f, // 5 to 15 above
                (rand() % 160 - 80) * 0.1f  // -8 to 8
            );
            
            if (isRain) {
                // Apply wind drift to rain (horizontal velocity)
                p.Velocity = glm::vec3(0.0f, -15.0f, 0.0f) + m_WindDirection * m_WindStrength * 5.0f; // Fast rain, heavily affected by wind
                p.VelocityVariation = glm::vec3(1.0f, 0.0f, 1.0f);
                p.ColorBegin = glm::vec4(0.8f, 0.8f, 0.9f, 0.4f); // More translucent
                p.ColorEnd = glm::vec4(0.8f, 0.8f, 0.9f, 0.0f);
                p.SizeBegin = 0.04f;
                p.SizeEnd = 0.04f;
                p.SizeVariation = 0.02f;
                p.LifeTime = 1.0f;
            } else {
                // Apply wind drift to snow
                p.Velocity = glm::vec3(0.0f, -3.0f, 0.0f) + m_WindDirection * m_WindStrength * 2.0f; // Slow snow
                p.VelocityVariation = glm::vec3(2.0f, 0.5f, 2.0f);
                
                // Randomly vary base alpha for snow (0.6 to 1.0) for better visibility
                float alphaBase = 0.6f + (rand() % 40) * 0.01f;
                p.ColorBegin = glm::vec4(1.0f, 1.0f, 1.0f, alphaBase);
                p.ColorEnd = glm::vec4(1.0f, 1.0f, 1.0f, 0.0f);
                p.SizeBegin = 0.12f;
                p.SizeEnd = 0.08f;
                p.SizeVariation = 0.06f; // High size variance
                p.LifeTime = 5.0f;
            }
            
            m_ParticleEmitter->Emit(p);
        }
    }
    
    m_ParticleEmitter->Update(deltaTime);
}

void EnvironmentSystem::RenderParticles(const Camera& camera)
{
    m_ParticleEmitter->Render(camera);
}

void EnvironmentSystem::Update(float deltaTime, const Camera& camera)
{
    m_LastCameraY = std::max(0.0f, camera.getPosition().y);
    m_TimeOfDay += deltaTime * m_DayLengthMultiplier;
    m_GlobalTime += deltaTime * m_DayLengthMultiplier; // Accumulates continuously
    if (m_TimeOfDay >= 24.0f) {
        m_TimeOfDay -= 24.0f;
    } else if (m_TimeOfDay < 0.0f) {
        m_TimeOfDay += 24.0f;
    }

    // 0. Smooth weather / SkySettings blend
    if (m_HasBlendTarget) {
        m_BlendElapsed += deltaTime;
        float t = (m_BlendDuration > 0.0f) ? glm::clamp(m_BlendElapsed / m_BlendDuration, 0.0f, 1.0f) : 1.0f;
        m_Settings = LerpWeather(m_BlendStartSettings, m_BlendTargetSettings, t);
        m_CloudCoverage = glm::clamp(m_Settings.Clouds.Coverage, 0.0f, 1.0f);
        m_Precipitation = glm::mix(m_BlendStartPrecipitation, m_TargetPrecipitation, t);
        m_WindDirection = glm::length(m_Settings.Clouds.WindDirection) > 1e-5f
            ? glm::normalize(m_Settings.Clouds.WindDirection)
            : glm::vec3(1.0f, 0.0f, 0.0f);
        if (t >= 1.0f) {
            m_HasBlendTarget = false;
        }
    }
    
    // 1. Wetness accumulation and evaporation
    if (m_Precipitation > 0.01f && m_Temperature > 0.0f) {
        // Accumulate wetness during rain
        m_Wetness += m_WetnessAccumulationRate * m_Precipitation * deltaTime;
    } else {
        // Evaporate over time
        float evapRate = m_WetnessEvaporationRate;
        if (m_Temperature > 25.0f) evapRate *= 2.0f; // Evaporates faster when hot
        if (m_Temperature < 0.0f) evapRate *= 0.1f;  // Evaporates slowly when freezing
        m_Wetness -= evapRate * deltaTime;
    }
    m_Wetness = glm::clamp(m_Wetness, 0.0f, 1.0f);
    
    // 2. Lightning Flash Logic (multi-stroke return-stroke flicker over ~0.45s)
    auto evaluateReturnStroke = [](float tNorm) -> float {
        auto strokePulse = [](float t, float center, float width, float amp) -> float {
            float dt = t - center;
            if (dt < 0.0f) {
                float attack = width * 0.25f;
                if (dt < -attack) return 0.0f;
                float u = 1.0f + dt / attack;
                return amp * u * u;
            }
            return amp * std::exp(-dt / width);
        };
        float flash = std::max({
            strokePulse(tNorm, 0.00f, 0.085f, 1.00f),
            strokePulse(tNorm, 0.36f, 0.075f, 0.85f),
            strokePulse(tNorm, 0.68f, 0.095f, 0.65f)
        });
        if (tNorm >= 0.96f) {
            flash *= glm::clamp((1.0f - tNorm) / 0.04f, 0.0f, 1.0f);
        }
        return glm::clamp(flash, 0.0f, 1.0f);
    };

    if (m_LightningActive) {
        m_LightningElapsed += deltaTime;
        float tNorm = glm::clamp(m_LightningElapsed / std::max(m_LightningDuration, 0.01f), 0.0f, 1.0f);
        if (tNorm >= 1.0f) {
            m_LightningActive = false;
            m_LightningFlash = 0.0f;
            for (int k = 0; k < 6; k++) {
                m_LightningNodeFlashes[k] = 0.0f;
            }
        } else {
            m_LightningFlash = evaluateReturnStroke(tNorm);
            for (int k = 0; k < m_LightningNodeCount; k++) {
                float nodePhase = static_cast<float>(k) / static_cast<float>(std::max(m_LightningNodeCount, 1));
                float nodePulse = 0.80f + 0.20f * std::sin(tNorm * 22.0f + nodePhase * 2.5f);
                m_LightningNodeFlashes[k] = glm::clamp(m_LightningFlash * nodePulse, 0.0f, 1.0f);
            }
        }
    }

    if (m_Precipitation >= m_Settings.Lightning.MinPrecipitationToStrike) {
        m_LightningCooldown -= deltaTime;
        if (m_LightningCooldown <= 0.0f) {
            TriggerLightningStrike(camera.getPosition(), false);

            std::uniform_real_distribution<float> cooldownDist(
                m_Settings.Lightning.CooldownMinSec,
                std::max(m_Settings.Lightning.CooldownMaxSec, m_Settings.Lightning.CooldownMinSec));
            m_LightningCooldown = cooldownDist(m_Rng);
        }
    } else {
        m_LightningCooldown = 0.0f;
        if (!m_LightningActive) {
            m_LightningNodeCount = 0;
            m_LightningSegments.clear();
        }
    }
    
    Recalculate();
}

void EnvironmentSystem::Recalculate()
{
    // Sun and moon orbit
    // 12:00 = peak noon, 0:00 = peak midnight
    float timeAngle = (m_TimeOfDay / 24.0f) * glm::two_pi<float>();
    
    // Offset by -pi/2 so that at t=12 (timeAngle=pi), sin is 1.0
    float angle = timeAngle - glm::half_pi<float>();
    
    // Ecliptic coordinate frame (East -> North -> West great circle)
    const glm::vec3 eclipticNormal = glm::normalize(glm::vec3(0.0f, 0.30f, 1.0f));
    const glm::vec3 east(1.0f, 0.0f, 0.0f);
    const glm::vec3 north = glm::normalize(glm::cross(eclipticNormal, east));

    // Sun direction along the ecliptic great circle
    m_SunDirection = glm::normalize(east * std::cos(angle) + north * std::sin(angle));

    // Moon direction (locked opposite sun, or phase-driven with ~5.14 deg orbital inclination)
    if (m_Settings.Celestials.LockMoonOppositeSun) {
        m_MoonDirection = -m_SunDirection;
    } else {
        // Rotate behind the sun (-phaseAngle) so waxing phases (0.25..0.75) are visible in the evening sky
        const float phaseAngle = -glm::clamp(m_Settings.Celestials.MoonPhase, 0.0f, 1.0f) * glm::pi<float>();
        const float inclinationRad = glm::radians(5.14f);
        const glm::vec3 moonOrbitNormal = glm::normalize(
            eclipticNormal * std::cos(inclinationRad) + north * std::sin(inclinationRad));
        glm::vec3 sunProj = m_SunDirection - moonOrbitNormal * glm::dot(m_SunDirection, moonOrbitNormal);
        const float projLen = glm::length(sunProj);
        const glm::vec3 baseDir = (projLen > 1e-5f) ? (sunProj / projLen) : east;
        m_MoonDirection = glm::normalize(
            baseDir * std::cos(phaseAngle) +
            glm::cross(moonOrbitNormal, baseDir) * std::sin(phaseAngle));
    }

    // Moon-local orthonormal tangent basis (m_MoonRight, m_MoonUp, m_MoonDirection)
    glm::vec3 upRef = (std::abs(m_MoonDirection.y) < 0.99f)
        ? glm::vec3(0.0f, 1.0f, 0.0f)
        : glm::vec3(1.0f, 0.0f, 0.0f);
    m_MoonRight = glm::normalize(glm::cross(upRef, m_MoonDirection));
    m_MoonUp = glm::normalize(glm::cross(m_MoonDirection, m_MoonRight));
    
    float sunElevation = m_SunDirection.y;
    const float camAltKm = std::max(m_LastCameraY * 0.001f, 0.001f);

    m_SunTransmittance = AtmosphereSystem::ComputeTransmittance(
        m_Settings.Atmosphere, camAltKm, sunElevation);
    m_MoonTransmittance = AtmosphereSystem::ComputeTransmittance(
        m_Settings.Atmosphere, camAltKm, m_MoonDirection.y);

    // Physical optical-depth reddening and attenuation at sunrise/sunset
    const glm::vec3 baseSunColor(1.0f, 0.98f, 0.95f);
    const glm::vec3 transmittedSun = baseSunColor * m_SunTransmittance;
    const float sunMaxComp = std::max({transmittedSun.r, transmittedSun.g, transmittedSun.b, 1e-4f});
    const float sunFade = glm::smoothstep(-0.1f, 0.2f, sunElevation);

    m_SunColor = (sunElevation > -0.05f)
        ? (transmittedSun / sunMaxComp)
        : glm::vec3(1.0f, 0.35f, 0.1f);
    m_SunIntensity = sunFade * 1.5f * glm::clamp(sunMaxComp * 1.15f, 0.15f, 1.0f);

    // Moon color and intensity (keep m_MoonColor un-transmitted; shader applies u_MoonTransmittance once)
    const float moonElevation = m_MoonDirection.y;
    const glm::vec3 baseMoonColor(0.92f, 0.94f, 0.98f);
    const float moonMaxComp = std::max({m_MoonTransmittance.r, m_MoonTransmittance.g, m_MoonTransmittance.b, 1e-4f});
    const float moonFade = glm::smoothstep(-0.1f, 0.15f, moonElevation);

    m_MoonColor = baseMoonColor;
    m_MoonIntensity = moonFade * 0.45f * glm::clamp(moonMaxComp * 1.2f, 0.25f, 1.0f);

    // Weather effects
    // As cloud coverage increases, light intensity drops and becomes more diffuse/gray
    float weatherDimming = glm::mix(1.0f, 0.3f, m_CloudCoverage);
    m_SunIntensity *= weatherDimming;
    m_MoonIntensity *= weatherDimming;
}

DirectionalLightData EnvironmentSystem::GetDirectionalLight() const
{
    DirectionalLightData light;
    
    float sunElevation = m_SunDirection.y;
    
    // Hand-off between sun and moon
    // When sunElevation is near 0, we crossfade
    float sunWeight = glm::smoothstep(-0.1f, 0.1f, sunElevation);
    float moonWeight = 1.0f - sunWeight;
    
    glm::vec3 activeDir = glm::normalize(m_SunDirection * sunWeight + m_MoonDirection * moonWeight);
    glm::vec3 activeColor = (m_SunColor * m_SunIntensity * sunWeight) + (m_MoonColor * m_MoonIntensity * moonWeight);
    
    // Set w to 1.0f to indicate that the directional light is ACTIVE to the fragment shader
    light.direction = glm::vec4(-activeDir, 1.0f);
    
    // With clouds, ambient light rises relatively, direct light diffuses
    float diffuseFactor = glm::mix(1.0f, 0.5f, m_CloudCoverage);
    float ambientFactor = glm::mix(0.1f, 0.3f, m_CloudCoverage);
    
    light.diffuse = glm::vec4(activeColor * diffuseFactor, 1.0f);
    light.ambient = glm::vec4(activeColor * ambientFactor, 1.0f);
    light.specular = glm::vec4(activeColor * diffuseFactor, 1.0f); // Clouds scatter specular highlights too
    
    return light;
}

void EnvironmentSystem::UpdateAtmosphere() const
{
    if (!m_Atmosphere) {
        m_Atmosphere = std::make_unique<AtmosphereSystem>();
    }
    m_Atmosphere->Update(m_Settings.Atmosphere, m_SunDirection, m_MoonDirection, m_LastCameraY);
}

void EnvironmentSystem::ApplyToSkybox(std::shared_ptr<Material>& skyboxMat) const
{
    if (!skyboxMat) return;

    UpdateAtmosphere();

    skyboxMat->SetVec3("u_SunDirection", m_SunDirection);
    skyboxMat->SetVec3("u_MoonDirection", m_MoonDirection);
    skyboxMat->SetVec3("u_MoonRight", m_MoonRight);
    skyboxMat->SetVec3("u_MoonUp", m_MoonUp);
    skyboxMat->SetFloat("u_SunAngularRadiusRad", glm::radians(m_Settings.Celestials.SunAngularDiameterDeg * 0.5f));
    skyboxMat->SetFloat("u_MoonAngularRadiusRad", glm::radians(m_Settings.Celestials.MoonAngularDiameterDeg * 0.5f));
    skyboxMat->SetVec3("u_SunColor", m_SunColor * m_SunIntensity);
    skyboxMat->SetVec3("u_MoonColor", m_MoonColor * m_MoonIntensity);
    skyboxMat->SetFloat("u_CloudCoverage", m_CloudCoverage);
    skyboxMat->SetFloat("u_CloudQuality", m_CloudQuality);
    skyboxMat->SetFloat("u_Time", m_GlobalTime);
    skyboxMat->SetFloat("u_LightningFlash", m_LightningFlash);
    skyboxMat->SetFloat("u_LightningSeed", m_LightningSeed);
    skyboxMat->SetVec3("u_WindDirection", m_WindDirection);
    skyboxMat->SetFloat("u_WindStrength", m_WindStrength);
    skyboxMat->SetFloat("u_WindSpeed", m_Settings.Clouds.WindSpeedMetersPerSec * m_WindStrength);
    skyboxMat->SetFloat("u_CloudMinHeight", m_Settings.Clouds.MinHeightMeters);
    skyboxMat->SetFloat("u_CloudMaxHeight", m_Settings.Clouds.MaxHeightMeters);
    skyboxMat->SetFloat("u_CloudShellRadiusKm", m_Settings.Clouds.CloudShellRadiusKm);
    skyboxMat->SetFloat("u_CloudType", m_Settings.Clouds.CloudType);
    skyboxMat->SetFloat("u_VerticalShear", m_Settings.Clouds.VerticalShear);
    skyboxMat->SetFloat("u_BaseNoiseScale", m_Settings.Clouds.BaseNoiseScale);
    skyboxMat->SetFloat("u_DetailNoiseScale", m_Settings.Clouds.DetailNoiseScale);
    skyboxMat->SetFloat("u_DetailErosionStrength", m_Settings.Clouds.DetailErosionStrength);
    skyboxMat->SetFloat("u_WeatherMapScale", m_Settings.Clouds.WeatherMapScale);
    skyboxMat->SetInt("u_BaseSteps", m_Settings.Clouds.BaseSteps);
    skyboxMat->SetInt("u_MaxSteps", m_Settings.Clouds.MaxSteps);
    skyboxMat->SetInt("u_ShadowSteps", m_Settings.Clouds.ShadowSteps);
    skyboxMat->SetFloat("u_CloudExtinction", m_Settings.Clouds.Extinction);
    skyboxMat->SetFloat("u_SilverLiningIntensity", m_Settings.Clouds.SilverLiningIntensity);
    skyboxMat->SetFloat("u_CloudResolutionScale", m_Settings.Clouds.ResolutionScale);
    skyboxMat->SetInt("u_CirrusEnabled", m_Settings.Clouds.CirrusEnabled ? 1 : 0);
    skyboxMat->SetFloat("u_CirrusAltitudeMeters", m_Settings.Clouds.CirrusAltitudeMeters);
    skyboxMat->SetFloat("u_CirrusCoverage", m_Settings.Clouds.CirrusCoverage);
    skyboxMat->SetFloat("u_CirrusOpacity", m_Settings.Clouds.CirrusOpacity);
    skyboxMat->SetFloat("u_CirrusScale", m_Settings.Clouds.CirrusScale);

    skyboxMat->SetInt("u_GodRaysEnabled", m_Settings.GodRays.Enabled ? 1 : 0);
    skyboxMat->SetFloat("u_GodRaysIntensity", m_Settings.GodRays.Intensity);
    skyboxMat->SetFloat("u_GodRaysDecay", m_Settings.GodRays.Decay);
    skyboxMat->SetFloat("u_GodRaysDensity", m_Settings.GodRays.Density);
    skyboxMat->SetFloat("u_GodRaysWeight", m_Settings.GodRays.Weight);
    skyboxMat->SetInt("u_GodRaysSamples", m_Settings.GodRays.Samples);

    const float sunWeight = glm::smoothstep(-0.1f, 0.1f, m_SunDirection.y);
    const float moonWeight = 1.0f - sunWeight;
    const glm::vec3 sunDirN = glm::normalize(m_SunDirection);
    const glm::vec3 moonDirN = glm::normalize(m_MoonDirection);
    const glm::vec3 activeLightDir = glm::normalize(sunDirN * sunWeight + moonDirN * moonWeight);
    const float moonPhaseFactor = std::pow(std::max(0.0f, 0.5f - 0.5f * glm::dot(moonDirN, sunDirN)), 1.5f);
    const glm::vec3 activeLightColor = (m_SunColor * m_SunIntensity) * sunWeight
                                     + (m_MoonColor * m_MoonIntensity) * moonWeight * (moonPhaseFactor * 0.45f);
    skyboxMat->SetVec3("u_ActiveLightDir", activeLightDir);
    skyboxMat->SetVec3("u_ActiveLightColor", activeLightColor);

    if (std::fabs(Renderer::GetCloudResolutionScale() - m_Settings.Clouds.ResolutionScale) > 1e-4f) {
        Renderer::SetCloudResolutionScale(m_Settings.Clouds.ResolutionScale);
    }
    skyboxMat->SetFloat("u_StarDensity", m_Settings.Celestials.StarDensity);
    skyboxMat->SetFloat("u_StarBrightness", m_Settings.Celestials.StarBrightness);
    skyboxMat->SetFloat("u_StarTwinkleSpeed", m_Settings.Celestials.StarTwinkleSpeed);
    skyboxMat->SetFloat("u_StarTwinkleAmount", m_Settings.Celestials.StarTwinkleAmount);
    
    skyboxMat->SetInt("u_LightningNodeCount", m_LightningNodeCount);
    skyboxMat->SetVec3("u_PrimaryStrikeDir", m_PrimaryStrikeDir);
    skyboxMat->SetFloat("u_CloudSheetGlowRadiusMeters", m_Settings.Lightning.CloudSheetGlowRadiusMeters);
    skyboxMat->SetFloat("u_LightningBrightness", m_Settings.Lightning.Brightness);
    for (int i = 0; i < 6; i++) {
        if (i < m_LightningNodeCount) {
            skyboxMat->SetVec3("u_LightningNodes[" + std::to_string(i) + "]", m_LightningNodes[i]);
            skyboxMat->SetFloat("u_LightningFlashes[" + std::to_string(i) + "]", m_LightningNodeFlashes[i]);
        } else {
            skyboxMat->SetVec3("u_LightningNodes[" + std::to_string(i) + "]", glm::vec3(0.0f));
            skyboxMat->SetFloat("u_LightningFlashes[" + std::to_string(i) + "]", 0.0f);
        }
    }
    
    if (m_CloudNoiseTexture) {
        skyboxMat->SetTexture3D("u_CloudNoise", m_CloudNoiseTexture);
    }
    if (m_WeatherMapTexture) {
        skyboxMat->SetTexture("u_WeatherMap", m_WeatherMapTexture);
    }
    if (m_CirrusLUTTexture) {
        skyboxMat->SetTexture("u_CirrusLUT", m_CirrusLUTTexture);
    }

    if (m_Atmosphere && m_Atmosphere->IsInitialized()) {
        skyboxMat->SetTexture("u_SkyViewLUT", m_Atmosphere->GetSkyViewLUT());
        skyboxMat->SetTexture("u_TransmittanceLUT", m_Atmosphere->GetTransmittanceLUT());
        skyboxMat->SetVec3("u_SunTransmittance", m_SunTransmittance);
        skyboxMat->SetVec3("u_MoonTransmittance", m_MoonTransmittance);
        skyboxMat->SetVec4("u_AtmosphereParams", glm::vec4(
            m_Settings.Atmosphere.PlanetRadiusKm,
            m_Settings.Atmosphere.AtmosphereHeightKm,
            m_Settings.Atmosphere.MieAnisotropy,
            m_Settings.Atmosphere.SunIntensity));
        skyboxMat->SetInt("u_UseAtmosphereLUT", 1);
    } else {
        skyboxMat->SetInt("u_UseAtmosphereLUT", 0);
    }
}

void EnvironmentSystem::TriggerLightningStrike(const glm::vec3& cameraPos, bool forceCloudToGround)
{
    std::uniform_real_distribution<float> dist01(0.0f, 1.0f);
    std::uniform_real_distribution<float> distAngle(0.0f, glm::two_pi<float>());
    std::uniform_real_distribution<float> distHorizontal(1500.0f, 8000.0f);

    const float angle = distAngle(m_Rng);
    const float horizDist = distHorizontal(m_Rng);
    const glm::vec3 horizOffset(std::cos(angle) * horizDist, 0.0f, std::sin(angle) * horizDist);

    const bool isCloudToGround = forceCloudToGround || (dist01(m_Rng) < m_Settings.Lightning.CloudBaseStrikeChance);

    glm::vec3 startPos;
    glm::vec3 endPos;
    if (isCloudToGround) {
        startPos = glm::vec3(
            cameraPos.x + horizOffset.x,
            cameraPos.y + m_Settings.Clouds.MinHeightMeters,
            cameraPos.z + horizOffset.z);
        const float groundJitterX = (dist01(m_Rng) * 2.0f - 1.0f) * 350.0f;
        const float groundJitterZ = (dist01(m_Rng) * 2.0f - 1.0f) * 350.0f;
        endPos = glm::vec3(startPos.x + groundJitterX, 0.0f, startPos.z + groundJitterZ);
    } else {
        const float minH = m_Settings.Clouds.MinHeightMeters;
        const float maxH = std::max(m_Settings.Clouds.MaxHeightMeters, minH + 200.0f);
        const float h0 = minH + dist01(m_Rng) * (maxH - minH);
        const float h1 = minH + dist01(m_Rng) * (maxH - minH);
        startPos = glm::vec3(cameraPos.x + horizOffset.x, cameraPos.y + h0, cameraPos.z + horizOffset.z);
        const float spanAngle = distAngle(m_Rng);
        const float spanDist = 800.0f + dist01(m_Rng) * 1800.0f;
        endPos = glm::vec3(
            startPos.x + std::cos(spanAngle) * spanDist,
            cameraPos.y + h1,
            startPos.z + std::sin(spanAngle) * spanDist);
    }

    auto subdivide3D = [&](const glm::vec3& a, const glm::vec3& b, int subdivisions, float dispFraction, bool clampGround) {
        std::vector<glm::vec3> points = { a, b };
        std::uniform_real_distribution<float> signedDist(-1.0f, 1.0f);

        for (int lvl = 0; lvl < subdivisions; ++lvl) {
            std::vector<glm::vec3> nextPoints;
            nextPoints.reserve(points.size() * 2 - 1);
            for (size_t i = 0; i + 1 < points.size(); ++i) {
                const glm::vec3& p0 = points[i];
                const glm::vec3& p1 = points[i + 1];
                const float segLen = glm::length(p1 - p0);
                glm::vec3 mid = 0.5f * (p0 + p1);
                glm::vec3 jitter(
                    signedDist(m_Rng),
                    signedDist(m_Rng) * 0.45f,
                    signedDist(m_Rng));
                mid += jitter * (segLen * dispFraction);
                if (clampGround && mid.y < 0.0f) {
                    mid.y = 0.0f;
                }
                nextPoints.push_back(p0);
                nextPoints.push_back(mid);
            }
            nextPoints.push_back(points.back());
            points = std::move(nextPoints);
        }
        return points;
    };

    m_LightningSegments.clear();

    // Primary bolt: 6 subdivisions -> 64 finer trunk segments
    const int primarySubdivs = 6;
    std::vector<glm::vec3> trunk = subdivide3D(startPos, endPos, primarySubdivs, 0.22f, isCloudToGround);
    for (size_t i = 0; i + 1 < trunk.size(); ++i) {
        m_LightningSegments.push_back(LightningSegment{ trunk[i], trunk[i + 1], 1.0f, 1.0f });
    }

    // 2-3 secondary branches (3 subdivisions each)
    const int branchCount = 2 + static_cast<int>(m_Rng() % 2);
    const glm::vec3 trunkDir = glm::normalize(endPos - startPos);
    for (int b = 0; b < branchCount; ++b) {
        const size_t minIdx = std::max<size_t>(1, trunk.size() / 6);
        const size_t maxIdx = std::max(minIdx + 1, (trunk.size() * 3) / 4);
        const size_t spawnIdx = minIdx + (m_Rng() % (maxIdx - minIdx));
        const glm::vec3 branchStart = trunk[spawnIdx];

        const float branchAngle = distAngle(m_Rng);
        const float branchLen = (0.28f + 0.20f * dist01(m_Rng)) * glm::length(endPos - startPos);
        glm::vec3 branchDir = glm::normalize(
            trunkDir * 0.7f +
            glm::vec3(std::cos(branchAngle) * 0.7f, -0.25f, std::sin(branchAngle) * 0.7f));
        glm::vec3 branchEnd = branchStart + branchDir * branchLen;
        if (isCloudToGround && branchEnd.y < 0.0f) {
            branchEnd.y = 0.0f;
        }

        std::vector<glm::vec3> branchPts = subdivide3D(branchStart, branchEnd, 3, 0.24f, isCloudToGround);
        const size_t segCount = branchPts.size() - 1;
        for (size_t i = 0; i < segCount; ++i) {
            const float t = (segCount > 1)
                ? static_cast<float>(i) / static_cast<float>(segCount - 1)
                : 0.0f;
            const float thickness = glm::mix(0.60f, 0.15f, t);
            const float intensity = glm::mix(0.75f, 0.20f, t);
            m_LightningSegments.push_back(LightningSegment{ branchPts[i], branchPts[i + 1], thickness, intensity });
        }
    }

    // Populate upper bolt nodes (0..5) for localized cloud sheet scattering
    m_LightningNodeCount = std::min(6, static_cast<int>(trunk.size()));
    const size_t upperSpan = std::max<size_t>(1, trunk.size() / 2);
    for (int k = 0; k < m_LightningNodeCount; ++k) {
        const size_t idx = (m_LightningNodeCount > 1)
            ? (static_cast<size_t>(k) * upperSpan) / static_cast<size_t>(m_LightningNodeCount - 1)
            : 0;
        m_LightningNodes[k] = trunk[std::min(idx, trunk.size() - 1)];
        m_LightningNodeFlashes[k] = 1.0f;
    }

    const glm::vec3 strikeOrigin = startPos;
    const glm::vec3 delta = strikeOrigin - cameraPos;
    const float distanceMeters = glm::length(delta);
    m_PrimaryStrikeDir = (distanceMeters > 1e-4f) ? (delta / distanceMeters) : glm::vec3(0.0f, 1.0f, 0.0f);

    m_LightningSeed = 1.0f + dist01(m_Rng) * 10000.0f;
    m_LightningElapsed = 0.0f;
    m_LightningDuration = 0.45f;
    m_LightningActive = true;
    m_LightningFlash = 1.0f;

    if (m_OnLightningStrike) {
        m_OnLightningStrike(strikeOrigin, distanceMeters);
    }
    PlayThunderAudio(distanceMeters);
}

void EnvironmentSystem::RenderLightning(const Camera& camera)
{
    if (m_LightningFlash <= 0.001f || m_LightningSegments.empty()) {
        return;
    }
    if (!m_LightningRenderer) {
        m_LightningRenderer = std::make_unique<LightningRenderer>();
        if (!m_LightningRenderer->Init()) {
            return;
        }
    }
    m_LightningRenderer->Render(camera, m_LightningSegments, m_Settings.Lightning, m_LightningFlash);
}

void EnvironmentSystem::PlayThunderAudio(float distance)
{
    // TODO: AudioSubsystem integration
    // 1. Base delay time: Speed of sound is ~343 m/s. 
    //    Delay = distance / 343.0f;
    // 2. Schedule audio playback in the audio system with this delay.
    // 3. Play a 3D thunder sound positioned at (m_LightningDirection * distance)
    // 
    // e.g. AudioSystem::Play3DSoundDelayed("thunder.wav", m_LightningDirection * distance, delay);
}

} // namespace HuntEngine
