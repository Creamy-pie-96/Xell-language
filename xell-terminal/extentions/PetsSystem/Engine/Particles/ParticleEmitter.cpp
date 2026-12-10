#include <glad/glad.h>
#include "ParticleEmitter.hpp"
#include <glm/gtc/random.hpp>
#include "Renderer/RenderCommand.hpp"

namespace HuntEngine {

ParticleEmitter::ParticleEmitter(uint32_t maxParticles)
    : m_MaxParticles(maxParticles), m_PoolIndex(maxParticles - 1)
{
    m_ParticlePool.resize(maxParticles);
    m_InstanceData.reserve(maxParticles);

    m_VertexArray = VertexArray::Create();

    // 1. Create Quad Geometry (Positions and UVs)
    float quadVertices[] = {
        // x, y, u, v
        -0.5f, -0.5f, 0.0f, 0.0f,
         0.5f, -0.5f, 1.0f, 0.0f,
         0.5f,  0.5f, 1.0f, 1.0f,
        -0.5f,  0.5f, 0.0f, 1.0f
    };

    auto quadVBO = VertexBuffer::Create(quadVertices, sizeof(quadVertices));
    quadVBO->SetLayout({
        { ShaderDataType::Float2, "a_QuadPosition" },
        { ShaderDataType::Float2, "a_QuadTexCoord" }
    });
    m_VertexArray->AddVertexBuffer(quadVBO);

    uint32_t quadIndices[] = {
        0, 1, 2, 2, 3, 0
    };
    auto quadIBO = IndexBuffer::Create(quadIndices, sizeof(quadIndices) / sizeof(uint32_t));
    m_VertexArray->SetIndexBuffer(quadIBO);

    // 2. Create dynamic instance buffer
    m_InstanceBuffer = VertexBuffer::Create(m_MaxParticles * sizeof(ParticleInstanceData));
    
    // Layout matching our compact struct (48 bytes: 3 vec4s)
    BufferLayout instanceLayout = {
        { ShaderDataType::Float4, "a_PositionSize" },
        { ShaderDataType::Float4, "a_ColorAlpha" },
        { ShaderDataType::Float4, "a_VelocityOrRotation" }
    };
    
    // Bind the layout and set attribute divisor to 1 (instanced)
    m_InstanceBuffer->SetLayout(instanceLayout);
    
    m_VertexArray->Bind();
    m_InstanceBuffer->Bind();
    
    uint32_t stride = instanceLayout.GetStride();
    // Assuming quadVBO took locations 0 and 1. We will use locations 2, 3, 4.
    // However, our VertexArray class handles layout mapping.
    // Wait, we need a way to set the divisor for these instance attributes.
    // Since we don't have a built-in VertexArray::AddInstancedVertexBuffer yet,
    // we'll manually set up the pointers and divisors here for simplicity,
    // or add it to VertexArray. Let's just do it manually here for the instance VBO to be safe.
    
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (const void*)0);
    glVertexAttribDivisor(2, 1);
    
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, (const void*)(sizeof(glm::vec4)));
    glVertexAttribDivisor(3, 1);
    
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, (const void*)(2 * sizeof(glm::vec4)));
    glVertexAttribDivisor(4, 1);
    
    m_VertexArray->Unbind();
}

void ParticleEmitter::Update(float deltaTime)
{
    for (auto& particle : m_ParticlePool)
    {
        if (!particle.Active)
            continue;

        if (particle.LifeRemaining <= 0.0f)
        {
            particle.Active = false;
            continue;
        }

        particle.LifeRemaining -= deltaTime;
        
        // Basic physics
        particle.Position += particle.Velocity * deltaTime;
        particle.Rotation += 0.5f * deltaTime; // Example rotation speed
    }
}

void ParticleEmitter::Render(const Camera& camera)
{
    if (!m_Material) return;

    // 1. Gather active particles into contiguous memory
    m_InstanceData.clear();

    for (const auto& particle : m_ParticlePool)
    {
        if (!particle.Active) continue;

        // Calculate current life percentage (0.0 = dead, 1.0 = born)
        float life = particle.LifeRemaining / particle.LifeTime;
        float invLife = 1.0f - life;
        
        ParticleInstanceData data;
        
        // Size interpolation
        float size = glm::mix(particle.SizeEnd, particle.SizeBegin, life);
        data.PositionSize = glm::vec4(particle.Position, size);
        
        // Color interpolation
        data.ColorAlpha = glm::mix(particle.ColorEnd, particle.ColorBegin, life);
        
        if (m_IsRain) {
            // Rain stretches along velocity, no rotation
            data.VelocityOrRotation = glm::vec4(particle.Velocity, 0.0f);
        } else {
            // Snow stretches slightly along velocity, and rotates
            data.VelocityOrRotation = glm::vec4(particle.Velocity, particle.Rotation);
        }
        
        m_InstanceData.push_back(data);
    }
    
    if (m_InstanceData.empty()) return;

    // 2. Upload instance data with Buffer Orphaning
    m_InstanceBuffer->Bind();
    glBufferData(GL_ARRAY_BUFFER, m_MaxParticles * sizeof(ParticleInstanceData), nullptr, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, m_InstanceData.size() * sizeof(ParticleInstanceData), m_InstanceData.data());

    // 3. Render
    // Standard Alpha Blending for transparent particles
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    
    // Depth Testing ON, but Depth Writing OFF
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    
    m_Material->Apply(); // Binds shader
    
    // Pass camera vectors for billboard reconstruction
    glm::mat4 view = camera.getViewMatrix();
    glm::vec3 cameraRight = glm::vec3(view[0][0], view[1][0], view[2][0]);
    glm::vec3 cameraUp = glm::vec3(view[0][1], view[1][1], view[2][1]);
    
    m_Material->SetVec3("u_CameraRight", cameraRight);
    m_Material->SetVec3("u_CameraUp", cameraUp);
    m_Material->SetInt("u_IsRain", m_IsRain ? 1 : 0);
    
    m_VertexArray->Bind();
    glDrawElementsInstanced(GL_TRIANGLES, m_VertexArray->GetIndexBuffer()->GetCount(), GL_UNSIGNED_INT, nullptr, m_InstanceData.size());
    m_VertexArray->Unbind();
    
    // Restore states
    glDepthMask(GL_TRUE);
}

void ParticleEmitter::Emit(const ParticleProps& particleProps)
{
    Particle& particle = m_ParticlePool[m_PoolIndex];
    particle.Active = true;
    particle.Position = particleProps.Position;
    
    // Apply variation
    particle.Velocity = particleProps.Velocity + particleProps.VelocityVariation * glm::vec3(glm::linearRand(-1.0f, 1.0f), glm::linearRand(-1.0f, 1.0f), glm::linearRand(-1.0f, 1.0f));
    
    particle.ColorBegin = particleProps.ColorBegin;
    particle.ColorEnd = particleProps.ColorEnd;
    
    particle.SizeBegin = particleProps.SizeBegin + particleProps.SizeVariation * glm::linearRand(-0.5f, 0.5f);
    particle.SizeEnd = particleProps.SizeEnd;
    
    particle.LifeTime = particleProps.LifeTime;
    particle.LifeRemaining = particleProps.LifeTime;
    
    m_PoolIndex = (m_PoolIndex - 1) % m_MaxParticles;
}

} // namespace HuntEngine
