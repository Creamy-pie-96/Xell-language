#include "SkyPresetHandler.hpp"
#include <glm/glm.hpp>
#include <iostream>
#include <sstream>

namespace HuntEngine {

namespace {

bool IsFiniteVec3(const glm::vec3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool ValidateRange(const std::string& filepath, const char* key, float val, float lo, float hi)
{
    if (!std::isfinite(val) || val < lo || val > hi) {
        std::cerr << "[SkyPresetHandler] Invalid '" << key << "' = " << val
                  << " in '" << filepath << "' (expected [" << lo << ", " << hi << "])\n";
        return false;
    }
    return true;
}

bool ValidateMin(const std::string& filepath, const char* key, float val, float lo, bool strict = false)
{
    bool ok = std::isfinite(val) && (strict ? (val > lo) : (val >= lo));
    if (!ok) {
        std::cerr << "[SkyPresetHandler] Invalid '" << key << "' = " << val
                  << " in '" << filepath << "' (expected " << (strict ? ">" : ">=") << " " << lo << ")\n";
        return false;
    }
    return true;
}

} // namespace

SkySettings SkyPresetHandler::ParseSettings(const PresetData& data)
{
    SkySettings s; // Defaults

    // [atmosphere]
    s.Atmosphere.PlanetRadiusKm        = data.GetFloat("atmosphere", "planet_radius_km",        s.Atmosphere.PlanetRadiusKm);
    s.Atmosphere.AtmosphereHeightKm    = data.GetFloat("atmosphere", "atmosphere_height_km",    s.Atmosphere.AtmosphereHeightKm);
    s.Atmosphere.RayleighScattering    = data.GetVec3 ("atmosphere", "rayleigh_scattering",     s.Atmosphere.RayleighScattering);
    s.Atmosphere.RayleighScaleHeightKm = data.GetFloat("atmosphere", "rayleigh_scale_height_km", s.Atmosphere.RayleighScaleHeightKm);
    s.Atmosphere.MieScattering         = data.GetFloat("atmosphere", "mie_scattering",          s.Atmosphere.MieScattering);
    s.Atmosphere.MieExtinction         = data.GetFloat("atmosphere", "mie_extinction",          s.Atmosphere.MieExtinction);
    s.Atmosphere.MieScaleHeightKm      = data.GetFloat("atmosphere", "mie_scale_height_km",      s.Atmosphere.MieScaleHeightKm);
    s.Atmosphere.MieAnisotropy         = data.GetFloat("atmosphere", "mie_anisotropy",          s.Atmosphere.MieAnisotropy);
    s.Atmosphere.GroundAlbedo          = data.GetVec3 ("atmosphere", "ground_albedo",           s.Atmosphere.GroundAlbedo);
    s.Atmosphere.SunIntensity          = data.GetFloat("atmosphere", "sun_intensity",           s.Atmosphere.SunIntensity);
    s.Atmosphere.MoonIntensity         = data.GetFloat("atmosphere", "moon_intensity",          s.Atmosphere.MoonIntensity);

    // [celestials]
    s.Celestials.SunAngularDiameterDeg  = data.GetFloat("celestials", "sun_angular_diameter_deg",  s.Celestials.SunAngularDiameterDeg);
    s.Celestials.MoonAngularDiameterDeg = data.GetFloat("celestials", "moon_angular_diameter_deg", s.Celestials.MoonAngularDiameterDeg);
    s.Celestials.MoonPhase              = data.GetFloat("celestials", "moon_phase",                s.Celestials.MoonPhase);
    s.Celestials.LockMoonOppositeSun    = data.GetBool ("celestials", "lock_moon_opposite_sun",    s.Celestials.LockMoonOppositeSun);
    s.Celestials.StarDensity            = data.GetFloat("celestials", "star_density",              s.Celestials.StarDensity);
    s.Celestials.StarBrightness         = data.GetFloat("celestials", "star_brightness",           s.Celestials.StarBrightness);
    s.Celestials.StarTwinkleSpeed       = data.GetFloat("celestials", "star_twinkle_speed",        s.Celestials.StarTwinkleSpeed);
    s.Celestials.StarTwinkleAmount      = data.GetFloat("celestials", "star_twinkle_amount",       s.Celestials.StarTwinkleAmount);

    // [clouds]
    s.Clouds.MinHeightMeters        = data.GetFloat("clouds", "min_height_meters",        s.Clouds.MinHeightMeters);
    s.Clouds.MaxHeightMeters        = data.GetFloat("clouds", "max_height_meters",        s.Clouds.MaxHeightMeters);
    s.Clouds.CloudShellRadiusKm     = data.GetFloat("clouds", "cloud_shell_radius_km",    s.Clouds.CloudShellRadiusKm);
    s.Clouds.Coverage               = data.GetFloat("clouds", "coverage",                 s.Clouds.Coverage);
    s.Clouds.CloudType              = data.GetFloat("clouds", "cloud_type",               s.Clouds.CloudType);
    s.Clouds.WindDirection          = data.GetVec3 ("clouds", "wind_direction",           s.Clouds.WindDirection);
    s.Clouds.WindSpeedMetersPerSec  = data.GetFloat("clouds", "wind_speed_meters_per_sec", s.Clouds.WindSpeedMetersPerSec);
    s.Clouds.VerticalShear          = data.GetFloat("clouds", "vertical_shear",           s.Clouds.VerticalShear);
    s.Clouds.BaseNoiseScale         = data.GetFloat("clouds", "base_noise_scale",         s.Clouds.BaseNoiseScale);
    s.Clouds.DetailNoiseScale       = data.GetFloat("clouds", "detail_noise_scale",       s.Clouds.DetailNoiseScale);
    s.Clouds.DetailErosionStrength  = data.GetFloat("clouds", "detail_erosion_strength",  s.Clouds.DetailErosionStrength);
    s.Clouds.WeatherMapScale        = data.GetFloat("clouds", "weather_map_scale",        s.Clouds.WeatherMapScale);
    s.Clouds.BaseSteps              = data.GetInt  ("clouds", "base_steps",               s.Clouds.BaseSteps);
    s.Clouds.MaxSteps               = data.GetInt  ("clouds", "max_steps",                s.Clouds.MaxSteps);
    s.Clouds.ShadowSteps            = data.GetInt  ("clouds", "shadow_steps",             s.Clouds.ShadowSteps);
    s.Clouds.Extinction             = data.GetFloat("clouds", "extinction",               s.Clouds.Extinction);
    s.Clouds.SilverLiningIntensity  = data.GetFloat("clouds", "silver_lining_intensity",  s.Clouds.SilverLiningIntensity);
    s.Clouds.ResolutionScale        = data.GetFloat("clouds", "resolution_scale",         s.Clouds.ResolutionScale);
    s.Clouds.CirrusEnabled          = data.GetBool ("clouds", "cirrus_enabled",           s.Clouds.CirrusEnabled);
    s.Clouds.CirrusAltitudeMeters   = data.GetFloat("clouds", "cirrus_altitude_meters",   s.Clouds.CirrusAltitudeMeters);
    s.Clouds.CirrusCoverage         = data.GetFloat("clouds", "cirrus_coverage",          s.Clouds.CirrusCoverage);
    s.Clouds.CirrusOpacity          = data.GetFloat("clouds", "cirrus_opacity",           s.Clouds.CirrusOpacity);
    s.Clouds.CirrusScale            = data.GetFloat("clouds", "cirrus_scale",             s.Clouds.CirrusScale);

    // [lightning]
    s.Lightning.MinPrecipitationToStrike   = data.GetFloat("lightning", "min_precipitation_to_strike",    s.Lightning.MinPrecipitationToStrike);
    s.Lightning.CooldownMinSec             = data.GetFloat("lightning", "cooldown_min_sec",               s.Lightning.CooldownMinSec);
    s.Lightning.CooldownMaxSec             = data.GetFloat("lightning", "cooldown_max_sec",               s.Lightning.CooldownMaxSec);
    s.Lightning.BoltCoreWidthMeters        = data.GetFloat("lightning", "bolt_core_width_meters",         s.Lightning.BoltCoreWidthMeters);
    s.Lightning.BoltGlowRadiusMeters       = data.GetFloat("lightning", "bolt_glow_radius_meters",        s.Lightning.BoltGlowRadiusMeters);
    s.Lightning.CloudSheetGlowRadiusMeters = data.GetFloat("lightning", "cloud_sheet_glow_radius_meters", s.Lightning.CloudSheetGlowRadiusMeters);
    s.Lightning.CloudBaseStrikeChance      = data.GetFloat("lightning", "cloud_base_strike_chance",       s.Lightning.CloudBaseStrikeChance);
    s.Lightning.Brightness                 = data.GetFloat("lightning", "brightness",                     s.Lightning.Brightness);

    // [god_rays]
    s.GodRays.Enabled   = data.GetBool ("god_rays", "enabled",   s.GodRays.Enabled);
    s.GodRays.Intensity = data.GetFloat("god_rays", "intensity", s.GodRays.Intensity);
    s.GodRays.Decay     = data.GetFloat("god_rays", "decay",     s.GodRays.Decay);
    s.GodRays.Density   = data.GetFloat("god_rays", "density",   s.GodRays.Density);
    s.GodRays.Weight    = data.GetFloat("god_rays", "weight",    s.GodRays.Weight);
    s.GodRays.Samples   = data.GetInt  ("god_rays", "samples",   s.GodRays.Samples);

    return s;
}

bool SkyPresetHandler::ValidatePreset(const std::string& filepath,
                                      const PresetData& data) const
{
    if (data.GetType() != "sky") {
        std::cerr << "[SkyPresetHandler] Expected [preset] type = \"sky\" in '" << filepath << "'\n";
        return false;
    }

    float blendDuration = data.GetFloat("preset", "blend_duration", 0.0f);
    if (!ValidateMin(filepath, "preset.blend_duration", blendDuration, 0.0f, false)) {
        return false;
    }

    SkySettings s = ParseSettings(data);

    // [atmosphere]
    if (!ValidateMin(filepath, "atmosphere.planet_radius_km", s.Atmosphere.PlanetRadiusKm, 0.0f, true)) return false;
    if (!ValidateMin(filepath, "atmosphere.atmosphere_height_km", s.Atmosphere.AtmosphereHeightKm, 0.0f, true)) return false;
    if (!IsFiniteVec3(s.Atmosphere.RayleighScattering) ||
        s.Atmosphere.RayleighScattering.x < 0.0f ||
        s.Atmosphere.RayleighScattering.y < 0.0f ||
        s.Atmosphere.RayleighScattering.z < 0.0f) {
        std::cerr << "[SkyPresetHandler] Invalid 'atmosphere.rayleigh_scattering' in '" << filepath << "'\n";
        return false;
    }
    if (!ValidateMin(filepath, "atmosphere.rayleigh_scale_height_km", s.Atmosphere.RayleighScaleHeightKm, 0.0f, true)) return false;
    if (!ValidateMin(filepath, "atmosphere.mie_scattering", s.Atmosphere.MieScattering, 0.0f, false)) return false;
    if (!ValidateMin(filepath, "atmosphere.mie_extinction", s.Atmosphere.MieExtinction, 0.0f, false)) return false;
    if (!ValidateMin(filepath, "atmosphere.mie_scale_height_km", s.Atmosphere.MieScaleHeightKm, 0.0f, true)) return false;
    if (!ValidateRange(filepath, "atmosphere.mie_anisotropy", s.Atmosphere.MieAnisotropy, -0.999f, 0.999f)) return false;
    if (!IsFiniteVec3(s.Atmosphere.GroundAlbedo) ||
        s.Atmosphere.GroundAlbedo.x < 0.0f || s.Atmosphere.GroundAlbedo.x > 1.0f ||
        s.Atmosphere.GroundAlbedo.y < 0.0f || s.Atmosphere.GroundAlbedo.y > 1.0f ||
        s.Atmosphere.GroundAlbedo.z < 0.0f || s.Atmosphere.GroundAlbedo.z > 1.0f) {
        std::cerr << "[SkyPresetHandler] Invalid 'atmosphere.ground_albedo' in '" << filepath << "' (expected [0, 1])\n";
        return false;
    }
    if (!ValidateMin(filepath, "atmosphere.sun_intensity", s.Atmosphere.SunIntensity, 0.0f, false)) return false;
    if (!ValidateMin(filepath, "atmosphere.moon_intensity", s.Atmosphere.MoonIntensity, 0.0f, false)) return false;

    // [celestials]
    if (!ValidateMin(filepath, "celestials.sun_angular_diameter_deg", s.Celestials.SunAngularDiameterDeg, 0.0f, true)) return false;
    if (!ValidateMin(filepath, "celestials.moon_angular_diameter_deg", s.Celestials.MoonAngularDiameterDeg, 0.0f, true)) return false;
    if (!ValidateRange(filepath, "celestials.moon_phase", s.Celestials.MoonPhase, 0.0f, 1.0f)) return false;
    if (!ValidateRange(filepath, "celestials.star_density", s.Celestials.StarDensity, 0.0f, 1.0f)) return false;
    if (!ValidateMin(filepath, "celestials.star_brightness", s.Celestials.StarBrightness, 0.0f, false)) return false;
    if (!ValidateMin(filepath, "celestials.star_twinkle_speed", s.Celestials.StarTwinkleSpeed, 0.0f, false)) return false;
    if (!ValidateRange(filepath, "celestials.star_twinkle_amount", s.Celestials.StarTwinkleAmount, 0.0f, 1.0f)) return false;

    // [clouds]
    if (!ValidateMin(filepath, "clouds.min_height_meters", s.Clouds.MinHeightMeters, 0.0f, true)) return false;
    if (s.Clouds.MaxHeightMeters <= s.Clouds.MinHeightMeters) {
        std::cerr << "[SkyPresetHandler] Invalid cloud heights in '" << filepath
                  << "': max_height_meters (" << s.Clouds.MaxHeightMeters
                  << ") must be > min_height_meters (" << s.Clouds.MinHeightMeters << ")\n";
        return false;
    }
    if (!ValidateMin(filepath, "clouds.cloud_shell_radius_km", s.Clouds.CloudShellRadiusKm, 0.0f, true)) return false;
    if (!ValidateRange(filepath, "clouds.coverage", s.Clouds.Coverage, 0.0f, 1.0f)) return false;
    if (!ValidateRange(filepath, "clouds.cloud_type", s.Clouds.CloudType, 0.0f, 1.0f)) return false;
    if (!IsFiniteVec3(s.Clouds.WindDirection) || glm::length(s.Clouds.WindDirection) <= 1e-5f) {
        std::cerr << "[SkyPresetHandler] Invalid 'clouds.wind_direction' in '" << filepath << "' (must be non-zero)\n";
        return false;
    }
    if (!ValidateMin(filepath, "clouds.wind_speed_meters_per_sec", s.Clouds.WindSpeedMetersPerSec, 0.0f, false)) return false;
    if (!ValidateMin(filepath, "clouds.vertical_shear", s.Clouds.VerticalShear, 0.0f, false)) return false;
    if (!ValidateMin(filepath, "clouds.base_noise_scale", s.Clouds.BaseNoiseScale, 0.0f, true)) return false;
    if (!ValidateMin(filepath, "clouds.detail_noise_scale", s.Clouds.DetailNoiseScale, 0.0f, true)) return false;
    if (!ValidateRange(filepath, "clouds.detail_erosion_strength", s.Clouds.DetailErosionStrength, 0.0f, 1.0f)) return false;
    if (!ValidateMin(filepath, "clouds.weather_map_scale", s.Clouds.WeatherMapScale, 0.0f, true)) return false;
    if (s.Clouds.BaseSteps < 1) {
        std::cerr << "[SkyPresetHandler] Invalid 'clouds.base_steps' = " << s.Clouds.BaseSteps << " (expected >= 1)\n";
        return false;
    }
    if (s.Clouds.MaxSteps < s.Clouds.BaseSteps) {
        std::cerr << "[SkyPresetHandler] Invalid 'clouds.max_steps' = " << s.Clouds.MaxSteps
                  << " (expected >= base_steps " << s.Clouds.BaseSteps << ")\n";
        return false;
    }
    if (s.Clouds.ShadowSteps < 1) {
        std::cerr << "[SkyPresetHandler] Invalid 'clouds.shadow_steps' = " << s.Clouds.ShadowSteps << " (expected >= 1)\n";
        return false;
    }
    if (!ValidateMin(filepath, "clouds.extinction", s.Clouds.Extinction, 0.0f, false)) return false;
    if (!ValidateMin(filepath, "clouds.silver_lining_intensity", s.Clouds.SilverLiningIntensity, 0.0f, false)) return false;
    if (!ValidateRange(filepath, "clouds.resolution_scale", s.Clouds.ResolutionScale, 0.1f, 1.0f)) return false;
    if (!ValidateMin(filepath, "clouds.cirrus_altitude_meters", s.Clouds.CirrusAltitudeMeters, 0.0f, true)) return false;
    if (!ValidateRange(filepath, "clouds.cirrus_coverage", s.Clouds.CirrusCoverage, 0.0f, 1.0f)) return false;
    if (!ValidateRange(filepath, "clouds.cirrus_opacity", s.Clouds.CirrusOpacity, 0.0f, 1.0f)) return false;
    if (!ValidateMin(filepath, "clouds.cirrus_scale", s.Clouds.CirrusScale, 0.0f, true)) return false;

    // [lightning]
    if (!ValidateRange(filepath, "lightning.min_precipitation_to_strike", s.Lightning.MinPrecipitationToStrike, 0.0f, 1.0f)) return false;
    if (!ValidateMin(filepath, "lightning.cooldown_min_sec", s.Lightning.CooldownMinSec, 0.0f, false)) return false;
    if (s.Lightning.CooldownMaxSec < s.Lightning.CooldownMinSec) {
        std::cerr << "[SkyPresetHandler] Invalid 'lightning.cooldown_max_sec' (" << s.Lightning.CooldownMaxSec
                  << ") < cooldown_min_sec (" << s.Lightning.CooldownMinSec << ")\n";
        return false;
    }
    if (!ValidateMin(filepath, "lightning.bolt_core_width_meters", s.Lightning.BoltCoreWidthMeters, 0.0f, true)) return false;
    if (!ValidateMin(filepath, "lightning.bolt_glow_radius_meters", s.Lightning.BoltGlowRadiusMeters, 0.0f, true)) return false;
    if (!ValidateMin(filepath, "lightning.cloud_sheet_glow_radius_meters", s.Lightning.CloudSheetGlowRadiusMeters, 0.0f, true)) return false;
    if (!ValidateRange(filepath, "lightning.cloud_base_strike_chance", s.Lightning.CloudBaseStrikeChance, 0.0f, 1.0f)) return false;
    if (!ValidateMin(filepath, "lightning.brightness", s.Lightning.Brightness, 0.0f, false)) return false;

    // [god_rays]
    if (!ValidateMin(filepath, "god_rays.intensity", s.GodRays.Intensity, 0.0f, false)) return false;
    if (!ValidateRange(filepath, "god_rays.decay", s.GodRays.Decay, 0.0f, 1.0f)) return false;
    if (!ValidateRange(filepath, "god_rays.density", s.GodRays.Density, 0.0f, 2.0f)) return false;
    if (!ValidateMin(filepath, "god_rays.weight", s.GodRays.Weight, 0.0f, false)) return false;
    if (s.GodRays.Samples < 1 || s.GodRays.Samples > 32) {
        std::cerr << "[SkyPresetHandler] Invalid 'god_rays.samples' = " << s.GodRays.Samples
                  << " in '" << filepath << "' (expected [1, 32])\n";
        return false;
    }

    return true;
}

void SkyPresetHandler::ApplyPreset(const std::string& filepath,
                                   const PresetData& data)
{
    if (!m_Env) {
        std::cerr << "[SkyPresetHandler] ApplyPreset('" << filepath << "') skipped: EnvironmentSystem is null.\n";
        return;
    }

    SkySettings settings = ParseSettings(data);
    settings.Clouds.WindDirection = glm::normalize(settings.Clouds.WindDirection);

    float blendDuration = data.GetFloat("preset", "blend_duration", 0.0f);
    if (blendDuration > 0.0f) {
        m_Env->BlendToSettings(settings, blendDuration);
    } else {
        m_Env->SetSkySettings(settings);
    }
}

std::string SkyPresetHandler::GetDefaultTemplate() const
{
    SkySettings d;
    std::ostringstream ss;
    ss << "[preset]\n"
       << "type = sky\n"
       << "version = 1\n"
       << "blend_duration = 0.0\n\n"
       << "[atmosphere]\n"
       << "planet_radius_km = " << d.Atmosphere.PlanetRadiusKm << "\n"
       << "atmosphere_height_km = " << d.Atmosphere.AtmosphereHeightKm << "\n"
       << "rayleigh_scattering = " << d.Atmosphere.RayleighScattering.x << ", "
                                   << d.Atmosphere.RayleighScattering.y << ", "
                                   << d.Atmosphere.RayleighScattering.z << "\n"
       << "rayleigh_scale_height_km = " << d.Atmosphere.RayleighScaleHeightKm << "\n"
       << "mie_scattering = " << d.Atmosphere.MieScattering << "\n"
       << "mie_extinction = " << d.Atmosphere.MieExtinction << "\n"
       << "mie_scale_height_km = " << d.Atmosphere.MieScaleHeightKm << "\n"
       << "mie_anisotropy = " << d.Atmosphere.MieAnisotropy << "\n"
       << "ground_albedo = " << d.Atmosphere.GroundAlbedo.x << ", "
                             << d.Atmosphere.GroundAlbedo.y << ", "
                             << d.Atmosphere.GroundAlbedo.z << "\n"
       << "sun_intensity = " << d.Atmosphere.SunIntensity << "\n"
       << "moon_intensity = " << d.Atmosphere.MoonIntensity << "\n\n"
       << "[celestials]\n"
       << "sun_angular_diameter_deg = " << d.Celestials.SunAngularDiameterDeg << "\n"
       << "moon_angular_diameter_deg = " << d.Celestials.MoonAngularDiameterDeg << "\n"
       << "moon_phase = " << d.Celestials.MoonPhase << "\n"
       << "lock_moon_opposite_sun = " << (d.Celestials.LockMoonOppositeSun ? "true" : "false") << "\n"
       << "star_density = " << d.Celestials.StarDensity << "\n"
       << "star_brightness = " << d.Celestials.StarBrightness << "\n"
       << "star_twinkle_speed = " << d.Celestials.StarTwinkleSpeed << "\n"
       << "star_twinkle_amount = " << d.Celestials.StarTwinkleAmount << "\n\n"
       << "[clouds]\n"
       << "min_height_meters = " << d.Clouds.MinHeightMeters << "\n"
       << "max_height_meters = " << d.Clouds.MaxHeightMeters << "\n"
       << "cloud_shell_radius_km = " << d.Clouds.CloudShellRadiusKm << "\n"
       << "coverage = " << d.Clouds.Coverage << "\n"
       << "cloud_type = " << d.Clouds.CloudType << "\n"
       << "wind_direction = " << d.Clouds.WindDirection.x << ", "
                              << d.Clouds.WindDirection.y << ", "
                              << d.Clouds.WindDirection.z << "\n"
       << "wind_speed_meters_per_sec = " << d.Clouds.WindSpeedMetersPerSec << "\n"
       << "vertical_shear = " << d.Clouds.VerticalShear << "\n"
       << "base_noise_scale = " << d.Clouds.BaseNoiseScale << "\n"
       << "detail_noise_scale = " << d.Clouds.DetailNoiseScale << "\n"
       << "detail_erosion_strength = " << d.Clouds.DetailErosionStrength << "\n"
       << "weather_map_scale = " << d.Clouds.WeatherMapScale << "\n"
       << "base_steps = " << d.Clouds.BaseSteps << "\n"
       << "max_steps = " << d.Clouds.MaxSteps << "\n"
       << "shadow_steps = " << d.Clouds.ShadowSteps << "\n"
       << "extinction = " << d.Clouds.Extinction << "\n"
       << "silver_lining_intensity = " << d.Clouds.SilverLiningIntensity << "\n"
       << "resolution_scale = " << d.Clouds.ResolutionScale << "\n"
       << "cirrus_enabled = " << (d.Clouds.CirrusEnabled ? "true" : "false") << "\n"
       << "cirrus_altitude_meters = " << d.Clouds.CirrusAltitudeMeters << "\n"
       << "cirrus_coverage = " << d.Clouds.CirrusCoverage << "\n"
       << "cirrus_opacity = " << d.Clouds.CirrusOpacity << "\n"
       << "cirrus_scale = " << d.Clouds.CirrusScale << "\n\n"
       << "[lightning]\n"
       << "min_precipitation_to_strike = " << d.Lightning.MinPrecipitationToStrike << "\n"
       << "cooldown_min_sec = " << d.Lightning.CooldownMinSec << "\n"
       << "cooldown_max_sec = " << d.Lightning.CooldownMaxSec << "\n"
       << "bolt_core_width_meters = " << d.Lightning.BoltCoreWidthMeters << "\n"
       << "bolt_glow_radius_meters = " << d.Lightning.BoltGlowRadiusMeters << "\n"
       << "cloud_sheet_glow_radius_meters = " << d.Lightning.CloudSheetGlowRadiusMeters << "\n"
       << "cloud_base_strike_chance = " << d.Lightning.CloudBaseStrikeChance << "\n"
       << "brightness = " << d.Lightning.Brightness << "\n\n"
       << "[god_rays]\n"
       << "enabled = " << (d.GodRays.Enabled ? "true" : "false") << "\n"
       << "intensity = " << d.GodRays.Intensity << "\n"
       << "decay = " << d.GodRays.Decay << "\n"
       << "density = " << d.GodRays.Density << "\n"
       << "weight = " << d.GodRays.Weight << "\n"
       << "samples = " << d.GodRays.Samples << "\n";
    return ss.str();
}

} // namespace HuntEngine
