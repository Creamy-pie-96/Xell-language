#include "pet_renderer.hpp"

#include <glad/glad.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <iostream>

namespace xell::pets
{
    namespace
    {
        const char *kSkinVertexShader = R"(#version 450 core
layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_TexCoord;
layout(location = 3) in uvec4 a_Joints;
layout(location = 4) in vec4 a_Weights;

uniform mat4 u_MVP;
uniform mat4 u_Model;
uniform mat4 u_Joints[128];
uniform int u_UseSkinning;

out vec3 v_Normal;
out vec2 v_TexCoord;

void main()
{
    vec4 localPos = vec4(a_Position, 1.0);
    vec3 localNormal = a_Normal;

    if (u_UseSkinning != 0)
    {
        float wSum = a_Weights.x + a_Weights.y + a_Weights.z + a_Weights.w;
        vec4 w = (wSum > 0.0001) ? (a_Weights / wSum) : vec4(1.0, 0.0, 0.0, 0.0);

        mat4 skinMat =
            w.x * u_Joints[min(a_Joints.x, 127u)] +
            w.y * u_Joints[min(a_Joints.y, 127u)] +
            w.z * u_Joints[min(a_Joints.z, 127u)] +
            w.w * u_Joints[min(a_Joints.w, 127u)];

        localPos = skinMat * localPos;
        localNormal = mat3(skinMat) * localNormal;
    }

    v_Normal = normalize(mat3(u_Model) * localNormal);
    v_TexCoord = a_TexCoord;
    gl_Position = u_MVP * localPos;
}
)";

        const char *kSkinFragmentShader = R"(#version 450 core
in vec3 v_Normal;
in vec2 v_TexCoord;

uniform sampler2D u_AlbedoTex;
uniform int u_HasTex;
uniform vec4 u_BaseColorFactor;

out vec4 FragColor;

void main()
{
    vec4 albedo = u_BaseColorFactor;
    if (u_HasTex != 0)
        albedo *= texture(u_AlbedoTex, v_TexCoord);

    if (albedo.a < 0.05)
        discard;

    vec3 lightDir = normalize(vec3(0.45, 0.85, 0.65));
    float diff = max(dot(normalize(v_Normal), lightDir), 0.0);
    vec3 lit = albedo.rgb * (0.48 + 0.58 * diff);
    FragColor = vec4(lit, albedo.a);
}
)";

        std::uint32_t compileStage(GLenum type, const char *src)
        {
            std::uint32_t id = glCreateShader(type);
            glShaderSource(id, 1, &src, nullptr);
            glCompileShader(id);
            GLint ok = 0;
            glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
            if (!ok)
            {
                char log[512];
                glGetShaderInfoLog(id, sizeof(log), nullptr, log);
                std::cerr << "[PetRenderer] Shader compile error: " << log << "\n";
                glDeleteShader(id);
                return 0;
            }
            return id;
        }
    } // namespace

    PetRenderer::~PetRenderer()
    {
        shutdown();
    }

    bool PetRenderer::init(int fboSize)
    {
        shutdown();
        fboSize_ = fboSize;

        SDL_Window *prevWin = SDL_GL_GetCurrentWindow();
        SDL_GLContext prevCtx = SDL_GL_GetCurrentContext();

        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

        glWindow_ = SDL_CreateWindow("xell-pet-offscreen", fboSize_, fboSize_,
                                     SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        if (!glWindow_)
        {
            std::cerr << "[PetRenderer] Failed to create offscreen GL window: " << SDL_GetError() << "\n";
            return false;
        }

        glContext_ = SDL_GL_CreateContext(glWindow_);
        if (!glContext_)
        {
            std::cerr << "[PetRenderer] Failed to create GL 4.5 context: " << SDL_GetError() << "\n";
            shutdown();
            return false;
        }

        SDL_GL_MakeCurrent(glWindow_, glContext_);
        SDL_GL_SetSwapInterval(0);

        if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress)))
        {
            std::cerr << "[PetRenderer] gladLoadGLLoader failed\n";
            shutdown();
            return false;
        }

        if (!compileSkinningShader() || !createFbo(fboSize_))
        {
            shutdown();
            return false;
        }

        flippedBuffer_.resize(static_cast<std::size_t>(fboSize_) * fboSize_ * 4);

        if (prevWin && prevCtx)
            SDL_GL_MakeCurrent(prevWin, prevCtx);

        ready_ = true;
        return true;
    }

    void PetRenderer::shutdown()
    {
        if (glWindow_ && glContext_)
        {
            SDL_GL_MakeCurrent(glWindow_, glContext_);
            if (shaderProgram_)
                glDeleteProgram(shaderProgram_);
            if (depthRbo_)
                glDeleteRenderbuffers(1, &depthRbo_);
            if (colorTex_)
                glDeleteTextures(1, &colorTex_);
            if (fbo_)
                glDeleteFramebuffers(1, &fbo_);
        }
        shaderProgram_ = 0;
        depthRbo_ = 0;
        colorTex_ = 0;
        fbo_ = 0;

        if (glContext_)
        {
            SDL_GL_DestroyContext(glContext_);
            glContext_ = nullptr;
        }
        if (glWindow_)
        {
            SDL_DestroyWindow(glWindow_);
            glWindow_ = nullptr;
        }
        ready_ = false;
    }

    void PetRenderer::makeCurrent()
    {
        if (glWindow_ && glContext_)
            SDL_GL_MakeCurrent(glWindow_, glContext_);
    }

    PetRenderTarget PetRenderer::createTarget(SDL_Renderer *sdlRenderer)
    {
        PetRenderTarget t;
        if (!ready_ || !sdlRenderer)
            return t;

        t.sdlTex = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ABGR8888,
                                     SDL_TEXTUREACCESS_STREAMING, fboSize_, fboSize_);
        if (t.sdlTex)
            SDL_SetTextureBlendMode(t.sdlTex, SDL_BLENDMODE_BLEND);

        SDL_Window *prevWin = SDL_GL_GetCurrentWindow();
        SDL_GLContext prevCtx = SDL_GL_GetCurrentContext();
        SDL_GL_MakeCurrent(glWindow_, glContext_);

        const std::size_t bufBytes = static_cast<std::size_t>(fboSize_) * fboSize_ * 4;
        glGenBuffers(2, t.pbo);
        for (int i = 0; i < 2; ++i)
        {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, t.pbo[i]);
            glBufferData(GL_PIXEL_PACK_BUFFER, static_cast<GLsizeiptr>(bufBytes), nullptr, GL_STREAM_READ);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

        if (prevWin && prevCtx)
            SDL_GL_MakeCurrent(prevWin, prevCtx);

        return t;
    }

    void PetRenderer::destroyTarget(PetRenderTarget &target)
    {
        if (glWindow_ && glContext_ && (target.pbo[0] || target.pbo[1]))
        {
            SDL_Window *prevWin = SDL_GL_GetCurrentWindow();
            SDL_GLContext prevCtx = SDL_GL_GetCurrentContext();
            SDL_GL_MakeCurrent(glWindow_, glContext_);
            glDeleteBuffers(2, target.pbo);
            if (prevWin && prevCtx)
                SDL_GL_MakeCurrent(prevWin, prevCtx);
        }
        target.pbo[0] = target.pbo[1] = 0;
        target.pboWriteIdx = 0;
        target.pboPrimed = false;
        target.hasFrame = false;

        if (target.sdlTex)
        {
            SDL_DestroyTexture(target.sdlTex);
            target.sdlTex = nullptr;
        }
    }

    bool PetRenderer::compileSkinningShader()
    {
        std::uint32_t vs = compileStage(GL_VERTEX_SHADER, kSkinVertexShader);
        std::uint32_t fs = compileStage(GL_FRAGMENT_SHADER, kSkinFragmentShader);
        if (!vs || !fs)
        {
            if (vs) glDeleteShader(vs);
            if (fs) glDeleteShader(fs);
            return false;
        }

        shaderProgram_ = glCreateProgram();
        glAttachShader(shaderProgram_, vs);
        glAttachShader(shaderProgram_, fs);
        glLinkProgram(shaderProgram_);
        glDeleteShader(vs);
        glDeleteShader(fs);

        GLint ok = 0;
        glGetProgramiv(shaderProgram_, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            char log[512];
            glGetProgramInfoLog(shaderProgram_, sizeof(log), nullptr, log);
            std::cerr << "[PetRenderer] Program link error: " << log << "\n";
            glDeleteProgram(shaderProgram_);
            shaderProgram_ = 0;
            return false;
        }

        locMVP_ = glGetUniformLocation(shaderProgram_, "u_MVP");
        locModel_ = glGetUniformLocation(shaderProgram_, "u_Model");
        locJoints_ = glGetUniformLocation(shaderProgram_, "u_Joints");
        locUseSkin_ = glGetUniformLocation(shaderProgram_, "u_UseSkinning");
        locHasTex_ = glGetUniformLocation(shaderProgram_, "u_HasTex");
        locBaseColor_ = glGetUniformLocation(shaderProgram_, "u_BaseColorFactor");
        locAlbedo_ = glGetUniformLocation(shaderProgram_, "u_AlbedoTex");
        return true;
    }

    bool PetRenderer::createFbo(int size)
    {
        glGenFramebuffers(1, &fbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);

        glGenTextures(1, &colorTex_);
        glBindTexture(GL_TEXTURE_2D, colorTex_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex_, 0);

        glGenRenderbuffers(1, &depthRbo_);
        glBindRenderbuffer(GL_RENDERBUFFER, depthRbo_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, size, size);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depthRbo_);

        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return status == GL_FRAMEBUFFER_COMPLETE;
    }

    glm::mat4 PetRenderer::cameraViewProj()
    {
        const glm::mat4 proj = glm::perspective(glm::radians(32.0f), 1.0f, 0.1f, 20.0f);
        const glm::mat4 view = glm::lookAt(glm::vec3(0.0f, 0.42f, 2.35f), glm::vec3(0.0f, 0.42f, 0.0f),
                                           glm::vec3(0.0f, 1.0f, 0.0f));
        return proj * view;
    }

    glm::mat4 PetRenderer::rootModel(float yawDeg)
    {
        HuntEngine::Transform rootTransform;
        rootTransform.SetRotationEuler(glm::vec3(0.0f, yawDeg, 0.0f));
        return rootTransform.GetLocalMatrix();
    }

    glm::vec2 PetRenderer::spriteUV(const glm::vec3 &modelPoint, float yawDeg)
    {
        const glm::vec4 clip = cameraViewProj() * rootModel(yawDeg) * glm::vec4(modelPoint, 1.0f);
        if (std::abs(clip.w) < 1.0e-6f)
            return {0.5f, 0.5f};
        const glm::vec2 ndc{clip.x / clip.w, clip.y / clip.w};
        return {(ndc.x + 1.0f) * 0.5f, 1.0f - (ndc.y + 1.0f) * 0.5f}; // sprite rows are top-down
    }

    void PetRenderer::drawModel(const PetModel &model, const std::vector<glm::mat4> &jointMatrices,
                                const std::vector<glm::mat4> &nodeWorldTransforms, float yawDeg)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glViewport(0, 0, fboSize_, fboSize_);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDisable(GL_CULL_FACE);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glUseProgram(shaderProgram_);

        const glm::mat4 viewProj = cameraViewProj();
        const glm::mat4 baseModel = rootModel(yawDeg);

        const bool hasJoints = !jointMatrices.empty();
        if (hasJoints && locJoints_ >= 0)
        {
            GLsizei count = static_cast<GLsizei>(std::min<std::size_t>(jointMatrices.size(), 128));
            glUniformMatrix4fv(locJoints_, count, GL_FALSE, glm::value_ptr(jointMatrices[0]));
        }

        for (const PetMeshInstance &inst : model.meshInstances)
        {
            glm::mat4 nodeMat(1.0f);
            const bool skinned = (inst.skinIndex >= 0 && hasJoints);
            if (!skinned && inst.nodeIndex >= 0 && inst.nodeIndex < static_cast<int>(nodeWorldTransforms.size()))
                nodeMat = nodeWorldTransforms[inst.nodeIndex];

            glm::mat4 modelMat = baseModel * nodeMat;
            glm::mat4 mvp = viewProj * modelMat;

            glUniformMatrix4fv(locMVP_, 1, GL_FALSE, glm::value_ptr(mvp));
            glUniformMatrix4fv(locModel_, 1, GL_FALSE, glm::value_ptr(modelMat));
            glUniform1i(locUseSkin_, skinned ? 1 : 0);

            for (const PetGpuPrimitive &prim : inst.primitives)
            {
                glm::vec4 baseColor(1.0f);
                int hasTex = 0;
                if (prim.materialIndex >= 0 && prim.materialIndex < static_cast<int>(model.materials.size()))
                {
                    const PetMaterial &mat = model.materials[prim.materialIndex];
                    baseColor = mat.baseColorFactor;
                    if (mat.baseColorTextureIndex >= 0 &&
                        mat.baseColorTextureIndex < static_cast<int>(model.textures.size()) &&
                        model.textures[mat.baseColorTextureIndex].id != 0)
                    {
                        glActiveTexture(GL_TEXTURE0);
                        glBindTexture(GL_TEXTURE_2D, model.textures[mat.baseColorTextureIndex].id);
                        glUniform1i(locAlbedo_, 0);
                        hasTex = 1;
                    }
                }

                glUniform1i(locHasTex_, hasTex);
                glUniform4fv(locBaseColor_, 1, glm::value_ptr(baseColor));

                glBindVertexArray(prim.vao);
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(prim.indexCount), GL_UNSIGNED_INT, nullptr);
            }
        }
        glBindVertexArray(0);
    }

    void PetRenderer::renderFrame(PetRenderTarget &target,
                                  const PetModel &model,
                                  const std::vector<glm::mat4> &jointMatrices,
                                  const std::vector<glm::mat4> &nodeWorldTransforms,
                                  float yawDeg)
    {
        if (!ready_ || !target.sdlTex)
            return;

        SDL_Window *prevWin = SDL_GL_GetCurrentWindow();
        SDL_GLContext prevCtx = SDL_GL_GetCurrentContext();
        SDL_GL_MakeCurrent(glWindow_, glContext_);

        drawModel(model, jointMatrices, nodeWorldTransforms, yawDeg);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);

        glBindBuffer(GL_PIXEL_PACK_BUFFER, target.pbo[target.pboWriteIdx]);
        glReadPixels(0, 0, fboSize_, fboSize_, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

        const int readIdx = 1 - target.pboWriteIdx;
        if (target.pboPrimed)
        {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, target.pbo[readIdx]);
            const auto *src = static_cast<const std::uint8_t *>(glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY));
            if (src)
            {
                const std::size_t rowBytes = static_cast<std::size_t>(fboSize_) * 4;
                for (int y = 0; y < fboSize_; ++y)
                {
                    std::memcpy(flippedBuffer_.data() + static_cast<std::size_t>(y) * rowBytes,
                                src + static_cast<std::size_t>(fboSize_ - 1 - y) * rowBytes,
                                rowBytes);
                }
                glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
                SDL_UpdateTexture(target.sdlTex, nullptr, flippedBuffer_.data(), static_cast<int>(rowBytes));
                target.hasFrame = true;
            }
        }

        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

        target.pboWriteIdx = readIdx;
        target.pboPrimed = true;

        if (prevWin && prevCtx)
            SDL_GL_MakeCurrent(prevWin, prevCtx);
    }

    bool PetRenderer::measureSilhouette(const PetModel &model, const std::vector<glm::mat4> &jointMatrices,
                                        const std::vector<glm::mat4> &nodeWorldTransforms, float yawDeg,
                                        glm::vec4 &outBox)
    {
        if (!ready_)
            return false;
        SDL_Window *prevWin = SDL_GL_GetCurrentWindow();
        SDL_GLContext prevCtx = SDL_GL_GetCurrentContext();
        SDL_GL_MakeCurrent(glWindow_, glContext_);

        drawModel(model, jointMatrices, nodeWorldTransforms, yawDeg);
        std::vector<std::uint8_t> px(static_cast<std::size_t>(fboSize_) * fboSize_ * 4);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, fboSize_, fboSize_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (prevWin && prevCtx)
            SDL_GL_MakeCurrent(prevWin, prevCtx);

        int x0 = fboSize_, y0 = fboSize_, x1 = -1, y1 = -1;
        for (int y = 0; y < fboSize_; ++y)
            for (int x = 0; x < fboSize_; ++x)
                if (px[(static_cast<std::size_t>(y) * fboSize_ + x) * 4 + 3] > 24)
                {
                    const int row = fboSize_ - 1 - y; // GL rows are bottom-up
                    x0 = std::min(x0, x);
                    x1 = std::max(x1, x);
                    y0 = std::min(y0, row);
                    y1 = std::max(y1, row);
                }
        if (x1 < 0)
            return false;
        const float n = static_cast<float>(fboSize_);
        outBox = {x0 / n, y0 / n, (x1 + 1) / n, (y1 + 1) / n};
        return true;
    }

    void PetRenderer::composite(SDL_Renderer *sdlRenderer, const PetRenderTarget &target,
                                float footX, float footY, float displaySizePx,
                                float scaleX, float scaleY, float leanDeg)
    {
        if (!ready_ || !target.hasFrame || !target.sdlTex)
            return;

        const float w = displaySizePx * scaleX;
        const float h = displaySizePx * scaleY;
        SDL_FRect dst{footX - w * 0.5f, footY - h * kFootPivot, w, h};
        if (std::abs(leanDeg) < 0.01f)
        {
            SDL_RenderTexture(sdlRenderer, target.sdlTex, nullptr, &dst);
            return;
        }
        const SDL_FPoint feet{w * 0.5f, h * kFootPivot};
        SDL_RenderTextureRotated(sdlRenderer, target.sdlTex, nullptr, &dst, leanDeg, &feet, SDL_FLIP_NONE);
    }
} // namespace xell::pets
