#pragma once

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

namespace HuntEngine {

struct AtmosphereSettings {
    float PlanetRadiusKm = 6360.0f;                                      // Physical Earth radius (km)
    float AtmosphereHeightKm = 100.0f;                                   // Top of atmosphere (km)
    glm::vec3 RayleighScattering = { 5.802e-3f, 13.558e-3f, 33.1e-3f };  // Rayleigh scattering coeffs (1/km)
    float RayleighScaleHeightKm = 8.0f;                                  // Rayleigh density scale height (km)
    float MieScattering = 6.5e-3f;                                     // Mie scattering coeff (1/km)
    float MieExtinction = 7.2e-3f;                                     // Mie extinction coeff (1/km)
    float MieScaleHeightKm = 1.2f;                                       // Mie density scale height (km)
    float MieAnisotropy = 0.76f;                                         // Henyey-Greenstein forward scatter g
    glm::vec3 GroundAlbedo = { 0.15f, 0.18f, 0.15f };                    // Ground diffuse reflectance
    float SunIntensity = 20.0f;                                          // Solar illuminance multiplier
    float MoonIntensity = 0.35f;                                         // Lunar illuminance multiplier
};

struct CelestialSettings {
    float SunAngularDiameterDeg = 0.533f;  // Physical solar disc angular diameter (deg)
    float MoonAngularDiameterDeg = 1.45f;  // Apparent lunar disc angular diameter (deg, ~2.8x Moon Illusion scale)
    float MoonPhase = 0.85f;               // 0.0 = new, 0.5 = quarter, 0.85 = waxing gibbous, 1.0 = full
    bool  LockMoonOppositeSun = false;     // If true, moon stays opposite sun direction
    float StarDensity = 0.65f;             // Starfield density [0, 1]
    float StarBrightness = 1.5f;           // Starfield brightness multiplier
    float StarTwinkleSpeed = 1.5f;         // Twinkle angular frequency (rad/s, independent of cloud wind)
    float StarTwinkleAmount = 0.35f;       // Twinkle modulation depth [0, 1]
};

struct CloudSettings {
    float MinHeightMeters = 1500.0f;                         // Cloud layer bottom altitude (m)
    float MaxHeightMeters = 4500.0f;                         // Cloud layer top altitude (m)
    float CloudShellRadiusKm = 500.0f;                       // Decoupled from AtmosphereSettings::PlanetRadiusKm (6360 km) so cloud horizon fits inside raymarch budget
    float Coverage = 0.50f;                                  // Cloud coverage [0, 1]
    float CloudType = 0.50f;                                 // 0 = stratus, 0.5 = cumulus, 1 = cumulonimbus
    glm::vec3 WindDirection = glm::vec3(1.0f, 0.0f, 0.5f);   // Horizontal wind vector
    float WindSpeedMetersPerSec = 12.0f;                     // Realistic wind speed (m/s)
    float VerticalShear = 0.25f;                             // Altitude-dependent wind shear
    float BaseNoiseScale = 0.00012f;                         // Macro Worley-Perlin noise frequency (1/m)
    float DetailNoiseScale = 0.00085f;                       // High-frequency erosion noise scale (1/m)
    float DetailErosionStrength = 0.35f;                     // Edge erosion strength [0, 1]
    float WeatherMapScale = 0.00002f;                        // ~50 km macro weather cell scale (1/m)
    int   BaseSteps = 32;                                    // Baseline raymarching steps
    int   MaxSteps = 64;                                     // Upper limit on raymarching steps
    int   ShadowSteps = 6;                                   // Secondary light-march steps
    float Extinction = 0.04f;                                // Optical extinction coefficient
    float SilverLiningIntensity = 1.2f;                      // Forward-scattering silver lining multiplier
    float ResolutionScale = 0.5f;                            // Cloud render target scale [0.1, 1.0]
    bool  CirrusEnabled = true;                              // Toggle 2D high-altitude cirrus streak layer
    float CirrusAltitudeMeters = 9000.0f;                    // Cirrus layer altitude above cloud shell (m)
    float CirrusCoverage = 0.35f;                            // Cirrus coverage [0, 1]
    float CirrusOpacity = 0.40f;                             // Cirrus opacity [0, 1]
    float CirrusScale = 0.000045f;                           // Cirrus 2D FBM frequency (1/m)
};

struct GodRaysSettings {
    bool  Enabled = true;                                    // Toggle crepuscular god rays post-process
    float Intensity = 0.45f;                                 // Additive god ray intensity multiplier
    float Decay = 0.96f;                                     // Per-step illumination decay [0, 1]
    float Density = 0.85f;                                   // Radial march density [0, 2]
    float Weight = 0.25f;                                    // Per-sample contribution weight
    int   Samples = 16;                                      // Radial march sample count [1, 32]
};

struct LightningSettings {
    float MinPrecipitationToStrike = 0.5f;        // Precipitation threshold [0, 1] to trigger storms
    float CooldownMinSec = 2.0f;                  // Minimum seconds between lightning strikes
    float CooldownMaxSec = 8.0f;                  // Maximum seconds between lightning strikes
    float BoltCoreWidthMeters = 1.8f;             // Core ribbon width (m)
    float BoltGlowRadiusMeters = 45.0f;           // Atmospheric halo radius around bolt (m)
    float CloudSheetGlowRadiusMeters = 1800.0f;   // In-cloud sheet illumination radius (m)
    float CloudBaseStrikeChance = 0.65f;          // Probability of cloud-to-ground vs intra-cloud
    float Brightness = 25.0f;                     // Peak emissive intensity
};

struct SkySettings {
    AtmosphereSettings Atmosphere;
    CelestialSettings Celestials;
    CloudSettings Clouds;
    LightningSettings Lightning;
    GodRaysSettings GodRays;
};

// Smoothly interpolates weather, cloud, lightning, and atmosphere state between a and b.
inline SkySettings LerpWeather(const SkySettings& a, const SkySettings& b, float t)
{
    t = std::clamp(t, 0.0f, 1.0f);

    auto lerpf = [t](float x, float y) -> float {
        return x + (y - x) * t;
    };
    auto lerpv3 = [t](const glm::vec3& x, const glm::vec3& y) -> glm::vec3 {
        return glm::mix(x, y, t);
    };
    auto lerpi = [t](int x, int y) -> int {
        return static_cast<int>(std::round(static_cast<float>(x) + static_cast<float>(y - x) * t));
    };

    SkySettings out;

    // Atmosphere
    out.Atmosphere.PlanetRadiusKm        = lerpf(a.Atmosphere.PlanetRadiusKm,        b.Atmosphere.PlanetRadiusKm);
    out.Atmosphere.AtmosphereHeightKm    = lerpf(a.Atmosphere.AtmosphereHeightKm,    b.Atmosphere.AtmosphereHeightKm);
    out.Atmosphere.RayleighScattering    = lerpv3(a.Atmosphere.RayleighScattering,   b.Atmosphere.RayleighScattering);
    out.Atmosphere.RayleighScaleHeightKm = lerpf(a.Atmosphere.RayleighScaleHeightKm, b.Atmosphere.RayleighScaleHeightKm);
    out.Atmosphere.MieScattering         = lerpf(a.Atmosphere.MieScattering,         b.Atmosphere.MieScattering);
    out.Atmosphere.MieExtinction         = lerpf(a.Atmosphere.MieExtinction,         b.Atmosphere.MieExtinction);
    out.Atmosphere.MieScaleHeightKm      = lerpf(a.Atmosphere.MieScaleHeightKm,      b.Atmosphere.MieScaleHeightKm);
    out.Atmosphere.MieAnisotropy         = lerpf(a.Atmosphere.MieAnisotropy,         b.Atmosphere.MieAnisotropy);
    out.Atmosphere.GroundAlbedo          = lerpv3(a.Atmosphere.GroundAlbedo,         b.Atmosphere.GroundAlbedo);
    out.Atmosphere.SunIntensity          = lerpf(a.Atmosphere.SunIntensity,          b.Atmosphere.SunIntensity);
    out.Atmosphere.MoonIntensity         = lerpf(a.Atmosphere.MoonIntensity,         b.Atmosphere.MoonIntensity);

    // Celestials
    out.Celestials.SunAngularDiameterDeg  = lerpf(a.Celestials.SunAngularDiameterDeg,  b.Celestials.SunAngularDiameterDeg);
    out.Celestials.MoonAngularDiameterDeg = lerpf(a.Celestials.MoonAngularDiameterDeg, b.Celestials.MoonAngularDiameterDeg);
    out.Celestials.MoonPhase              = lerpf(a.Celestials.MoonPhase,              b.Celestials.MoonPhase);
    out.Celestials.LockMoonOppositeSun    = (t < 0.5f) ? a.Celestials.LockMoonOppositeSun : b.Celestials.LockMoonOppositeSun;
    out.Celestials.StarDensity            = lerpf(a.Celestials.StarDensity,            b.Celestials.StarDensity);
    out.Celestials.StarBrightness         = lerpf(a.Celestials.StarBrightness,         b.Celestials.StarBrightness);
    out.Celestials.StarTwinkleSpeed       = lerpf(a.Celestials.StarTwinkleSpeed,       b.Celestials.StarTwinkleSpeed);
    out.Celestials.StarTwinkleAmount      = lerpf(a.Celestials.StarTwinkleAmount,      b.Celestials.StarTwinkleAmount);

    // Clouds
    out.Clouds.MinHeightMeters        = lerpf(a.Clouds.MinHeightMeters,        b.Clouds.MinHeightMeters);
    out.Clouds.MaxHeightMeters        = lerpf(a.Clouds.MaxHeightMeters,        b.Clouds.MaxHeightMeters);
    out.Clouds.CloudShellRadiusKm     = lerpf(a.Clouds.CloudShellRadiusKm,     b.Clouds.CloudShellRadiusKm);
    out.Clouds.Coverage               = lerpf(a.Clouds.Coverage,               b.Clouds.Coverage);
    out.Clouds.CloudType              = lerpf(a.Clouds.CloudType,              b.Clouds.CloudType);
    glm::vec3 blendedWind             = lerpv3(a.Clouds.WindDirection,         b.Clouds.WindDirection);
    out.Clouds.WindDirection          = (glm::length(blendedWind) > 1e-5f) ? glm::normalize(blendedWind) : glm::vec3(1.0f, 0.0f, 0.0f);
    out.Clouds.WindSpeedMetersPerSec  = lerpf(a.Clouds.WindSpeedMetersPerSec,  b.Clouds.WindSpeedMetersPerSec);
    out.Clouds.VerticalShear          = lerpf(a.Clouds.VerticalShear,          b.Clouds.VerticalShear);
    out.Clouds.BaseNoiseScale         = lerpf(a.Clouds.BaseNoiseScale,         b.Clouds.BaseNoiseScale);
    out.Clouds.DetailNoiseScale       = lerpf(a.Clouds.DetailNoiseScale,       b.Clouds.DetailNoiseScale);
    out.Clouds.DetailErosionStrength  = lerpf(a.Clouds.DetailErosionStrength,  b.Clouds.DetailErosionStrength);
    out.Clouds.WeatherMapScale        = lerpf(a.Clouds.WeatherMapScale,        b.Clouds.WeatherMapScale);
    out.Clouds.BaseSteps              = lerpi(a.Clouds.BaseSteps,              b.Clouds.BaseSteps);
    out.Clouds.MaxSteps               = lerpi(a.Clouds.MaxSteps,               b.Clouds.MaxSteps);
    out.Clouds.ShadowSteps            = lerpi(a.Clouds.ShadowSteps,            b.Clouds.ShadowSteps);
    out.Clouds.Extinction             = lerpf(a.Clouds.Extinction,             b.Clouds.Extinction);
    out.Clouds.SilverLiningIntensity  = lerpf(a.Clouds.SilverLiningIntensity,  b.Clouds.SilverLiningIntensity);
    out.Clouds.ResolutionScale        = lerpf(a.Clouds.ResolutionScale,        b.Clouds.ResolutionScale);
    out.Clouds.CirrusEnabled          = (t < 0.5f) ? a.Clouds.CirrusEnabled : b.Clouds.CirrusEnabled;
    out.Clouds.CirrusAltitudeMeters   = lerpf(a.Clouds.CirrusAltitudeMeters,   b.Clouds.CirrusAltitudeMeters);
    out.Clouds.CirrusCoverage         = lerpf(a.Clouds.CirrusCoverage,         b.Clouds.CirrusCoverage);
    out.Clouds.CirrusOpacity          = lerpf(a.Clouds.CirrusOpacity,          b.Clouds.CirrusOpacity);
    out.Clouds.CirrusScale            = lerpf(a.Clouds.CirrusScale,            b.Clouds.CirrusScale);

    // Lightning
    out.Lightning.MinPrecipitationToStrike    = lerpf(a.Lightning.MinPrecipitationToStrike,    b.Lightning.MinPrecipitationToStrike);
    out.Lightning.CooldownMinSec              = lerpf(a.Lightning.CooldownMinSec,              b.Lightning.CooldownMinSec);
    out.Lightning.CooldownMaxSec              = lerpf(a.Lightning.CooldownMaxSec,              b.Lightning.CooldownMaxSec);
    out.Lightning.BoltCoreWidthMeters         = lerpf(a.Lightning.BoltCoreWidthMeters,         b.Lightning.BoltCoreWidthMeters);
    out.Lightning.BoltGlowRadiusMeters        = lerpf(a.Lightning.BoltGlowRadiusMeters,        b.Lightning.BoltGlowRadiusMeters);
    out.Lightning.CloudSheetGlowRadiusMeters  = lerpf(a.Lightning.CloudSheetGlowRadiusMeters,  b.Lightning.CloudSheetGlowRadiusMeters);
    out.Lightning.CloudBaseStrikeChance       = lerpf(a.Lightning.CloudBaseStrikeChance,       b.Lightning.CloudBaseStrikeChance);
    out.Lightning.Brightness                  = lerpf(a.Lightning.Brightness,                  b.Lightning.Brightness);

    // God Rays
    out.GodRays.Enabled   = (t < 0.5f) ? a.GodRays.Enabled : b.GodRays.Enabled;
    out.GodRays.Intensity = lerpf(a.GodRays.Intensity, b.GodRays.Intensity);
    out.GodRays.Decay     = lerpf(a.GodRays.Decay,     b.GodRays.Decay);
    out.GodRays.Density   = lerpf(a.GodRays.Density,   b.GodRays.Density);
    out.GodRays.Weight    = lerpf(a.GodRays.Weight,    b.GodRays.Weight);
    out.GodRays.Samples   = lerpi(a.GodRays.Samples,   b.GodRays.Samples);

    return out;
}

} // namespace HuntEngine
