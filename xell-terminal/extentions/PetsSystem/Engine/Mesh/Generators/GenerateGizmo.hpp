#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>
#include <glm/glm.hpp>

std::shared_ptr<HuntEngine::Mesh> GenerateLine(
    const glm::vec3& start,
    const glm::vec3& end,
    const glm::vec4& color = glm::vec4(1.0f)
);

std::shared_ptr<HuntEngine::Mesh> GenerateArrow(
    const glm::vec3& from,
    const glm::vec3& to,
    float shaftRadius = 0.02f,
    float headRadius = 0.06f,
    float headLength = 0.2f,
    const glm::vec4& color = glm::vec4(1.0f)
);

std::shared_ptr<HuntEngine::Mesh> GenerateAxisGizmo(float length = 1.0f);
