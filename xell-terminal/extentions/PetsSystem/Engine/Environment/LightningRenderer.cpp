#include <glad/glad.h>
#include "Environment/LightningRenderer.hpp"

#include "Camera/Camera.hpp"
#include "Environment/SkySettings.hpp"
#include "Shaders/Shader.hpp"

#include <cstddef>
#include <iostream>

namespace HuntEngine {

LightningRenderer::~LightningRenderer()
{
    if (m_VBO != 0) {
        glDeleteBuffers(1, &m_VBO);
        m_VBO = 0;
    }
    if (m_VAO != 0) {
        glDeleteVertexArrays(1, &m_VAO);
        m_VAO = 0;
    }
}

bool LightningRenderer::Init()
{
    if (m_Initialized) {
        return true;
    }

    m_Shader = std::make_shared<Shader>(
        "Utility/shader/sky/LightningBolt.vert",
        "Utility/shader/sky/LightningBolt.frag",
        true);

    if (!m_Shader || !m_Shader->isValid()) {
        std::cerr << "[LightningRenderer] ERROR: Failed to load/compile LightningBolt shader.\n";
        m_Shader.reset();
        return false;
    }

    glGenVertexArrays(1, &m_VAO);
    glGenBuffers(1, &m_VBO);

    glBindVertexArray(m_VAO);
    glBindBuffer(GL_ARRAY_BUFFER, m_VBO);

    constexpr size_t kInitialCapacity = 128;
    glBufferData(GL_ARRAY_BUFFER, kInitialCapacity * sizeof(LightningSegment), nullptr, GL_DYNAMIC_DRAW);
    m_VBOCapacitySegments = kInitialCapacity;

    // location 0: vec3 Start
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(LightningSegment), reinterpret_cast<const void*>(offsetof(LightningSegment, Start)));
    glVertexAttribDivisor(0, 1);

    // location 1: vec3 End
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(LightningSegment), reinterpret_cast<const void*>(offsetof(LightningSegment, End)));
    glVertexAttribDivisor(1, 1);

    // location 2: float ThicknessScale
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(LightningSegment), reinterpret_cast<const void*>(offsetof(LightningSegment, ThicknessScale)));
    glVertexAttribDivisor(2, 1);

    // location 3: float IntensityScale
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(LightningSegment), reinterpret_cast<const void*>(offsetof(LightningSegment, IntensityScale)));
    glVertexAttribDivisor(3, 1);

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    m_Initialized = true;
    return true;
}

void LightningRenderer::Render(
    const Camera& camera,
    const std::vector<LightningSegment>& segments,
    const LightningSettings& settings,
    float flashIntensity,
    const glm::vec3& flashColor)
{
    if (!m_Initialized || !m_Shader || !m_Shader->isValid()) {
        return;
    }
    if (segments.empty() || flashIntensity <= 0.001f) {
        return;
    }

    // Upload segment instances
    glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
    if (segments.size() > m_VBOCapacitySegments) {
        m_VBOCapacitySegments = segments.size() * 2;
        glBufferData(GL_ARRAY_BUFFER, m_VBOCapacitySegments * sizeof(LightningSegment), nullptr, GL_DYNAMIC_DRAW);
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, segments.size() * sizeof(LightningSegment), segments.data());
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // Save previous GL state
    const GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
    GLint prevDepthFunc = GL_LESS;
    glGetIntegerv(GL_DEPTH_FUNC, &prevDepthFunc);
    GLboolean prevDepthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);

    const GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLint prevBlendSrcRGB = GL_ONE;
    GLint prevBlendDstRGB = GL_ZERO;
    GLint prevBlendSrcAlpha = GL_ONE;
    GLint prevBlendDstAlpha = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &prevBlendSrcRGB);
    glGetIntegerv(GL_BLEND_DST_RGB, &prevBlendDstRGB);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &prevBlendSrcAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &prevBlendDstAlpha);

    const GLboolean prevCullFace = glIsEnabled(GL_CULL_FACE);

    GLint drawFBO = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFBO);
    GLint prevDrawBuf0 = GL_COLOR_ATTACHMENT0;
    GLint prevDrawBuf1 = GL_NONE;
    if (drawFBO != 0) {
        glGetIntegerv(GL_DRAW_BUFFER0, &prevDrawBuf0);
        glGetIntegerv(GL_DRAW_BUFFER1, &prevDrawBuf1);
        GLenum colorOnly = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, &colorOnly);
    }

    // Set additive, depth-tested, un-culled ribbon render state
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    glDisable(GL_CULL_FACE);

    m_Shader->use();
    m_Shader->setMat4("u_ViewProj", camera.getViewProjectionMatrix());
    m_Shader->setVec3("u_CameraPos", camera.getPosition());
    m_Shader->setFloat("u_BoltCoreWidthMeters", settings.BoltCoreWidthMeters);
    m_Shader->setFloat("u_BoltGlowRadiusMeters", settings.BoltGlowRadiusMeters);
    m_Shader->setVec3("u_FlashColor", flashColor);
    m_Shader->setFloat("u_Brightness", settings.Brightness * flashIntensity);

    glBindVertexArray(m_VAO);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(segments.size()));
    glBindVertexArray(0);
    m_Shader->unuse();

    // Restore previous GL state
    if (drawFBO != 0) {
        if (prevDrawBuf1 != GL_NONE) {
            GLenum prevBufs[2] = { static_cast<GLenum>(prevDrawBuf0), static_cast<GLenum>(prevDrawBuf1) };
            glDrawBuffers(2, prevBufs);
        } else {
            GLenum prevBuf0 = static_cast<GLenum>(prevDrawBuf0);
            glDrawBuffers(1, &prevBuf0);
        }
    }

    if (prevCullFace) glEnable(GL_CULL_FACE);
    else glDisable(GL_CULL_FACE);

    glBlendFuncSeparate(prevBlendSrcRGB, prevBlendDstRGB, prevBlendSrcAlpha, prevBlendDstAlpha);
    if (prevBlend) glEnable(GL_BLEND);
    else glDisable(GL_BLEND);

    glDepthMask(prevDepthMask);
    glDepthFunc(prevDepthFunc);
    if (prevDepthTest) glEnable(GL_DEPTH_TEST);
    else glDisable(GL_DEPTH_TEST);
}

} // namespace HuntEngine
