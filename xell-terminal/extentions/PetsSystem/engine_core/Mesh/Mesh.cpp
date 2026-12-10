#include "Mesh.hpp"
#include "Renderer/RenderCommand.hpp"

namespace HuntEngine {

Mesh::Mesh(const std::shared_ptr<VertexArray>& vertexArray)
    : m_VertexArray(vertexArray)
{
    if (m_VertexArray && m_VertexArray->GetIndexBuffer())
    {
        m_IndexCount = m_VertexArray->GetIndexBuffer()->GetCount();
    }
}

Mesh::Mesh(const std::shared_ptr<VertexArray>& vertexArray, uint32_t indexCount)
    : m_VertexArray(vertexArray), m_IndexCount(indexCount)
{
}

Mesh::Mesh(const std::vector<Vertex>& vertices)
    : m_IndexCount(0)
{
    if (!vertices.empty()) {
        m_MinBounds = vertices[0].Position;
        m_MaxBounds = vertices[0].Position;
        for (const auto& v : vertices) {
            m_MinBounds = glm::min(m_MinBounds, v.Position);
            m_MaxBounds = glm::max(m_MaxBounds, v.Position);
        }
    }

    m_VertexArray = VertexArray::Create();

    auto vbo = VertexBuffer::Create(vertices.data(), static_cast<uint32_t>(vertices.size() * sizeof(Vertex)));
    vbo->SetLayout(Vertex::GetLayout());
    m_VertexArray->AddVertexBuffer(vbo);
}

Mesh::Mesh(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices)
    : m_IndexCount(static_cast<uint32_t>(indices.size()))
{
    if (!vertices.empty()) {
        m_MinBounds = vertices[0].Position;
        m_MaxBounds = vertices[0].Position;
        for (const auto& v : vertices) {
            m_MinBounds = glm::min(m_MinBounds, v.Position);
            m_MaxBounds = glm::max(m_MaxBounds, v.Position);
        }
    }

    m_VertexArray = VertexArray::Create();

    auto vbo = VertexBuffer::Create(vertices.data(), static_cast<uint32_t>(vertices.size() * sizeof(Vertex)));
    vbo->SetLayout(Vertex::GetLayout());
    m_VertexArray->AddVertexBuffer(vbo);

    auto ibo = IndexBuffer::Create(indices.data(), m_IndexCount);
    m_VertexArray->SetIndexBuffer(ibo);
}

void Mesh::Draw() const
{
    if (!m_VertexArray) return;

    if (m_IndexCount > 0)
    {
        RenderCommand::DrawIndexed(m_VertexArray, m_IndexCount);
    }
    else
    {
        // Fallback for non-indexed geometry
        uint32_t vertexCount = 0;
        const auto& vertexBuffers = m_VertexArray->GetVertexBuffers();
        if (!vertexBuffers.empty() && vertexBuffers[0]->GetLayout().GetStride() > 0)
        {
            // If drawing non-indexed arrays, vertex count must be provided or tracked
            RenderCommand::Draw(m_VertexArray, vertexCount);
        }
    }
}

} // namespace HuntEngine