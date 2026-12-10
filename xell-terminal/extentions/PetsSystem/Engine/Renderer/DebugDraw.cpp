#include "Renderer/DebugDraw.hpp"
#include "Renderer/Buffer.hpp"
#include "Renderer/VertexArray.hpp"
#include "Shaders/Shader.hpp"

#include <glad/glad.h>
#include <array>
#include <cstdint>
#include <memory>

namespace HuntEngine {

namespace {

constexpr uint32_t kInitialVertexCapacity = 4096;

const char* kDebugLineVertexShader = R"(
#version 460 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec4 aColor;

uniform mat4 uViewProj;

out vec4 vColor;

void main()
{
    vColor = aColor;
    gl_Position = uViewProj * vec4(aPosition, 1.0);
}
)";

const char* kDebugLineFragmentShader = R"(
#version 460 core
in vec4 vColor;
out vec4 FragColor;

void main()
{
    FragColor = vColor;
}
)";

std::vector<DebugVertex> s_Vertices;
std::shared_ptr<VertexArray> s_VAO;
std::shared_ptr<VertexBuffer> s_VBO;
std::unique_ptr<Shader> s_Shader;
bool s_Initialized = false;

} // namespace

void DebugDraw::Init()
{
    if (s_Initialized)
    {
        return;
    }

    s_VAO = VertexArray::Create();
    s_VBO = VertexBuffer::Create(kInitialVertexCapacity * static_cast<uint32_t>(sizeof(DebugVertex)));
    s_VBO->SetLayout({
        { ShaderDataType::Float3, "aPosition" },
        { ShaderDataType::Float4, "aColor" }
    });
    s_VAO->AddVertexBuffer(s_VBO);

    s_Shader = std::make_unique<Shader>(kDebugLineVertexShader, kDebugLineFragmentShader, false);
    s_Initialized = true;
}

void DebugDraw::Shutdown()
{
    s_Shader.reset();
    s_VBO.reset();
    s_VAO.reset();
    s_Vertices.clear();
    s_Initialized = false;
}

bool DebugDraw::IsInitialized()
{
    return s_Initialized;
}

void DebugDraw::DrawLine(const glm::vec3& from, const glm::vec3& to, const glm::vec4& color)
{
    s_Vertices.push_back({ from, color });
    s_Vertices.push_back({ to, color });
}

void DebugDraw::DrawBox(
    const glm::vec3& min,
    const glm::vec3& max,
    const glm::vec4& color,
    const glm::mat4& transform)
{
    const std::array<glm::vec3, 8> corners = {{
        glm::vec3(min.x, min.y, min.z),
        glm::vec3(max.x, min.y, min.z),
        glm::vec3(max.x, max.y, min.z),
        glm::vec3(min.x, max.y, min.z),
        glm::vec3(min.x, min.y, max.z),
        glm::vec3(max.x, min.y, max.z),
        glm::vec3(max.x, max.y, max.z),
        glm::vec3(min.x, max.y, max.z)
    }};

    std::array<glm::vec3, 8> worldCorners{};
    for (size_t i = 0; i < corners.size(); ++i)
    {
        worldCorners[i] = glm::vec3(transform * glm::vec4(corners[i], 1.0f));
    }

    static constexpr std::array<std::array<size_t, 2>, 12> kEdges = {{
        {{ 0, 1 }}, {{ 1, 2 }}, {{ 2, 3 }}, {{ 3, 0 }}, // bottom / back face
        {{ 4, 5 }}, {{ 5, 6 }}, {{ 6, 7 }}, {{ 7, 4 }}, // top / front face
        {{ 0, 4 }}, {{ 1, 5 }}, {{ 2, 6 }}, {{ 3, 7 }}  // connecting struts
    }};

    for (const auto& edge : kEdges)
    {
        DrawLine(worldCorners[edge[0]], worldCorners[edge[1]], color);
    }
}

void DebugDraw::Flush(const glm::mat4& viewProj, bool depthTest)
{
    if (!s_Initialized || s_Vertices.empty())
    {
        return;
    }

    const GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
    GLint prevDepthFunc = GL_LESS;
    glGetIntegerv(GL_DEPTH_FUNC, &prevDepthFunc);

    if (depthTest)
    {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
    }
    else
    {
        glDisable(GL_DEPTH_TEST);
    }

    s_Shader->use();
    s_Shader->setMat4("uViewProj", viewProj);

    const uint32_t byteSize = static_cast<uint32_t>(s_Vertices.size() * sizeof(DebugVertex));
    s_VBO->SetDataDynamic(s_Vertices.data(), byteSize);

    s_VAO->Bind();
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(s_Vertices.size()));
    s_VAO->Unbind();

    s_Shader->unuse();

    if (prevDepthTest)
    {
        glEnable(GL_DEPTH_TEST);
    }
    else
    {
        glDisable(GL_DEPTH_TEST);
    }
    glDepthFunc(prevDepthFunc);

    s_Vertices.clear();
}

void DebugDraw::Clear()
{
    s_Vertices.clear();
}

size_t DebugDraw::GetLineCount()
{
    return s_Vertices.size() / 2;
}

const std::vector<DebugVertex>& DebugDraw::GetVertices()
{
    return s_Vertices;
}

} // namespace HuntEngine
