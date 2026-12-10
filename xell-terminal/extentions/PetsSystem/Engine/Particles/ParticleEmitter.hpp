#pragma once

#include "Particle.hpp"
#include "Camera/Camera.hpp"
#include "Materials/Material.hpp"
#include "Renderer/VertexArray.hpp"
#include "Renderer/Buffer.hpp"
#include <vector>
#include <memory>
#include <cstdint>

namespace HuntEngine {

struct ParticleProps {
    glm::vec3 Position;
    glm::vec3 Velocity, VelocityVariation;
    glm::vec4 ColorBegin, ColorEnd;
    float SizeBegin, SizeEnd, SizeVariation;
    float LifeTime;
};

class ParticleEmitter {
public:
    ParticleEmitter(uint32_t maxParticles = 10000);
    ~ParticleEmitter() = default;

    void Update(float deltaTime);
    void Render(const Camera& camera);
    
    void Emit(const ParticleProps& particleProps);

    void SetMaterial(std::shared_ptr<Material> material) { m_Material = material; }
    void SetIsRain(bool isRain) { m_IsRain = isRain; } // Rain uses streak rendering instead of billboard

private:
    std::vector<Particle> m_ParticlePool;
    uint32_t m_PoolIndex = 9999;
    uint32_t m_MaxParticles = 10000;
    
    bool m_IsRain = false;

    // Dedicated rendering resources
    std::shared_ptr<Material> m_Material;
    std::shared_ptr<VertexArray> m_VertexArray;
    std::shared_ptr<VertexBuffer> m_InstanceBuffer;
    std::vector<ParticleInstanceData> m_InstanceData;
};

} // namespace HuntEngine
