#pragma once

#include <glm/glm.hpp>

namespace HuntEngine {

// CPU representation of a particle
struct Particle {
    glm::vec3 Position = glm::vec3(0.0f);
    glm::vec3 Velocity = glm::vec3(0.0f);
    glm::vec4 ColorBegin = glm::vec4(1.0f);
    glm::vec4 ColorEnd = glm::vec4(1.0f);
    float SizeBegin = 1.0f;
    float SizeEnd = 0.0f;
    float Rotation = 0.0f;
    float LifeTime = 1.0f;
    float LifeRemaining = 0.0f;
    bool Active = false;
};

// Highly-compact 48-byte GPU representation
struct ParticleInstanceData {
    glm::vec4 PositionSize;       // xyz = position, w = size
    glm::vec4 ColorAlpha;         // rgba
    glm::vec4 VelocityOrRotation; // xyz = velocity (for streaks), or x = rotation angle (for billboards)
};

} // namespace HuntEngine
