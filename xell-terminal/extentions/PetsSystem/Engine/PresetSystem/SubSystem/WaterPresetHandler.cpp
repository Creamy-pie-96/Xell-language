// WaterPresetHandler.cpp
#include "WaterPresetHandler.hpp"
#include "Object/WaterComponents.hpp"
#include "Environment/WaterSystem.hpp"
#include <iostream>
#include <algorithm>
#include <cmath>

namespace HuntEngine {

// ─────────────────────────────────────────────────────────────────────────────
//  Internal helpers
// ─────────────────────────────────────────────────────────────────────────────

static constexpr float kEps = 1e-6f;

float WaterPresetHandler::ValidatedFloat(const std::string& ctx,
                                         float value,
                                         float lo, float hi) {
    if (value < lo || value > hi) {
        std::cerr << "[WaterPreset] " << ctx << " = " << value
                  << " clamped to [" << lo << ", " << hi << "]\n";
    }
    return std::clamp(value, lo, hi);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Entity mapping
// ─────────────────────────────────────────────────────────────────────────────

void WaterPresetHandler::AssignPresetToEntity(const std::string& presetPath,
                                              entt::entity entity) {
    auto& vec = m_PresetMap[presetPath];
    // Avoid duplicates
    if (std::find(vec.begin(), vec.end(), entity) == vec.end()) {
        vec.push_back(entity);
    }
    // Auto-generate file with default template if missing
    PresetManager::EnsureFileExists(presetPath, "water");

    // Begin watching (idempotent if already registered)
    PresetManager::EnsureWatched(presetPath);
}

void WaterPresetHandler::UnassignEntity(const std::string& presetPath,
                                        entt::entity entity) {
    auto it = m_PresetMap.find(presetPath);
    if (it == m_PresetMap.end()) return;

    auto& vec = it->second;
    vec.erase(std::remove(vec.begin(), vec.end(), entity), vec.end());

    if (vec.empty()) {
        m_PresetMap.erase(it);
        PresetManager::StopWatching(presetPath);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  ValidatePreset  (Phase 1 — read-only; must not modify any engine state)
// ─────────────────────────────────────────────────────────────────────────────

bool WaterPresetHandler::ValidatePreset(const std::string& filepath,
                                        const PresetData& data) const {
    bool ok = true;

    // ── [preset] header ───────────────────────────────────────────────────────
    if (data.GetType() != "water") {
        std::cerr << "[WaterPreset] [" << filepath << "] Wrong type: \""
                  << data.GetType() << "\"\n";
        return false;  // Hard fail; wrong handler entirely.
    }
    if (data.GetVersion() > 2) {
        std::cerr << "[WaterPreset] [" << filepath << "] Version "
                  << data.GetVersion() << " > 2 — please update the engine.\n";
        ok = false;
    }

    // ── Entity binding check ─────────────────────────────────────────────────
    auto mapIt = m_PresetMap.find(filepath);
    if (mapIt == m_PresetMap.end() || mapIt->second.empty()) {
        // This is a warning, not an error — AssignPresetToEntity might be called
        // after LoadAndWatchPreset.  We still validate the data.
        std::cerr << "[WaterPreset] Warning: no entities assigned to \""
                  << filepath << "\" yet.\n";
    }

    const WaterBodyComponent defBody;
    const WaterSurfaceComponent defSurface;
    const WaveProfileComponent defWave;
    const GerstnerWave defGerstner;
    const WaterSystem::WaterFFTSettings defFFT;

    // ── [appearance] ──────────────────────────────────────────────────────────
    if (data.HasSection("appearance")) {
        float transparency = data.GetFloat("appearance", "transparency", defBody.Transparency);
        if (transparency < 0.0f || transparency > 1.0f) {
            std::cerr << "[WaterPreset] appearance.transparency " << transparency
                      << " out of [0, 1]\n";
            ok = false;
        }

        float depthExtinction = data.GetFloat("appearance", "depth_extinction", defSurface.DepthExtinctionCoeff);
        if (depthExtinction < 0.0f) {
            std::cerr << "[WaterPreset] appearance.depth_extinction must be >= 0\n";
            ok = false;
        }

        float waveDepthFalloff = data.GetFloat("appearance", "wave_depth_falloff", defBody.WaveDepthFalloff);
        if (waveDepthFalloff <= 0.0f) {
            std::cerr << "[WaterPreset] appearance.wave_depth_falloff must be > 0\n";
            ok = false;
        }

        if (data.HasKey("appearance", "underwater_visibility")) {
            float underVis = data.GetFloat("appearance", "underwater_visibility", 0.25f);
            if (underVis < 0.001f || underVis > 10.0f) {
                std::cerr << "[WaterPreset] appearance.underwater_visibility " << underVis
                          << " out of [0.001, 10]\n";
                ok = false;
            }
        }

        if (data.HasKey("appearance", "refraction_strength")) {
            float refStr = data.GetFloat("appearance", "refraction_strength", defSurface.RefractionStrength);
            if (refStr < 0.0f || refStr > 5.0f) {
                std::cerr << "[WaterPreset] appearance.refraction_strength " << refStr
                          << " out of [0, 5]\n";
                ok = false;
            }
        }

        if (data.HasKey("appearance", "sun_irradiance_scale")) {
            float sunIrr = data.GetFloat("appearance", "sun_irradiance_scale", defSurface.SunIrradianceScale);
            if (sunIrr < 0.0f || sunIrr > 100.0f) {
                std::cerr << "[WaterPreset] appearance.sun_irradiance_scale " << sunIrr
                          << " out of [0, 100]\n";
                ok = false;
            }
        }

        if (data.HasKey("appearance", "distance_fog_density")) {
            float fogD = data.GetFloat("appearance", "distance_fog_density", defSurface.DistanceFogDensity);
            if (fogD < 0.0f || fogD > 1.0f) {
                std::cerr << "[WaterPreset] appearance.distance_fog_density " << fogD
                          << " out of [0, 1]\n";
                ok = false;
            }
        }
    }

    // ── [underwater] ──────────────────────────────────────────────────────────
    if (data.HasSection("underwater")) {
        if (data.HasKey("underwater", "fog_density")) {
            float uf = data.GetFloat("underwater", "fog_density", defSurface.UnderwaterFogDensity);
            if (uf < 0.0f || uf > 5.0f) {
                std::cerr << "[WaterPreset] underwater.fog_density " << uf << " out of [0, 5]\n";
                ok = false;
            }
        }
        if (data.HasKey("underwater", "horizon_fade_start")) {
            float hs = data.GetFloat("underwater", "horizon_fade_start", 26.0f);
            if (hs < 0.0f) {
                std::cerr << "[WaterPreset] underwater.horizon_fade_start must be >= 0\n";
                ok = false;
            }
        }
        if (data.HasKey("underwater", "horizon_fade_end")) {
            float he = data.GetFloat("underwater", "horizon_fade_end", 45.0f);
            if (he < 0.0f) {
                std::cerr << "[WaterPreset] underwater.horizon_fade_end must be >= 0\n";
                ok = false;
            }
        }
    }

    // ── [foam] ────────────────────────────────────────────────────────────────
    if (data.HasSection("foam")) {
        float intensity = data.GetFloat("foam", "crest_intensity", defSurface.CrestFoamIntensity);
        if (intensity < 0.0f || intensity > 10.0f) {
            std::cerr << "[WaterPreset] foam.crest_intensity " << intensity
                      << " out of [0, 10]\n";
            ok = false;
        }

        float threshold = data.GetFloat("foam", "crest_threshold", defSurface.CrestFoamThreshold);
        if (threshold < 0.0f || threshold > 1.0f) {
            std::cerr << "[WaterPreset] foam.crest_threshold " << threshold
                      << " out of [0, 1]\n";
            ok = false;
        }

        float shoreFoam = data.GetFloat("foam", "shore_intensity", defSurface.ShoreFoamIntensity);
        if (shoreFoam < 0.0f) {
            std::cerr << "[WaterPreset] foam.shore_intensity must be >= 0\n";
            ok = false;
        }

        float decayRate = data.GetFloat("foam", "decay_rate", WaterBodyComponent::kDefaultFoamDecayRate);
        if (decayRate <= 0.0f || decayRate > 1.0f) {
            std::cerr << "[WaterPreset] foam.decay_rate " << decayRate
                      << " must be in (0, 1]\n";
            ok = false;
        }
    }

    // ── [normals] ─────────────────────────────────────────────────────────────
    if (data.HasSection("normals")) {
        float strength = data.GetFloat("normals", "strength", defSurface.NormalStrength);
        if (strength < 0.0f || strength > 5.0f) {
            std::cerr << "[WaterPreset] normals.strength " << strength
                      << " out of [0, 5]\n";
            ok = false;
        }
        if (data.HasKey("normals", "roughness")) {
            float rough = data.GetFloat("normals", "roughness", defSurface.SurfaceRoughness);
            if (rough < 0.001f || rough > 1.0f) {
                std::cerr << "[WaterPreset] normals.roughness " << rough
                          << " out of [0.001, 1]\n";
                ok = false;
            }
        }
        if (data.HasKey("normals", "normal_fade_dist")) {
            float fadeDist = data.GetFloat("normals", "normal_fade_dist", defSurface.NormalFadeDist);
            if (fadeDist < 1.0f) {
                std::cerr << "[WaterPreset] normals.normal_fade_dist " << fadeDist
                          << " must be >= 1.0\n";
                ok = false;
            }
        }
        if (data.HasKey("normals", "far_roughness")) {
            float farRough = data.GetFloat("normals", "far_roughness", defSurface.FarRoughness);
            if (farRough < 0.001f || farRough > 1.0f) {
                std::cerr << "[WaterPreset] normals.far_roughness " << farRough
                          << " out of [0.001, 1]\n";
                ok = false;
            }
        }
    }

    // ── [caustics] ────────────────────────────────────────────────────────────
    if (data.HasSection("caustics")) {
        float causticInt = data.GetFloat("caustics", "intensity", defSurface.CausticIntensity);
        if (causticInt < 0.0f || causticInt > 10.0f) {
            std::cerr << "[WaterPreset] caustics.intensity " << causticInt
                      << " out of [0, 10]\n";
            ok = false;
        }
    }

    // ── [waves] ───────────────────────────────────────────────────────────────
    if (data.HasSection("waves")) {
        int gerstnerCount = data.GetInt("waves", "gerstner_count", defWave.ActiveGerstnerCount);
        if (gerstnerCount < 0 || gerstnerCount > 8) {
            std::cerr << "[WaterPreset] waves.gerstner_count " << gerstnerCount
                      << " out of [0, 8]\n";
            ok = false;
        }

        // Validate each wave slot
        for (int i = 0; i < 8; ++i) {
            std::string pfx = "wave" + std::to_string(i) + "_";
            if (!data.HasKey("waves", pfx + "wavelength")) continue;

            float wl = data.GetFloat("waves", pfx + "wavelength", defGerstner.Wavelength);
            if (wl <= 0.0f) {
                std::cerr << "[WaterPreset] waves." << pfx << "wavelength must be > 0\n";
                ok = false;
            }

            float amp = data.GetFloat("waves", pfx + "amplitude", defGerstner.Amplitude);
            if (amp < 0.0f) {
                std::cerr << "[WaterPreset] waves." << pfx << "amplitude must be >= 0\n";
                ok = false;
            }

            float steep = data.GetFloat("waves", pfx + "steepness", defGerstner.Steepness);
            if (steep < 0.0f || steep > 1.0f) {
                std::cerr << "[WaterPreset] waves." << pfx << "steepness out of [0, 1]\n";
                ok = false;
            }
        }
    }

    // ── [river] ───────────────────────────────────────────────────────────────
    if (data.HasSection("river")) {
        if (data.HasKey("river", "bank_falloff")) {
            float bf = data.GetFloat("river", "bank_falloff", RiverSplineComponent{}.BankFalloff);
            if (bf < 0.0f || bf >= 0.5f) {
                std::cerr << "[WaterPreset] river.bank_falloff " << bf << " out of [0, 0.5)\n";
                ok = false;
            }
        }
    }

    // ── [waterfall] ───────────────────────────────────────────────────────────
    if (data.HasSection("waterfall")) {
        WaterfallComponent defWf;
        if (data.HasKey("waterfall", "foam_intensity")) {
            float fi = data.GetFloat("waterfall", "foam_intensity", defWf.FoamIntensity);
            if (fi < 0.0f || fi > 10.0f) {
                std::cerr << "[WaterPreset] waterfall.foam_intensity " << fi << " out of [0, 10]\n";
                ok = false;
            }
        }
        if (data.HasKey("waterfall", "turbulence")) {
            float tb = data.GetFloat("waterfall", "turbulence", defWf.Turbulence);
            if (tb < 0.0f || tb > 5.0f) {
                std::cerr << "[WaterPreset] waterfall.turbulence " << tb << " out of [0, 5]\n";
                ok = false;
            }
        }
        if (data.HasKey("waterfall", "base_mist_emitter_entity_id")) {
            int eid = data.GetInt("waterfall", "base_mist_emitter_entity_id", 0);
            if (eid < 0) {
                std::cerr << "[WaterPreset] waterfall.base_mist_emitter_entity_id must be >= 0\n";
                ok = false;
            }
        }
    }

    // ── [scalability] ─────────────────────────────────────────────────────────
    if (data.HasSection("scalability")) {
        std::string q = data.GetString("scalability", "quality", "high");
        if (q != "low" && q != "medium" && q != "high" && q != "ultra") {
            std::cerr << "[WaterPreset] scalability.quality \"" << q
                      << "\" is not one of: low, medium, high, ultra\n";
            ok = false;
        }
    }

    // ── [scalability.override] ────────────────────────────────────────────────
    // We validate ALL override fields even when use_override = false so that
    // toggling the flag never silently commits out-of-range values.
    if (data.HasSection("scalability.override")) {
        auto checkPositiveInt = [&](const std::string& key, int lo, int hi) {
            if (!data.HasKey("scalability.override", key)) return;
            int v = data.GetInt("scalability.override", key, lo);
            if (v < lo || v > hi) {
                std::cerr << "[WaterPreset] scalability.override." << key
                          << " = " << v << " out of [" << lo << ", " << hi << "]\n";
                ok = false;
            }
        };
        auto checkPositiveFloat = [&](const std::string& key, float lo, float hi) {
            if (!data.HasKey("scalability.override", key)) return;
            float v = data.GetFloat("scalability.override", key, lo);
            if (v < lo || v > hi) {
                std::cerr << "[WaterPreset] scalability.override." << key
                          << " = " << v << " out of [" << lo << ", " << hi << "]\n";
                ok = false;
            }
        };

        checkPositiveInt  ("max_quadtree_depth",        1,   10);
        checkPositiveFloat("tile_lod_bias",             0.1f, 4.0f);
        checkPositiveInt  ("fft_resolution",            16,  1024);
        checkPositiveInt  ("fft_cascade_count",         1,   3);
        checkPositiveInt  ("max_dirty_regions_per_frame", 1, 64);
        checkPositiveInt  ("water_field_resolution",    128, 8192);
        checkPositiveInt  ("ssr_max_steps",             0,   512);
        checkPositiveInt  ("volumetric_step_count",     0,   128);
        checkPositiveInt  ("volumetric_quality",        0,   2);
        checkPositiveFloat("underwater_visibility",     0.001f, 10.0f);
        checkPositiveInt  ("foam_buffer_resolution",    64,  4096);
        checkPositiveFloat("foam_area_size",            10.0f, 2000.0f);
        checkPositiveFloat("water_field_extent",        10.0f, 2000.0f);
    }

    // ── [fft] ─────────────────────────────────────────────────────────────────
    if (data.HasSection("fft")) {
        auto checkRange = [&](const std::string& key, float val, float lo, float hi) {
            if (val < lo || val > hi) {
                std::cerr << "[WaterPreset] fft." << key << " = " << val
                          << " out of [" << lo << ", " << hi << "]\n";
                ok = false;
            }
        };

        if (data.HasKey("fft", "wind_speed")) {
            glm::vec3 ws = data.GetVec3("fft", "wind_speed", glm::vec3(15.0f, 7.0f, 3.0f));
            for (int i = 0; i < 3; ++i) {
                if (ws[i] <= 0.0f || ws[i] > 100.0f) {
                    std::cerr << "[WaterPreset] fft.wind_speed[" << i << "] = " << ws[i]
                              << " out of (0, 100]\n";
                    ok = false;
                }
            }
        }
        for (int i = 0; i < 3; ++i) {
            std::string key = "wind_speed_" + std::to_string(i);
            if (data.HasKey("fft", key)) {
                float v = data.GetFloat("fft", key, 15.0f);
                if (v <= 0.0f || v > 100.0f) {
                    std::cerr << "[WaterPreset] fft." << key << " = " << v << " out of (0, 100]\n";
                    ok = false;
                }
            }
        }

        if (data.HasKey("fft", "amp_multiplier")) {
            glm::vec3 amp = data.GetVec3("fft", "amp_multiplier", glm::vec3(1.0f));
            for (int i = 0; i < 3; ++i) {
                checkRange("amp_multiplier[" + std::to_string(i) + "]", amp[i], 0.0f, 10.0f);
            }
        }
        for (int i = 0; i < 3; ++i) {
            std::string key = "amp_multiplier_" + std::to_string(i);
            if (data.HasKey("fft", key)) {
                checkRange(key, data.GetFloat("fft", key, 1.0f), 0.0f, 10.0f);
            }
        }

        if (data.HasKey("fft", "global_amplitude")) {
            checkRange("global_amplitude", data.GetFloat("fft", "global_amplitude", 1.0f), 0.0f, 10.0f);
        }

        if (data.HasKey("fft", "choppiness")) {
            checkRange("choppiness", data.GetFloat("fft", "choppiness", 1.0f), 0.0f, 3.0f);
        }

        if (data.HasKey("fft", "loop_duration")) {
            checkRange("loop_duration", data.GetFloat("fft", "loop_duration", 200.0f), 1.0f, 3600.0f);
        }

        if (data.HasKey("fft", "cascade_lengths")) {
            glm::vec3 cl = data.GetVec3("fft", "cascade_lengths", defFFT.CascadeLengths);
            for (int i = 0; i < 3; ++i) {
                checkRange("cascade_lengths[" + std::to_string(i) + "]", cl[i], 0.5f, 10000.0f);
            }
        }
        for (int i = 0; i < 3; ++i) {
            std::string key = "cascade_length_" + std::to_string(i);
            if (data.HasKey("fft", key)) {
                checkRange(key, data.GetFloat("fft", key, defFFT.CascadeLengths[i]), 0.5f, 10000.0f);
            }
        }

        if (data.HasKey("fft", "cascade_amplitude_scales")) {
            glm::vec3 cas = data.GetVec3("fft", "cascade_amplitude_scales", defFFT.CascadeAmplitudeScales);
            for (int i = 0; i < 3; ++i) {
                checkRange("cascade_amplitude_scales[" + std::to_string(i) + "]", cas[i], 0.0f, 1000000.0f);
            }
        }
        for (int i = 0; i < 3; ++i) {
            std::string key = "cascade_amplitude_scale_" + std::to_string(i);
            if (data.HasKey("fft", key)) {
                checkRange(key, data.GetFloat("fft", key, defFFT.CascadeAmplitudeScales[i]), 0.0f, 1000000.0f);
            }
        }
    }

    return ok;
}

// ─────────────────────────────────────────────────────────────────────────────
//  ApplyPreset  (Phase 2 — guaranteed to run only when Validate returned true)
// ─────────────────────────────────────────────────────────────────────────────

void WaterPresetHandler::ApplyPreset(const std::string& filepath,
                                     const PresetData& data) {
    auto mapIt = m_PresetMap.find(filepath);
    if (mapIt == m_PresetMap.end() || mapIt->second.empty()) {
        // No entities yet — nothing to update right now.  The data is valid, so
        // when the entity is created and AssignPresetToEntity is called it will
        // trigger a fresh load.
        return;
    }

    if (!m_Scene) {
        std::cerr << "[WaterPreset] ApplyPreset skipped: m_Scene is null.\n";
        return;
    }

    auto& registry = m_Scene->GetRegistry();

    const WaterBodyComponent defBody;
    const WaterSurfaceComponent defSurface;
    const WaveProfileComponent defWave;
    const GerstnerWave defGerstner;

    // ════════════════════════════════════════════════════════════════════════
    //  Parse ALL data fields once before touching any entity.
    //  All values are already validated; clamping here is a safety belt only.
    // ════════════════════════════════════════════════════════════════════════

    // ── [appearance] ──────────────────────────────────────────────────────────
    float transparency   = ValidatedFloat("appearance.transparency",
                               data.GetFloat("appearance", "transparency",    defBody.Transparency),  0.0f, 1.0f);
    float depthExt       = ValidatedFloat("appearance.depth_extinction",
                               data.GetFloat("appearance", "depth_extinction", defSurface.DepthExtinctionCoeff), 0.0f, 100.0f);
    float waveDepthFall  = ValidatedFloat("appearance.wave_depth_falloff",
                               data.GetFloat("appearance", "wave_depth_falloff", defBody.WaveDepthFalloff), kEps, 10000.0f);
    float uniformDepth   = data.GetFloat("appearance", "uniform_depth", defBody.UniformDepth);
    float surfaceZ       = data.GetFloat("appearance", "surface_z",     defBody.SurfaceZ);
    int   bodyPriority   = data.GetInt("appearance",   "priority",      defBody.Priority);

    glm::vec4 TransmittanceColor = data.GetVec4("appearance", "transmittance_color", defSurface.TransmittanceColor);
    glm::vec4 scatterColor       = data.GetVec4("appearance", "scatter_color",       defSurface.ScatterColor);

    float refractionStrength = ValidatedFloat("appearance.refraction_strength",
                                   data.GetFloat("appearance", "refraction_strength", defSurface.RefractionStrength), 0.0f, 5.0f);
    float sunIrradianceScale = ValidatedFloat("appearance.sun_irradiance_scale",
                                   data.GetFloat("appearance", "sun_irradiance_scale", defSurface.SunIrradianceScale), 0.0f, 100.0f);
    float distanceFogDensity = ValidatedFloat("appearance.distance_fog_density",
                                   data.GetFloat("appearance", "distance_fog_density", defSurface.DistanceFogDensity), 0.0f, 1.0f);

    bool hasAppearanceVis = data.HasKey("appearance", "underwater_visibility");
    float appearanceVis = 0.25f;
    if (hasAppearanceVis) {
        appearanceVis = ValidatedFloat("appearance.underwater_visibility",
                                       data.GetFloat("appearance", "underwater_visibility", 0.25f),
                                       0.001f, 10.0f);
    }

    // ── [underwater] ──────────────────────────────────────────────────────────
    float underwaterFogDensity = ValidatedFloat("underwater.fog_density",
                                     data.GetFloat("underwater", "fog_density", defSurface.UnderwaterFogDensity), 0.0f, 5.0f);
    glm::vec3 underwaterTint           = data.GetVec3("underwater", "tint",             defSurface.UnderwaterTint);
    glm::vec3 underwaterScatterColor   = data.GetVec3("underwater", "scattering_color", defSurface.UnderwaterScatteringColor);
    glm::vec3 underwaterExtinctionCol  = data.GetVec3("underwater", "extinction_color", defSurface.UnderwaterExtinctionColor);

    // ── [foam] ────────────────────────────────────────────────────────────────
    float crestFoamThresh    = ValidatedFloat("foam.crest_threshold",
                                   data.GetFloat("foam", "crest_threshold",  defSurface.CrestFoamThreshold), 0.0f, 1.0f);
    float crestFoamIntensity = ValidatedFloat("foam.crest_intensity",
                                   data.GetFloat("foam", "crest_intensity",  defSurface.CrestFoamIntensity),  0.0f, 10.0f);
    float crestFoamFalloff   = ValidatedFloat("foam.crest_falloff",
                                   data.GetFloat("foam", "crest_falloff",    defSurface.CrestFoamFalloff), 0.0f, 1.0f);
    float shoreIntensity     = ValidatedFloat("foam.shore_intensity",
                                   data.GetFloat("foam", "shore_intensity",  defSurface.ShoreFoamIntensity),  0.0f, 10.0f);
    float shoreDist          = data.GetFloat("foam", "shore_distance",  defSurface.ShoreFoamDistance);
    float shoreTiling        = data.GetFloat("foam", "shore_tiling",    defSurface.ShoreFoamTiling);
    float injectionRate      = data.GetFloat("foam", "injection_rate",  defSurface.ShoreFoamInjectionRate);
    float viewDistFade       = data.GetFloat("foam", "view_dist_fade",  defSurface.FoamViewDistanceFade);
    float decayRate          = ValidatedFloat("foam.decay_rate",
                                   data.GetFloat("foam", "decay_rate",  WaterBodyComponent::kDefaultFoamDecayRate), kEps, 1.0f);
    glm::vec2 shoreDrift     = data.GetVec2("foam", "shore_drift",      defSurface.ShoreFoamDrift);

    // ── [normals] ─────────────────────────────────────────────────────────────
    float normalTilingA  = data.GetFloat("normals", "tiling_a",  defSurface.NormalTilingA);
    float normalTilingB  = data.GetFloat("normals", "tiling_b",  defSurface.NormalTilingB);
    float normalStrength = ValidatedFloat("normals.strength",
                               data.GetFloat("normals", "strength", defSurface.NormalStrength), 0.0f, 5.0f);
    float surfaceRoughness = ValidatedFloat("normals.roughness",
                                 data.GetFloat("normals", "roughness", defSurface.SurfaceRoughness), 0.001f, 1.0f);
    float normalFadeDist   = ValidatedFloat("normals.normal_fade_dist",
                                 data.GetFloat("normals", "normal_fade_dist", defSurface.NormalFadeDist), 1.0f, 100000.0f);
    float farRoughness     = ValidatedFloat("normals.far_roughness",
                                 data.GetFloat("normals", "far_roughness", defSurface.FarRoughness), 0.001f, 1.0f);
    glm::vec2 driftA     = data.GetVec2("normals", "drift_a",    defSurface.NormalDriftA);
    glm::vec2 driftB     = data.GetVec2("normals", "drift_b",    defSurface.NormalDriftB);

    // ── [caustics] ────────────────────────────────────────────────────────────
    float causticIntensity = ValidatedFloat("caustics.intensity",
                                 data.GetFloat("caustics", "intensity",   defSurface.CausticIntensity),  0.0f, 10.0f);
    float causticTiling    = data.GetFloat("caustics", "tiling",      defSurface.CausticTiling);
    float causticDepthFade = data.GetFloat("caustics", "depth_fade",  defSurface.CausticDepthFade);
    glm::vec2 causticDrift = data.GetVec2("caustics", "drift",        defSurface.CausticDrift);

    // ── [waves] ───────────────────────────────────────────────────────────────
    int  gerstnerCount = data.GetInt("waves",  "gerstner_count", defWave.ActiveGerstnerCount);
    bool useFFT        = data.GetBool("waves", "use_fft",        defWave.UseGlobalFFT);
    glm::vec4 fftBlend = data.GetVec4("waves", "fft_blend",      defWave.FFTBlend);

    // Parse up to 8 Gerstner waves.  Slots that are absent keep their defaults.
    // Key convention: wave0_wavelength, wave0_amplitude, wave0_steepness, wave0_direction
    std::vector<GerstnerWave> parsedWaves;
    for (int i = 0; i < 8; ++i) {
        std::string pfx = "wave" + std::to_string(i) + "_";
        if (!data.HasKey("waves", pfx + "wavelength")) continue;

        GerstnerWave w;
        w.Wavelength  = data.GetFloat("waves", pfx + "wavelength",  defGerstner.Wavelength);
        w.Amplitude   = data.GetFloat("waves", pfx + "amplitude",   defGerstner.Amplitude);
        w.Steepness   = std::clamp(data.GetFloat("waves", pfx + "steepness", defGerstner.Steepness), 0.0f, 1.0f);
        glm::vec2 rawDir = data.GetVec2("waves", pfx + "direction", defGerstner.Direction);
        w.Direction   = (glm::dot(rawDir, rawDir) > 1e-6f) ? glm::normalize(rawDir) : defGerstner.Direction;
        parsedWaves.push_back(w);
    }

    // ════════════════════════════════════════════════════════════════════════
    //  Apply to every entity bound to this preset file.
    // ════════════════════════════════════════════════════════════════════════

    for (entt::entity entity : mapIt->second) {
        if (!registry.valid(entity)) continue;

        // ── WaterBodyComponent ────────────────────────────────────────────────
        if (auto* body = registry.try_get<WaterBodyComponent>(entity)) {
            body->Priority           = bodyPriority;
            body->Transparency       = transparency;
            body->WaveDepthFalloff   = waveDepthFall;
            body->UniformDepth       = uniformDepth;
            body->SurfaceZ           = surfaceZ;
            // LocalFoamDecayRate is per-body (used by local foam pass)
            body->LocalFoamDecayRate = decayRate;
        }

        // ── WaterSurfaceComponent ─────────────────────────────────────────────
        if (auto* surface = registry.try_get<WaterSurfaceComponent>(entity)) {
            // Optical
            surface->TransmittanceColor = TransmittanceColor;
            surface->ScatterColor       = scatterColor;

            // Depth extinction
            surface->DepthExtinctionCoeff = depthExt;

            // Surface shading & refraction
            surface->RefractionStrength = refractionStrength;
            surface->SurfaceRoughness   = surfaceRoughness;
            surface->NormalFadeDist     = normalFadeDist;
            surface->FarRoughness       = farRoughness;
            surface->SunIrradianceScale = sunIrradianceScale;
            surface->DistanceFogDensity = distanceFogDensity;

            // Underwater optics
            surface->UnderwaterFogDensity      = underwaterFogDensity;
            surface->UnderwaterTint            = underwaterTint;
            surface->UnderwaterScatteringColor = underwaterScatterColor;
            surface->UnderwaterExtinctionColor = underwaterExtinctionCol;

            // Normal maps
            surface->NormalTilingA   = normalTilingA;
            surface->NormalTilingB   = normalTilingB;
            surface->NormalStrength  = normalStrength;
            surface->NormalDriftA    = driftA;
            surface->NormalDriftB    = driftB;

            // Shore foam
            surface->ShoreFoamIntensity    = shoreIntensity;
            surface->ShoreFoamDistance     = shoreDist;
            surface->ShoreFoamTiling       = shoreTiling;
            surface->ShoreFoamDrift        = shoreDrift;
            surface->ShoreFoamInjectionRate = injectionRate;

            // Crest foam
            surface->CrestFoamThreshold   = crestFoamThresh;
            surface->CrestFoamIntensity   = crestFoamIntensity;
            surface->CrestFoamFalloff     = crestFoamFalloff;

            // View distance fade
            surface->FoamViewDistanceFade = viewDistFade;

            // Caustics
            surface->CausticIntensity  = causticIntensity;
            surface->CausticTiling     = causticTiling;
            surface->CausticDepthFade  = causticDepthFade;
            surface->CausticDrift      = causticDrift;
        }

        // ── WaveProfileComponent ──────────────────────────────────────────────
        if (auto* wave = registry.try_get<WaveProfileComponent>(entity)) {
            wave->UseGlobalFFT      = useFFT;
            wave->FFTBlend          = fftBlend;
            wave->ActiveGerstnerCount = gerstnerCount;

            if (!parsedWaves.empty()) {
                // Resize to at least the number of parsed waves, preserve extras
                if (wave->Waves.size() < parsedWaves.size()) {
                    wave->Waves.resize(parsedWaves.size());
                }
                // Write wave slots [0, N) — leave higher slots untouched
                for (size_t i = 0; i < parsedWaves.size(); ++i) {
                    wave->Waves[i] = parsedWaves[i];
                }
            }
        }

        // ── RiverSplineComponent ──────────────────────────────────────────────
        if (auto* river = registry.try_get<RiverSplineComponent>(entity)) {
            if (data.HasKey("river", "bank_falloff")) {
                river->BankFalloff = ValidatedFloat("river.bank_falloff",
                    data.GetFloat("river", "bank_falloff", river->BankFalloff), 0.0f, 0.499f);
            }
            if (data.HasKey("river", "is_waterfall")) {
                river->IsWaterfall = data.GetBool("river", "is_waterfall", river->IsWaterfall);
                if (auto* body = registry.try_get<WaterBodyComponent>(entity)) {
                    body->Type = river->IsWaterfall ? WaterBodyType::Waterfall : WaterBodyType::River;
                }
            }
        }

        // ── WaterfallComponent ────────────────────────────────────────────────
        if (auto* wf = registry.try_get<WaterfallComponent>(entity)) {
            if (data.HasKey("waterfall", "foam_intensity")) {
                wf->FoamIntensity = ValidatedFloat("waterfall.foam_intensity",
                    data.GetFloat("waterfall", "foam_intensity", wf->FoamIntensity), 0.0f, 10.0f);
            }
            if (data.HasKey("waterfall", "turbulence")) {
                wf->Turbulence = ValidatedFloat("waterfall.turbulence",
                    data.GetFloat("waterfall", "turbulence", wf->Turbulence), 0.0f, 5.0f);
            }
            if (data.HasKey("waterfall", "base_mist_emitter_entity_id")) {
                int eid = data.GetInt("waterfall", "base_mist_emitter_entity_id", static_cast<int>(wf->BaseMistEmitterEntityID));
                if (eid >= 0) wf->BaseMistEmitterEntityID = static_cast<uint32_t>(eid);
            }
        }
    }

    // ════════════════════════════════════════════════════════════════════════
    //  Scalability — scene-global, not per-entity.
    //  Applied after the entity loop so it always runs even if there are no
    //  entities yet (entity-less hot-reload is valid for scalability changes).
    // ════════════════════════════════════════════════════════════════════════

    if (data.HasSection("scalability")) {
        // ── Step 1: resolve the named quality level ───────────────────────────
        std::string qualStr = data.GetString("scalability", "quality", "high");

        WaterQualityLevel level = WaterQualityLevel::High;
        if      (qualStr == "low")    level = WaterQualityLevel::Low;
        else if (qualStr == "medium") level = WaterQualityLevel::Medium;
        else if (qualStr == "ultra")  level = WaterQualityLevel::Ultra;
        // "high" and unknown (already rejected by Validate) → default High

        // Build the settings struct from the named preset — this is the base.
        WaterScalabilitySettings settings = WaterScalabilitySettings::FromQualityLevel(level);
        if (hasAppearanceVis) {
            settings.UnderwaterVisibility = appearanceVis;
        }

        // ── Step 2: optional fine-grain overrides ─────────────────────────────
        bool useOverride = data.GetBool("scalability.override", "use_override", false);

        if (useOverride && data.HasSection("scalability.override")) {
            // Each field is only patched if it is explicitly present in the file.
            // Absent keys keep the value that FromQualityLevel() already set.
            auto applyInt = [&](const std::string& key, int& target) {
                if (data.HasKey("scalability.override", key))
                    target = data.GetInt("scalability.override", key, target);
            };
            auto applyFloat = [&](const std::string& key, float& target) {
                if (data.HasKey("scalability.override", key))
                    target = data.GetFloat("scalability.override", key, target);
            };
            auto applyBool = [&](const std::string& key, bool& target) {
                if (data.HasKey("scalability.override", key))
                    target = data.GetBool("scalability.override", key, target);
            };

            applyInt  ("max_quadtree_depth",          settings.MaxQuadtreeDepth);
            applyFloat("tile_lod_bias",               settings.TileLODBias);
            applyInt  ("fft_resolution",              settings.FFTResolution);
            applyInt  ("fft_cascade_count",           settings.FFTCascadeCount);
            applyInt  ("max_dirty_regions_per_frame", settings.MaxDirtyRegionsPerFrame);
            applyInt  ("water_field_resolution",      settings.WaterFieldResolution);
            applyFloat("water_field_extent",          settings.WaterFieldExtent);
            applyBool ("enable_ssr",                  settings.EnableSSR);
            applyInt  ("ssr_max_steps",               settings.SSRMaxSteps);
            applyBool ("enable_foam",                 settings.EnableFoam);
            applyInt  ("foam_buffer_resolution",      settings.FoamBufferResolution);
            applyFloat("foam_area_size",              settings.FoamAreaSize);
            applyBool ("enable_underwater",           settings.EnableUnderwater);
            applyBool ("enable_waterfall_effects",    settings.EnableWaterfallEffects);
            applyBool ("enable_volumetric_fog",       settings.EnableVolumetricFog);
            applyInt  ("volumetric_step_count",       settings.VolumetricStepCount);
            applyInt  ("volumetric_quality",          settings.VolumetricQuality);
            applyFloat("underwater_visibility",       settings.UnderwaterVisibility);

            std::cout << "[WaterPreset] Scalability overrides applied on top of \""
                      << qualStr << "\"\n";
        } else if (useOverride) {
            std::cerr << "[WaterPreset] use_override = true but [scalability.override] "
                         "section is missing — using quality preset only.\n";
        }

        if (data.HasSection("underwater")) {
            if (data.HasKey("underwater", "horizon_fade_start")) {
                settings.UnderwaterHorizonFadeStart = data.GetFloat("underwater", "horizon_fade_start", settings.UnderwaterHorizonFadeStart);
            }
            if (data.HasKey("underwater", "horizon_fade_end")) {
                settings.UnderwaterHorizonFadeEnd = data.GetFloat("underwater", "horizon_fade_end", settings.UnderwaterHorizonFadeEnd);
            }
        }

        // ── Step 3: commit to WaterSystem ─────────────────────────────────────
        WaterSystem::SetScalabilitySettings(settings);
        WaterSystem::ApplyPendingScalabilityChanges();

        static std::string s_LastQualityLog;
        std::string currentLog = qualStr + (useOverride ? " + overrides" : "");
        if (currentLog != s_LastQualityLog) {
            s_LastQualityLog = currentLog;
            std::cout << "[WaterPreset] Scalability set to \"" << qualStr << "\""
                      << (useOverride ? " + overrides" : "") << "\n";
        }
    } else if (hasAppearanceVis || data.HasSection("underwater")) {
        WaterScalabilitySettings settings = WaterSystem::GetScalabilitySettings();
        if (hasAppearanceVis) {
            settings.UnderwaterVisibility = appearanceVis;
        }
        if (data.HasSection("underwater")) {
            if (data.HasKey("underwater", "horizon_fade_start")) {
                settings.UnderwaterHorizonFadeStart = data.GetFloat("underwater", "horizon_fade_start", settings.UnderwaterHorizonFadeStart);
            }
            if (data.HasKey("underwater", "horizon_fade_end")) {
                settings.UnderwaterHorizonFadeEnd = data.GetFloat("underwater", "horizon_fade_end", settings.UnderwaterHorizonFadeEnd);
            }
        }
        WaterSystem::SetScalabilitySettings(settings);
        WaterSystem::ApplyPendingScalabilityChanges();
    }

    // ════════════════════════════════════════════════════════════════════════
    //  FFT Wave Simulation — scene-global
    // ════════════════════════════════════════════════════════════════════════
    if (data.HasSection("fft")) {
        WaterSystem::WaterFFTSettings fftSettings = WaterSystem::GetFFTSettings();
        if (data.HasKey("fft", "wind_speed")) {
            fftSettings.WindSpeed = data.GetVec3("fft", "wind_speed", fftSettings.WindSpeed);
        }
        if (data.HasKey("fft", "wind_speed_0")) fftSettings.WindSpeed.x = data.GetFloat("fft", "wind_speed_0", fftSettings.WindSpeed.x);
        if (data.HasKey("fft", "wind_speed_1")) fftSettings.WindSpeed.y = data.GetFloat("fft", "wind_speed_1", fftSettings.WindSpeed.y);
        if (data.HasKey("fft", "wind_speed_2")) fftSettings.WindSpeed.z = data.GetFloat("fft", "wind_speed_2", fftSettings.WindSpeed.z);

        if (data.HasKey("fft", "amp_multiplier")) {
            fftSettings.AmpMultiplier = data.GetVec3("fft", "amp_multiplier", fftSettings.AmpMultiplier);
        }
        if (data.HasKey("fft", "amp_multiplier_0")) fftSettings.AmpMultiplier.x = data.GetFloat("fft", "amp_multiplier_0", fftSettings.AmpMultiplier.x);
        if (data.HasKey("fft", "amp_multiplier_1")) fftSettings.AmpMultiplier.y = data.GetFloat("fft", "amp_multiplier_1", fftSettings.AmpMultiplier.y);
        if (data.HasKey("fft", "amp_multiplier_2")) fftSettings.AmpMultiplier.z = data.GetFloat("fft", "amp_multiplier_2", fftSettings.AmpMultiplier.z);

        if (data.HasKey("fft", "global_amplitude")) {
            fftSettings.GlobalAmplitude = data.GetFloat("fft", "global_amplitude", fftSettings.GlobalAmplitude);
        }
        if (data.HasKey("fft", "choppiness")) {
            fftSettings.Choppiness = data.GetFloat("fft", "choppiness", fftSettings.Choppiness);
        }
        if (data.HasKey("fft", "cascade_lengths")) {
            fftSettings.CascadeLengths = data.GetVec3("fft", "cascade_lengths", fftSettings.CascadeLengths);
        }
        if (data.HasKey("fft", "cascade_length_0")) fftSettings.CascadeLengths.x = data.GetFloat("fft", "cascade_length_0", fftSettings.CascadeLengths.x);
        if (data.HasKey("fft", "cascade_length_1")) fftSettings.CascadeLengths.y = data.GetFloat("fft", "cascade_length_1", fftSettings.CascadeLengths.y);
        if (data.HasKey("fft", "cascade_length_2")) fftSettings.CascadeLengths.z = data.GetFloat("fft", "cascade_length_2", fftSettings.CascadeLengths.z);

        if (data.HasKey("fft", "cascade_amplitude_scales")) {
            fftSettings.CascadeAmplitudeScales = data.GetVec3("fft", "cascade_amplitude_scales", fftSettings.CascadeAmplitudeScales);
        }
        if (data.HasKey("fft", "cascade_amplitude_scale_0")) fftSettings.CascadeAmplitudeScales.x = data.GetFloat("fft", "cascade_amplitude_scale_0", fftSettings.CascadeAmplitudeScales.x);
        if (data.HasKey("fft", "cascade_amplitude_scale_1")) fftSettings.CascadeAmplitudeScales.y = data.GetFloat("fft", "cascade_amplitude_scale_1", fftSettings.CascadeAmplitudeScales.y);
        if (data.HasKey("fft", "cascade_amplitude_scale_2")) fftSettings.CascadeAmplitudeScales.z = data.GetFloat("fft", "cascade_amplitude_scale_2", fftSettings.CascadeAmplitudeScales.z);

        if (data.HasKey("fft", "wind_direction")) {
            fftSettings.WindDirection = data.GetVec2("fft", "wind_direction", fftSettings.WindDirection);
        }
        if (data.HasKey("fft", "cascade_angle_offsets_deg")) {
            fftSettings.CascadeAngleOffsetsDeg = data.GetVec3("fft", "cascade_angle_offsets_deg", fftSettings.CascadeAngleOffsetsDeg);
        }
        if (data.HasKey("fft", "base_seed")) {
            fftSettings.BaseSeed = data.GetInt("fft", "base_seed", fftSettings.BaseSeed);
        }
        if (data.HasKey("fft", "loop_duration")) {
            float ld = data.GetFloat("fft", "loop_duration", 200.0f);
            WaterSystem::SetLoopDuration(ld);
        }
        WaterSystem::SetFFTSettings(fftSettings);
    }
}

 std::string WaterPresetHandler::GetDefaultTemplate() const {
    return R"(;═══════════════════════════════════════════════════════════════════════════════
;  ocean_main.hpreset
;  HuntEngine Water Preset — type = "water"
;
;  File format: INI (parsed by inih via PresetParser).
;  Hot-reload:  Save this file while the engine is running (e.g. test_water)
;               and the ocean will update within ~0.5 seconds.
;
;  Key conventions:
;   • Semicolons  (;)  start line comments.
;   • Section headers are [section_name].
;   • Vec2/3/4 values may be written as:
;       key = R, G, B          (comma-separated)
;       key = [R, G, B]        (bracket form, also accepted)
;   • Boolean values: true / false / 1 / 0 / yes / no
;
;  Validation rules enforced by WaterPresetHandler::ValidatePreset():
;   • transparency              ∈ [0.0, 1.0]
;   • depth_extinction          ≥ 0.0
;   • wave_depth_falloff        > 0.0
;   • crest_threshold           ∈ [0.0, 1.0]
;   • crest_intensity           ∈ [0.0, 10.0]
;   • shore_intensity           ≥ 0.0
;   • decay_rate                ∈ (0.0, 1.0]
;   • normals.strength          ∈ [0.0, 5.0]
;   • caustics.intensity        ∈ [0.0, 10.0]
;   • waves.gerstner_count      ∈ [0, 8]
;   • waveN_wavelength          > 0.0
;   • waveN_amplitude           ≥ 0.0
;   • waveN_steepness           ∈ [0.0, 1.0]
;
;  Unmapped / unsupported keys are silently ignored by the parser.
; ═══════════════════════════════════════════════════════════════════════════════


; ── Preset metadata ────────────────────────────────────────────────────────────
[preset]
type    = water
version = 1
name    = Deep Ocean — Afternoon Sun


; ── Optical & depth appearance ─────────────────────────────────────────────────
;
;  transmittance_color : surviving light spectrum after one unit of travel through
;                     water.  (R, G, B, A)  Realistic pure-water: 0.3, 0.8, 0.95.
;                     GPU destination: data.TransmittanceColor (Water.frag)
;
;  scatter_color    : albedo of light scattered back toward the camera in deep
;                     water.  Realistic ocean default: 0.0, 0.15, 0.3.
;                     GPU destination: data.ScatterColor (Water.frag)
;
;  transparency     : WaterBodyComponent.Transparency  ∈ [0, 1]
;                     0 = fully opaque,  1 = glass-clear.
;
;  depth_extinction : rate at which light is absorbed per metre of depth.
;                     GPU destination: DepthParams.x (Water.frag)
;
;  wave_depth_falloff : distance (m) over which wave energy decays with depth.
;                       GPU destination: DepthParams.y
;
;  uniform_depth    : if ≥ 0 overrides depth-from-terrain sampling with a
;                     constant depth value.  -1 = use terrain depth.
;
;  surface_z        : world-space Y of the flat water plane.
;                     Only meaningful for Lakes / Rivers; ignored for Ocean.
[appearance]
transmittance_color  = 0.26, 0.75, 0.95, 0.96
scatter_color        = 0.02, 0.45, 0.40, 0.45
transparency         = 0.87
depth_extinction     = 0.4
wave_depth_falloff   = 50.0
uniform_depth        = -1.0
surface_z            = 0.0
priority             = 0
refraction_strength  = 0.22
sun_irradiance_scale = 14.0
distance_fog_density = 0.0022
underwater_visibility = 0.25


; ── Underwater optics ──────────────────────────────────────────────────────────
;
;  fog_density        : exponential underwater fog density.
;  tint               : underwater color tint (R, G, B).
;  scattering_color   : underwater in-scattering color (R, G, B).
;  extinction_color   : underwater RGB absorption coefficients.
;  horizon_fade_start : distance (m) where underwater horizon fade begins.
;  horizon_fade_end   : distance (m) where underwater horizon fade reaches 1.0.
[underwater]
fog_density        = 0.05
tint               = 0.01, 0.22, 0.32
scattering_color   = 0.02, 0.22, 0.35
extinction_color   = 0.30, 0.10, 0.02
horizon_fade_start = 26.0
horizon_fade_end   = 45.0


; ── Foam ───────────────────────────────────────────────────────────────────────
;
;  crest_threshold  : normalised wave-height threshold above which crest foam
;                     is injected.  Lower → more foam.
;                     GPU destination: FoamParams.x (Water.frag)
;
;  crest_intensity  : brightness multiplier for crest foam.
;                     GPU destination: FoamParams.y
;
;  crest_falloff    : gradient width of the crest-foam edge.
;                     GPU destination: FoamParams.z
;
;  shore_distance   : depth (world units) at which shore foam begins.
;                     GPU destination: FoamParams.w
;
;  shore_intensity  : brightness multiplier for shore foam.
;                     GPU destination: ShoreFoamParams.w
;
;  shore_tiling     : UV tiling frequency for the shore foam noise texture.
;                     GPU destination: ShoreFoamParams.z
;
;  shore_drift      : UV scroll speed (x, y) for shore foam.
;                     GPU destination: ShoreFoamParams.xy
;
;  injection_rate   : probability per frame that a shore texel injects new foam
;                     into the toroidal foam buffer.
;                     GPU destination: u_ShoreFoamInjectionRate (FoamCompute.glsl)
;
;  view_dist_fade   : world-space distance (m) at which foam fades out.
;                     GPU destination: NormalParams.w
;
;  decay_rate       : per-frame foam persistence factor ∈ (0, 1].
;                     1.0 = no decay;  0.9 = ~10 % lost per frame.
[foam]
crest_threshold  = 0.65
crest_intensity  = 0.70
crest_falloff    = 0.25
shore_distance   = 0.80
shore_intensity  = 1.00
shore_tiling     = 0.20
shore_drift      = 0.015, 0.015
injection_rate   = 0.10
view_dist_fade   = 80.0
decay_rate       = 0.95


; ── Normal maps ────────────────────────────────────────────────────────────────
;
;  tiling_a / tiling_b : UV tiling frequency for the two blended normal-map
;                        octaves.  Larger = tighter ripple pattern.
;                        GPU destination: NormalParams.x / .y
;
;  strength            : overall normal-map intensity.  0 = mirror-flat.
;                        GPU destination: NormalParams.z
;
;  drift_a / drift_b   : UV scroll velocity (x, y) for each normal octave.
;                        Gives the illusion of wind-driven surface movement.
;                        GPU destination: FlowParams.xy / .zw
[normals]
tiling_a         = 0.08
tiling_b         = 0.16
strength         = 0.75
roughness        = 0.028
normal_fade_dist = 300.0
far_roughness    = 0.085
drift_a          = 0.03, 0.02
drift_b          = -0.02, 0.04


; ── Caustics ───────────────────────────────────────────────────────────────────
;
;  intensity   : brightness of caustic projections on the seabed.
;                GPU destination: FFTBlend.w (Water.frag alias)
;
;  tiling      : UV tiling of the caustic noise pattern.
;                GPU destination: CausticParams.z
;
;  depth_fade  : depth (m) at which caustics fully fade out.
;                GPU destination: CausticParams.w
;
;  drift       : UV scroll speed (x, y) for caustic animation.
;                GPU destination: CausticParams.xy
[caustics]
intensity   = 0.80
tiling      = 0.20
depth_fade  = 10.0
drift       = 0.02, 0.015


; ── Wave simulation ────────────────────────────────────────────────────────────
;
;  gerstner_count : number of analytic Gerstner waves to evaluate [0, 8].
;                   0 = flat surface (use for calm swamps).
;                   GPU destination: BodyMeta.z
;
;  use_fft        : whether this body samples the global GPU FFT ocean simulation.
;                   false is suitable for Lakes, Rivers, Swamps.
;                   GPU destination: BodyMeta.w
;
;  fft_blend      : vec4(startDist, endDist, ampScale, unused).
;                   FFT contribution blends in from startDist to endDist metres.
;                   GPU destination: data.FFTBlend
;
;  waveN_*        : defines the Nth Gerstner wave (N = 0 … 7).
;    wavelength   : distance between crests in metres.
;    amplitude    : half-height of the wave in metres.
;    steepness    : Gerstner steepness parameter Q ∈ [0, 1].
;                   0 = pure sine;  1 = maximally peaked (loop risk).
;    direction    : (x, z) unnormalised 2D direction vector; normalised at load.
[waves]
gerstner_count = 4
use_fft        = true
fft_blend      = 100.0, 350.0, 1.0, 0.0

; Primary ocean swell: north-east, long wavelength
wave0_direction  = 0.80, 0.60
wave0_wavelength = 120.0
wave0_amplitude  = 1.15
wave0_steepness  = 0.35

; Secondary cross-swell
wave1_direction  = -0.50, 0.86
wave1_wavelength = 72.0
wave1_amplitude  = 0.70
wave1_steepness  = 0.30

; Mid-frequency oblique swell
wave2_direction  = 0.25, -0.97
wave2_wavelength = 45.0
wave2_amplitude  = 0.42
wave2_steepness  = 0.25

; Short wind-chop
wave3_direction  = -0.92, -0.39
wave3_wavelength = 28.0
wave3_amplitude  = 0.22
wave3_steepness  = 0.20
; wave2_steepness  = 0.20


; ── FFT Ocean Wave Spectrum ───────────────────────────────────────────────────
;
;  wind_speed       : wind speed (m/s) per cascade (0: macro, 1: mid, 2: fine).
;                     Regenerates H0 spectrum only when changed.
;  amp_multiplier   : per-cascade amplitude multiplier (live shader control).
;  global_amplitude : global FFT amplitude scale (live shader control).
;  choppiness       : horizontal displacement choppiness lambda (live shader control).
[fft]
wind_speed                = 15.0, 7.0, 3.0
amp_multiplier            = 1.0, 1.0, 1.0
global_amplitude          = 1.0
choppiness                = 1.0
cascade_lengths           = 200.0, 43.0, 9.0
cascade_amplitude_scales  = 45000.0, 85000.0, 55000.0
wind_direction            = 1.0, 1.0
cascade_angle_offsets_deg = 0.0, 18.0, -25.0
base_seed                 = 42
loop_duration             = 200.0


; ── River & Waterfall (only applied to entities with RiverSpline/Waterfall) ───
[river]
bank_falloff = 0.45
is_waterfall = false

[waterfall]
foam_intensity              = 1.0
turbulence                  = 0.2
base_mist_emitter_entity_id = 0


; ── Graphics scalability ────────────────────────────────────────────────────────
;
;  [scalability]
;    quality  : named quality tier — sets a sensible baseline for every
;               GPU-budget parameter below.
;               Accepted values: low | medium | high | ultra
;
;               Baseline values for each tier:
;               ┌─────────────────────────────┬───────┬────────┬──────┬───────┐
;               │ Parameter                   │  Low  │ Medium │ High │ Ultra │
;               ├─────────────────────────────┼───────┼────────┼──────┼───────┤
;               │ max_quadtree_depth          │   4   │   5    │   6  │   7   │
;               │ tile_lod_bias               │  1.5  │  1.2   │  1.0 │  0.8  │
;               │ fft_resolution              │  64   │  128   │  256 │  512  │
;               │ fft_cascade_count           │   1   │   2    │   2  │   3   │
;               │ max_dirty_regions_per_frame │   1   │   2    │   4  │   8   │
;               │ water_field_resolution      │  512  │  1024  │ 2048 │ 4096  │
;               │ enable_ssr                  │ false │  true  │ true │ true  │
;               │ ssr_max_steps               │   0   │   32   │  64  │  128  │
;               │ enable_foam                 │ false │  true  │ true │ true  │
;               │ enable_underwater           │ false │  true  │ true │ true  │
;               │ enable_waterfall_effects    │ false │  true  │ true │ true  │
;               │ enable_volumetric_fog       │ false │ false  │ true │ true  │
;               │ volumetric_step_count       │   0   │   0    │  24  │  32   │
;               │ volumetric_quality          │   0   │   0    │   1  │   2   │
;               └─────────────────────────────┴───────┴────────┴──────┴───────┘
;
;  [scalability.override]
;    use_override  : when false the entire [scalability.override] block is
;                   ignored and the named quality preset is used as-is.
;                   When true each key present in this section patches the
;                   corresponding field on top of the quality baseline.
;                   Keys that are absent keep the baseline value.
;                   ALL override values are range-validated regardless of this
;                   flag — a typo will be rejected even when overrides are off.
;
;  Override field ranges (validated by WaterPresetHandler::ValidatePreset):
;    max_quadtree_depth          ∈ [1,  10]
;    tile_lod_bias               ∈ [0.1, 4.0]
;    fft_resolution              ∈ [16, 1024]   (must be a power of 2)
;    fft_cascade_count           ∈ [1,  3]
;    max_dirty_regions_per_frame ∈ [1,  64]
;    water_field_resolution      ∈ [128, 8192]  (must be a power of 2)
;    enable_ssr                  bool
;    ssr_max_steps               ∈ [0,  512]
;    enable_foam                 bool
;    enable_underwater           bool
;    enable_waterfall_effects    bool
;    enable_volumetric_fog       bool
;    volumetric_step_count       ∈ [1,  128]
;    volumetric_quality          ∈ [0,  2]      (0=Low, 1=Medium, 2=High)

[scalability]
quality = high

[scalability.override]
; Set use_override = true to activate the fine-grain values below.
; As long as this is false, only the quality preset above is applied.
use_override = false

; GPU tile LOD
max_quadtree_depth          = 6
tile_lod_bias               = 1.0

; FFT ocean simulation
fft_resolution              = 256
fft_cascade_count           = 2

; WaterField (CPU-read height / buoyancy)
max_dirty_regions_per_frame = 4
water_field_resolution      = 2048
water_field_extent          = 100.0

; Screen-Space Reflections
enable_ssr                  = true
ssr_max_steps               = 96

; Foam accumulation buffer
enable_foam                 = true
foam_buffer_resolution      = 1024
foam_area_size              = 100.0

; Underwater post-process
enable_underwater           = true
underwater_visibility       = 0.25

; Waterfall vertex effects
enable_waterfall_effects    = true

; Volumetric in-scattering fog (expensive — keep off on Low/Medium)
enable_volumetric_fog       = true
volumetric_step_count       = 32
volumetric_quality          = 2
)";
 }
} // namespace HuntEngine