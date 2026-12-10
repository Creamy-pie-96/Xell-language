#pragma once
#include "Renderer/VertexArray.hpp"
#include "Renderer/Buffer.hpp"
#include <glm/glm.hpp>

#include <memory>
#include <vector>

namespace HuntEngine {


struct Vertex {
    glm::vec3 Position;
    glm::vec3 Normal;
    glm::vec2 TexCoord;
    glm::vec4 Color;
    glm::vec3 Tangent = glm::vec3(0.0f);

    static BufferLayout GetLayout() {
        return {
            { ShaderDataType::Float3, "a_Position" },
            { ShaderDataType::Float3, "a_Normal" },
            { ShaderDataType::Float2, "a_TexCoord" },
            { ShaderDataType::Float4, "a_Color" },
            { ShaderDataType::Float3, "a_Tangent" }
        };
    }
};

class Mesh
{
public:
    Mesh(const std::shared_ptr<VertexArray>& vertexArray);
    Mesh(const std::shared_ptr<VertexArray>& vertexArray, uint32_t indexCount);
    Mesh(const std::vector<Vertex>& vertices);
    Mesh(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices);

    ~Mesh() = default;

    // Rule of 5
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;
    Mesh(Mesh&& other) noexcept = default;
    Mesh& operator=(Mesh&& other) noexcept = default;

    void Draw() const;

    const std::shared_ptr<VertexArray>& GetVertexArray() const { return m_VertexArray; }
    
    const glm::vec3& GetMinBounds() const { return m_MinBounds; }
    const glm::vec3& GetMaxBounds() const { return m_MaxBounds; }
    
    void SetBounds(const glm::vec3& minB, const glm::vec3& maxB) {
        m_MinBounds = minB;
        m_MaxBounds = maxB;
    }

private:
    std::shared_ptr<VertexArray> m_VertexArray;
    glm::vec3 m_MinBounds{0.0f};
    glm::vec3 m_MaxBounds{0.0f};
    uint32_t m_IndexCount = 0;
    uint32_t m_InstanceCount = 1; //NOTE: currently it's not used, but it's here for instancing support. I will later impliment it as it needs refractoring many parts of the code.
};

} //namespace HuntEngine