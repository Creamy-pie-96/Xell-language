#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>
#include <glm/glm.hpp>

std::shared_ptr<HuntEngine::Mesh> GenerateCube(
    const glm::vec3& size = glm::vec3(1.0f),
    uint32_t subdivisions = 1,
    const glm::vec2& uvTiling = glm::vec2(1.0f),
    const glm::vec4& color = glm::vec4(0.9f, 0.9f, 0.9f, 1.0f)
);

std::shared_ptr<HuntEngine::Mesh> GenerateCube(const glm::vec4& color);