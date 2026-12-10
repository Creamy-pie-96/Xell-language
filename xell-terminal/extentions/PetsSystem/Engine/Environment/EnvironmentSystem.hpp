#pragma once

#include <glm/glm.hpp>
#include <functional>
#include <memory>
#include <random>
#include <vector>
#include "Materials/Material.hpp"
#include "Renderer/SceneData.hpp"
#include "Particles/ParticleEmitter.hpp"
#include "Camera/Camera.hpp"
#include "Environment/SkySettings.hpp"
#include "Environment/LightningRenderer.hpp"

namespace HuntEngine {

class AtmosphereSystem;

struct WeatherState {
    float CloudCoverage = 0.0f; // 0.0 to 1.0
    float Precipitation = 0.0f; // 0.0 to 1.0
    float Temperature = 20.0f;  // Celsius
};

class EnvironmentSystem {
public:
    EnvironmentSystem();
    ~EnvironmentSystem();

    void Update(float deltaTime, const Camera& camera);
    
    // Fluent setters for configuration
    EnvironmentSystem& SetTimeOfDay(float time);
    EnvironmentSystem& SetDayLengthMultiplier(float multiplier);
    EnvironmentSystem& SetCloudCoverage(float coverage);
    EnvironmentSystem& SetPrecipitation(float precipitation);
    EnvironmentSystem& SetTemperature(float temperature);
    
    // Light toggles
    float GetSunIntensity() const { return m_SunIntensity; }
    void SetSunIntensity(float intensity) { m_SunIntensity = intensity; }
    float GetMoonIntensity() const { return m_MoonIntensity; }
    void SetMoonIntensity(float intensity) { m_MoonIntensity = intensity; }
    
    // Weather APIs
    EnvironmentSystem& SetWeather(const WeatherState& state);
    EnvironmentSystem& SetWeather(float cloudCoverage, float precipitation, float temperature);
    EnvironmentSystem& SetCloudQuality(float quality) { m_CloudQuality = glm::clamp(quality, 0.1f, 3.0f); return *this; }

    // SkySettings & Weather Blending APIs
    void SetSkySettings(const SkySettings& settings);
    const SkySettings& GetSkySettings() const { return m_Settings; }
    void BlendToSettings(const SkySettings& target, float durationSec);
    void BlendWeather(float targetCoverage, float targetCloudType, float targetPrecipitation, float durationSec);
    float GetCloudCoverage() const { return m_CloudCoverage; }
    float GetPrecipitation() const { return m_Precipitation; }
    
    // Outputs
    glm::vec3 GetSunDirection() const { return m_SunDirection; }
    glm::vec3 GetMoonDirection() const { return m_MoonDirection; }
    glm::vec3 GetMoonRight() const { return m_MoonRight; }
    glm::vec3 GetMoonUp() const { return m_MoonUp; }
    glm::vec3 GetSunColor() const { return m_SunColor; }
    glm::vec3 GetMoonColor() const { return m_MoonColor; }
    
    // Generate directional light for the scene (combines sun/moon based on elevation and clouds)
    DirectionalLightData GetDirectionalLight() const;

    // Get current environment params for GlobalSceneData
    glm::vec4 GetEnvironmentParams() const { return glm::vec4(m_Wetness, m_LightningFlash, m_CloudQuality, 0.0f); }
    glm::vec4 GetWindData() const { return glm::vec4(m_WindDirection, m_WindStrength); }

    // Lightning & Thunder APIs
    using LightningStrikeCallback = std::function<void(const glm::vec3& position, float distanceMeters)>;
    void SetOnLightningStrike(LightningStrikeCallback cb) { m_OnLightningStrike = std::move(cb); }
    void TriggerLightningStrike(const glm::vec3& cameraPos, bool forceCloudToGround = false);
    void RenderLightning(const Camera& camera);
    const std::vector<LightningSegment>& GetLightningSegments() const { return m_LightningSegments; }
    glm::vec3 GetPrimaryStrikeDir() const { return m_PrimaryStrikeDir; }
    float GetLightningFlash() const { return m_LightningFlash; }

    // Apply uniforms to the skybox material
    void ApplyToSkybox(std::shared_ptr<Material>& skyboxMat) const;
    void UpdateAtmosphere() const;
    AtmosphereSystem* GetAtmosphereSystem() const { return m_Atmosphere.get(); }
    glm::vec3 GetSunTransmittance() const { return m_SunTransmittance; }
    glm::vec3 GetMoonTransmittance() const { return m_MoonTransmittance; }
    
    // Update and render particles attached to the active camera
    void UpdateParticles(float deltaTime, const Camera& camera);
    void SetMarineSnowEnabled(bool enabled) { m_MarineSnowEnabled = enabled; }
    bool IsMarineSnowEnabled() const { return m_MarineSnowEnabled; }
    void RenderParticles(const Camera& camera);

private:
    void Recalculate();
    
    // TODO: AudioSubsystem integration
    void PlayThunderAudio(float distance);

    glm::vec3 m_SunDirection;
    glm::vec3 m_MoonDirection;
    glm::vec3 m_MoonRight = glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 m_MoonUp = glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 m_SunColor;
    glm::vec3 m_MoonColor;
    
    float m_SunIntensity;
    float m_MoonIntensity;
    float m_TimeOfDay = 12.0f; // 0.0 to 24.0
    float m_GlobalTime = 0.0f; // Continuous time without wrapping
    float m_DayLengthMultiplier = 1.0f; // Speed of time
    float m_CloudCoverage = 0.5f; // 0.0 to 1.0
    float m_CloudQuality = 1.0f; // Multiplier for raymarching step count (1.0 is default)
    
    float m_Precipitation = 0.0f; // 0.0 to 1.0
    float m_Temperature = 20.0f;  // Celsius
    bool m_MarineSnowEnabled = true;
    
    // Wetness and Lightning
    float m_Wetness = 0.0f; // 0.0 to 1.0
    float m_WetnessAccumulationRate = 0.1f; // per second (when raining)
    float m_WetnessEvaporationRate = 0.05f; // per second (when dry/warm)
    
    float m_LightningFlash = 0.0f; // 0.0 to 1.0 intensity
    float m_LightningCooldown = 0.0f; // Seconds until next possible flash
    float m_LightningSeed = 1.0f; // Unique seed per strike event
    float m_LightningElapsed = 0.0f; // Time since strike started
    float m_LightningDuration = 0.45f; // Multi-stroke flicker duration
    bool m_LightningActive = false;
    
    // CPU-side lightning node state & 3D bolt geometry
    int m_LightningNodeCount = 0;
    glm::vec3 m_LightningNodes[6]{};
    float m_LightningNodeFlashes[6]{};
    glm::vec3 m_PrimaryStrikeDir{0.0f, 0.0f, -1.0f};
    std::vector<LightningSegment> m_LightningSegments;
    LightningStrikeCallback m_OnLightningStrike;
    std::unique_ptr<LightningRenderer> m_LightningRenderer;
    std::mt19937 m_Rng{std::random_device{}()};
    
    // Wind
    glm::vec3 m_WindDirection = glm::vec3(1.0f, 0.0f, 0.5f); // Normalized direction
    float m_WindStrength = 1.0f;

    // Preset-driven sky settings & weather blend state
    SkySettings m_Settings;
    bool m_HasBlendTarget = false;
    SkySettings m_BlendStartSettings;
    SkySettings m_BlendTargetSettings;
    float m_BlendElapsed = 0.0f;
    float m_BlendDuration = 0.0f;
    float m_BlendStartPrecipitation = 0.0f;
    float m_TargetPrecipitation = 0.0f;
    float m_TargetCloudType = 0.5f;

    std::unique_ptr<ParticleEmitter> m_ParticleEmitter;
    std::shared_ptr<Texture3D> m_CloudNoiseTexture;
    std::shared_ptr<Texture2D> m_WeatherMapTexture;
    std::shared_ptr<Texture2D> m_CirrusLUTTexture;
    mutable std::unique_ptr<AtmosphereSystem> m_Atmosphere;
    float m_LastCameraY = 0.0f;
    glm::vec3 m_SunTransmittance{1.0f};
    glm::vec3 m_MoonTransmittance{1.0f};
};

} // namespace HuntEngine
