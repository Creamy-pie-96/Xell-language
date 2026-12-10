#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <vector>

namespace HuntEngine {

class Camera;
class Shader;
struct LightningSettings;

struct LightningSegment {
    glm::vec3 Start{0.0f};
    glm::vec3 End{0.0f};
    float ThicknessScale = 1.0f;
    float IntensityScale = 1.0f;
};

class LightningRenderer {
public:
    LightningRenderer() = default;
    ~LightningRenderer();

    LightningRenderer(const LightningRenderer&) = delete;
    LightningRenderer& operator=(const LightningRenderer&) = delete;

    bool Init();
    bool IsInitialized() const { return m_Initialized; }

    void Render(
        const Camera& camera,
        const std::vector<LightningSegment>& segments,
        const LightningSettings& settings,
        float flashIntensity,
        const glm::vec3& flashColor = glm::vec3(0.85f, 0.92f, 1.0f));

private:
    std::shared_ptr<Shader> m_Shader;
    uint32_t m_VAO = 0;
    uint32_t m_VBO = 0;
    size_t m_VBOCapacitySegments = 0;
    bool m_Initialized = false;
};

} // namespace HuntEngine
