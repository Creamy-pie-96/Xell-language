#pragma once

#include <cstdint>
#include <memory>
#include <glm/glm.hpp>
#include "Environment/SkySettings.hpp"

namespace HuntEngine {

class Shader;
class Texture2D;

class AtmosphereSystem {
public:
    static constexpr int kTransmittanceWidth = 256;
    static constexpr int kTransmittanceHeight = 64;
    static constexpr int kMultiScatterSize = 32;
    static constexpr int kSkyViewWidth = 192;
    static constexpr int kSkyViewHeight = 108;

    AtmosphereSystem() = default;
    ~AtmosphereSystem() = default;

    AtmosphereSystem(const AtmosphereSystem&) = delete;
    AtmosphereSystem& operator=(const AtmosphereSystem&) = delete;

    // Dispatches Transmittance + MultiScatter when AtmosphereSettings change,
    // and SkyView when Transmittance, sun/moon direction, or camera altitude changes.
    void Update(
        const AtmosphereSettings& settings,
        const glm::vec3& sunDir,
        const glm::vec3& moonDir,
        float cameraAltitudeMeters);

    // CPU optical-depth transmittance matching AtmosTransmittance.comp (40-step midpoint integration).
    static glm::vec3 ComputeTransmittance(
        const AtmosphereSettings& settings,
        float altitudeKm,
        float cosZenith);

    std::shared_ptr<Texture2D> GetTransmittanceLUT() const { return m_TransmittanceLUT; }
    std::shared_ptr<Texture2D> GetMultiScatterLUT() const { return m_MultiScatterLUT; }
    std::shared_ptr<Texture2D> GetSkyViewLUT() const { return m_SkyViewLUT; }

    uint64_t GetLastLUTUpdateCount() const { return m_LastLUTUpdateCount; }
    uint64_t GetTransmittanceUpdateCount() const { return m_TransmittanceUpdateCount; }
    uint64_t GetSkyViewUpdateCount() const { return m_SkyViewUpdateCount; }

    bool IsInitialized() const { return m_Initialized; }

private:
    bool InitResources();

    bool m_Initialized = false;
    bool m_InitFailed = false;
    bool m_TransmittanceDirty = true;
    bool m_SkyViewDirty = true;

    AtmosphereSettings m_CachedSettings{};
    glm::vec3 m_CachedSunDir{0.0f, 1.0f, 0.0f};
    glm::vec3 m_CachedMoonDir{0.0f, -1.0f, 0.0f};
    float m_CachedCameraAltitudeKm = -1.0f;

    uint64_t m_LastLUTUpdateCount = 0;
    uint64_t m_TransmittanceUpdateCount = 0;
    uint64_t m_SkyViewUpdateCount = 0;

    std::shared_ptr<Texture2D> m_TransmittanceLUT;
    std::shared_ptr<Texture2D> m_MultiScatterLUT;
    std::shared_ptr<Texture2D> m_SkyViewLUT;

    std::shared_ptr<Shader> m_TransmittanceShader;
    std::shared_ptr<Shader> m_MultiScatterShader;
    std::shared_ptr<Shader> m_SkyViewShader;
};

} // namespace HuntEngine
