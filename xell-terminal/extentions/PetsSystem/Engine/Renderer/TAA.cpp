#include "TAA.hpp"
#include <glad/glad.h>
#include <iostream>
#include <vector>

namespace HuntEngine {

TAA::TAA(int width, int height)
{
    Init(width, height);
    InitShader();
    InitQuad();
}

TAA::~TAA()
{
    Destroy();
}

void TAA::Resize(int width, int height)
{
    if (m_Width == width && m_Height == height) return;
    
    DestroyBuffers();
    Init(width, height);
    m_FirstFrame = true;
}

void TAA::Init(int width, int height)
{
    m_Width = width;
    m_Height = height;
    
    if (width <= 0 || height <= 0) return;

    glGenFramebuffers(2, m_FBO);
    glGenTextures(2, m_ColorTexture);
    glGenTextures(2, m_DepthTexture);
    glGenFramebuffers(2, m_ResolveFBO);
    glGenTextures(2, m_ResolveTexture);

    for (int i = 0; i < 2; i++) {
        glBindFramebuffer(GL_FRAMEBUFFER, m_FBO[i]);

        // Color Buffer
        glBindTexture(GL_TEXTURE_2D, m_ColorTexture[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_ColorTexture[i], 0);

        // Depth Buffer
        glBindTexture(GL_TEXTURE_2D, m_DepthTexture[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_DepthTexture[i], 0);

        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            std::cerr << "TAA Framebuffer is not complete!" << std::endl;
        }
        
        glBindFramebuffer(GL_FRAMEBUFFER, m_ResolveFBO[i]);
        glBindTexture(GL_TEXTURE_2D, m_ResolveTexture[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_ResolveTexture[i], 0);
        
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            std::cerr << "TAA Resolve Framebuffer is not complete!" << std::endl;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void TAA::DestroyBuffers()
{
    if (m_FBO[0]) { glDeleteFramebuffers(2, m_FBO); m_FBO[0] = m_FBO[1] = 0; }
    if (m_ColorTexture[0]) { glDeleteTextures(2, m_ColorTexture); m_ColorTexture[0] = m_ColorTexture[1] = 0; }
    if (m_DepthTexture[0]) { glDeleteTextures(2, m_DepthTexture); m_DepthTexture[0] = m_DepthTexture[1] = 0; }

    if (m_ResolveFBO[0]) { glDeleteFramebuffers(2, m_ResolveFBO); m_ResolveFBO[0] = m_ResolveFBO[1] = 0; }
    if (m_ResolveTexture[0]) { glDeleteTextures(2, m_ResolveTexture); m_ResolveTexture[0] = m_ResolveTexture[1] = 0; }
}

void TAA::Destroy()
{
    DestroyBuffers();

    if (m_QuadVAO) { glDeleteVertexArrays(1, &m_QuadVAO); m_QuadVAO = 0; }
    if (m_QuadVBO) { glDeleteBuffers(1, &m_QuadVBO); m_QuadVBO = 0; }
    if (m_ResolveShader) { glDeleteProgram(m_ResolveShader); m_ResolveShader = 0; }
}

void TAA::InitShader()
{
    const char* vsrc = R"(
        #version 460 core
        layout (location = 0) in vec2 aPos;
        layout (location = 1) in vec2 aTexCoords;
        out vec2 TexCoords;
        void main() {
            gl_Position = vec4(aPos.x, aPos.y, 0.0, 1.0);
            TexCoords = aTexCoords;
        }
    )";

    const char* fsrc = R"(
        #version 460 core
        out vec4 FragColor;
        in vec2 TexCoords;
        
        uniform sampler2D u_CurrentFrame;
        uniform sampler2D u_HistoryFrame;
        uniform sampler2D u_VelocityTexture;
        uniform sampler2D u_DepthTexture;
        
        uniform int u_FirstFrame;
        uniform vec2 u_TexelSize;
        
        layout(std140, binding = 0) uniform CameraEnvData {
            mat4 ViewProjection;
            mat4 PrevViewProjection;
            mat4 UnjitteredViewProjection;
            mat4 UnjitteredViewProjectionInverse;
            mat4 UnjitteredRotOnlyViewProjInverse;
            mat4 PrevRotOnlyViewProj;
            vec4 Jitter;
            vec4 ViewPosition;
            ivec4 LightCounts;
        } u_Camera;
        
        vec3 RGBToYCoCg(vec3 c) {
            return vec3(
                 0.25 * c.r + 0.5 * c.g + 0.25 * c.b,
                 0.5 * c.r - 0.5 * c.b,
                -0.25 * c.r + 0.5 * c.g - 0.25 * c.b
            );
        }

        vec3 YCoCgToRGB(vec3 c) {
            return vec3(
                c.x + c.y - c.z,
                c.x + c.z,
                c.x - c.y - c.z
            );
        }

        float Luminance(vec3 c) {
            return dot(c, vec3(0.2126, 0.7152, 0.0722));
        }

        float HdrWeight(vec3 c) {
            return 1.0 / (1.0 + Luminance(c));
        }

        vec3 TonemapPerceptual(vec3 c) {
            return c / (1.0 + Luminance(c));
        }

        vec3 InverseTonemapPerceptual(vec3 c) {
            return c / max(1.0 - Luminance(c), 0.0001);
        }
        
        void main() {
            vec4 currentColor = texture(u_CurrentFrame, TexCoords);
            if (u_FirstFrame != 0) {
                FragColor = currentColor;
                return;
            }
            
            float depth = texture(u_DepthTexture, TexCoords).r;
            // Velocity Dilation
            float closestDepth = 1.0;
            vec2 closestUV = TexCoords;
            
            for(int y = -1; y <= 1; ++y) {
                for(int x = -1; x <= 1; ++x) {
                    vec2 offset = vec2(x, y) * u_TexelSize;
                    float d = texture(u_DepthTexture, TexCoords + offset).r;
                    if (d < closestDepth) {
                        closestDepth = d;
                        closestUV = TexCoords + offset;
                    }
                }
            }
            vec2 velocity = texture(u_VelocityTexture, closestUV).rg;
            
            vec2 historyUV = TexCoords - velocity;
            
            // Variance clipping in Tonemapped YCoCg
            vec3 m1 = vec3(0.0);
            vec3 m2 = vec3(0.0);
            
            for(int x = -1; x <= 1; ++x) {
                for(int y = -1; y <= 1; ++y) {
                    vec3 c = texture(u_CurrentFrame, TexCoords + vec2(x, y) * u_TexelSize).rgb;
                    vec3 ycocg = RGBToYCoCg(TonemapPerceptual(c));
                    m1 += ycocg;
                    m2 += ycocg * ycocg;
                }
            }
            
            vec3 mu = m1 / 9.0;
            vec3 sigma = sqrt(abs(m2 / 9.0 - mu * mu));
            
            vec3 minColor = mu - 1.25 * sigma;
            vec3 maxColor = mu + 1.25 * sigma;
            
            vec4 historyColor = texture(u_HistoryFrame, historyUV);
            vec3 historyYCoCg = RGBToYCoCg(TonemapPerceptual(historyColor.rgb));
            historyYCoCg = clamp(historyYCoCg, minColor, maxColor);
            vec3 clampedHistoryTM = YCoCgToRGB(historyYCoCg);
            vec3 clampedHistory = InverseTonemapPerceptual(clampedHistoryTM);
            
            // Karis Average Blend
            float wCurr = HdrWeight(currentColor.rgb);
            float wHist = HdrWeight(clampedHistory);
            vec3 blended = (currentColor.rgb * wCurr * 0.05 + clampedHistory * wHist * 0.95) / max(wCurr * 0.05 + wHist * 0.95, 0.0001);
            
            FragColor = vec4(blended, currentColor.a);
        }
    )";

    GLuint vertexShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertexShader, 1, &vsrc, NULL);
    glCompileShader(vertexShader);

    GLuint fragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fragmentShader, 1, &fsrc, NULL);
    glCompileShader(fragmentShader);

    m_ResolveShader = glCreateProgram();
    glAttachShader(m_ResolveShader, vertexShader);
    glAttachShader(m_ResolveShader, fragmentShader);
    glLinkProgram(m_ResolveShader);

    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);
}

void TAA::InitQuad()
{
    float quadVertices[] = { 
        // positions   // texCoords
        -1.0f,  1.0f,  0.0f, 1.0f,
        -1.0f, -1.0f,  0.0f, 0.0f,
         1.0f, -1.0f,  1.0f, 0.0f,

        -1.0f,  1.0f,  0.0f, 1.0f,
         1.0f, -1.0f,  1.0f, 0.0f,
         1.0f,  1.0f,  1.0f, 1.0f
    };
    glGenVertexArrays(1, &m_QuadVAO);
    glGenBuffers(1, &m_QuadVBO);
    glBindVertexArray(m_QuadVAO);
    glBindBuffer(GL_ARRAY_BUFFER, m_QuadVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quadVertices), &quadVertices, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
}

void TAA::BeginFrame()
{
    if (m_Width <= 0 || m_Height <= 0) return;
    
    // Bind current frame's FBO
    glBindFramebuffer(GL_FRAMEBUFFER, m_FBO[m_CurrentIndex]);
    
    // Clear the FBO for the new frame
    glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void TAA::EndFrame(uint32_t currentColorTex, uint32_t velocityTex, uint32_t depthTex)
{
    if (m_Width <= 0 || m_Height <= 0) return;

    // Bind resolve FBO
    glBindFramebuffer(GL_FRAMEBUFFER, m_ResolveFBO[m_CurrentIndex]);
    glViewport(0, 0, m_Width, m_Height);
    glClear(GL_COLOR_BUFFER_BIT); 

    // IMPORTANT: Disable blending! The transparent pass might have left it on, 
    // which causes the TAA output color to be multiplied by its alpha channel,
    // creating persistent black trails where particles (like rain) reduced the FBO alpha!
    glDisable(GL_BLEND);

    glUseProgram(m_ResolveShader);
    
    // Current frame texture
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, currentColorTex);
    glUniform1i(glGetUniformLocation(m_ResolveShader, "u_CurrentFrame"), 0);

    // History frame texture (must be the RESOLVED texture from previous frame)
    int historyIndex = (m_CurrentIndex + 1) % 2;
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_ResolveTexture[historyIndex]);
    glUniform1i(glGetUniformLocation(m_ResolveShader, "u_HistoryFrame"), 1);
    
    // Velocity texture
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, velocityTex);
    glUniform1i(glGetUniformLocation(m_ResolveShader, "u_VelocityTexture"), 2);
    
    // Depth texture
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, depthTex);
    glUniform1i(glGetUniformLocation(m_ResolveShader, "u_DepthTexture"), 3);

    glUniform1i(glGetUniformLocation(m_ResolveShader, "u_FirstFrame"), m_FirstFrame ? 1 : 0);
    glUniform2f(glGetUniformLocation(m_ResolveShader, "u_TexelSize"), 1.0f / m_Width, 1.0f / m_Height);

    // Draw quad
    glBindVertexArray(m_QuadVAO);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);

    m_FirstFrame = false;
    
    // Blitting is now handled by Renderer::FinishFrame() calling BlitToScreen
    
    // Swap index for next frame
    m_CurrentIndex = historyIndex;
}

void TAA::BlitToScreen(int targetFBO, int width, int height)
{
    glDisable(GL_BLEND); // Safety
    int renderedIndex = (m_CurrentIndex + 1) % 2;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_ResolveFBO[renderedIndex]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, targetFBO);
    glBlitFramebuffer(0, 0, m_Width, m_Height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

} // namespace HuntEngine
