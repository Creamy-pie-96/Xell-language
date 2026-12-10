#include "Mesh/Mesh.hpp"
#include "Environment/WaterSystem.hpp"
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include "Renderer.hpp"
#include "Resource/ResourceManager.hpp"
#include <chrono>
#include "Renderer/DebugDraw.hpp"
#include "Texture/Texture2DArray.hpp"
#include <iostream>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <unordered_set>

namespace HuntEngine {
std::function<void()> Renderer::s_WaterDrawCallback = nullptr;
std::function<void(uint32_t, uint32_t, uint32_t, uint32_t)> Renderer::s_UnderwaterCallback = nullptr;

RendererStats Renderer::s_Stats;
bool g_IsContextActive = true;

CameraEnvData Renderer::s_EnvData;
std::shared_ptr<UniformBuffer> Renderer::s_UniformBuffer;
std::shared_ptr<ShaderStorageBuffer> Renderer::s_PointLightSSBO;
std::shared_ptr<ShaderStorageBuffer> Renderer::s_SpotLightSSBO;
std::shared_ptr<ShaderStorageBuffer> Renderer::s_InstanceSSBO;

std::shared_ptr<ShaderStorageBuffer> Renderer::s_BoundingSphereSSBO;
std::shared_ptr<ShaderStorageBuffer> Renderer::s_VisibilitySSBO;
std::shared_ptr<ShaderStorageBuffer> Renderer::s_IndirectCommandSSBO;
uint32_t Renderer::s_CullingComputeShader = 0;
static GLuint s_IndirectCommandBufferID[16] = {0};
static int s_CullingPassIndex = 0;
static GLuint s_VisibilityBufferID[16] = {0};

std::shared_ptr<ShaderStorageBuffer> Renderer::s_MaterialSSBO;
std::unique_ptr<TAA> Renderer::s_TAA;

std::unordered_map<std::shared_ptr<Shader>, 
    std::unordered_map<std::shared_ptr<VertexArray>, Renderer::RenderBatch>> Renderer::s_InstancedQueue;
std::vector<Renderer::TransparentDrawCommand> Renderer::s_TransparentQueue;
std::vector<Renderer::TransparentDrawCommand> Renderer::s_DepthMaskQueue;
static std::vector<std::shared_ptr<Material>> s_GlobalMaterials;
glm::vec3 Renderer::s_CameraPosition = glm::vec3(0.0f);
glm::mat4 Renderer::s_ViewMatrix = glm::mat4(1.0f);
glm::mat4 Renderer::s_ProjectionMatrix = glm::mat4(1.0f);
int Renderer::s_TargetFBO = 0;
int Renderer::s_TargetViewport[4] = {0, 0, 0, 0};

uint32_t Renderer::s_Width = 1280;
uint32_t Renderer::s_Height = 720;
glm::mat4 Renderer::s_PrevViewProjectionMatrix = glm::mat4(1.0f);
glm::mat4 Renderer::s_PrevRotOnlyViewProjMatrix = glm::mat4(1.0f);
glm::mat4 Renderer::s_UnjitteredViewProjection = glm::mat4(1.0f);
glm::vec2 Renderer::s_CurrentJitter = glm::vec2(0.0f);
int Renderer::s_FrameIndex = 0;
bool Renderer::s_ResetHistory = true;
bool Renderer::s_IsFirstFrame = true;
bool Renderer::s_TAAEnabled = true;
float Renderer::s_CloudResolutionScale = 0.5f;
float Renderer::s_CloudDepthThreshold = 50.0f; // Tunable linear depth threshold
uint32_t Renderer::s_HalfResFBO = 0;
uint32_t Renderer::s_HalfResColorTexture = 0;
uint32_t Renderer::s_HalfResDepthTexture = 0;
uint32_t Renderer::s_UpscaleShader = 0;
uint32_t Renderer::s_DebugDepthShader = 0;
uint32_t Renderer::s_DepthDownsampleShader = 0;
std::shared_ptr<Shader> Renderer::s_GodRaysShader = nullptr;
std::shared_ptr<Shader> Renderer::s_GodRaysCompositeShader = nullptr;
uint32_t Renderer::s_GodRaysHalfResFBO = 0;
uint32_t Renderer::s_GodRaysHalfResTexture = 0;
uint32_t Renderer::s_GodRaysFrameIndex = 0;
static bool s_SkyboxPerfEnabled = false;
static Renderer::SkyboxPerfTimings s_LastSkyboxTimings{};

void Renderer::SetSkyboxPerfProfiling(bool enabled) { s_SkyboxPerfEnabled = enabled; }
Renderer::SkyboxPerfTimings Renderer::GetLastSkyboxPerfTimings() { return s_LastSkyboxTimings; }

bool Renderer::s_DebugDepthVisualizer = false; // Temporary debug visualizer flag
float Renderer::s_Exposure = 1.0f;
uint32_t Renderer::s_TonemapShader = 0;
uint32_t Renderer::s_DummyVAO = 0;

uint32_t Renderer::s_MainFBO = 0;
uint32_t Renderer::s_MainColorTexture = 0;
uint32_t Renderer::s_GeometryFBO = 0;
uint32_t Renderer::s_NormalTexture = 0;
uint32_t Renderer::s_VelocityTexture = 0;
uint32_t Renderer::s_GeometryPrepassShader = 0;
uint32_t Renderer::s_DepthTexture = 0;
uint32_t Renderer::s_SceneColorCopy = 0;
uint32_t Renderer::s_SceneDepthCopy = 0;

uint32_t Renderer::s_HiZDepthTexture = 0;
int Renderer::s_HiZMipCount = 0;
uint32_t Renderer::s_WaterSSRAuxTexture = 0;
uint32_t Renderer::s_WaterEnvFallbackTexture = 0;
uint32_t Renderer::s_HalfResSSRTexture = 0;
std::shared_ptr<Shader> Renderer::s_BuildHiZFromDepthShader = nullptr;
std::shared_ptr<Shader> Renderer::s_BuildHiZMipShader = nullptr;
static bool s_WaterSSRStatusChecked = false;

uint32_t Renderer::s_ShadowFBO = 0;
uint32_t Renderer::s_ShadowDepthTextureArray = 0;
uint32_t Renderer::s_ShadowPrepassShader = 0;
std::vector<float> Renderer::s_CascadeLevels = { 10.0f, 30.0f, 100.0f, 300.0f }; // Typical cascade split distances

uint32_t Renderer::s_WaterGroundDepthFBO = 0;
uint32_t Renderer::s_WaterGroundDepthTex = 0;
int Renderer::s_WaterGroundDepthResolution = 0;
glm::vec2 Renderer::s_WaterGroundOrigin = glm::vec2(0.0f);
glm::vec4 Renderer::s_WaterGroundDepthBounds = glm::vec4(0.0f);
glm::vec2 Renderer::s_WaterGroundDepthRange = glm::vec2(100.0f, -120.0f);
uint64_t Renderer::s_PrevWaterGroundHash = 0;
uint64_t Renderer::s_CurrWaterGroundHash = 14695981039346656037ULL;
bool Renderer::s_WaterGroundDepthValid = false;
bool Renderer::s_WaterGroundDepthForceDirty = true;
bool Renderer::s_WaterGroundDepthUpdatedThisFrame = false;

uint32_t Renderer::s_SpotShadowFBO = 0;
uint32_t Renderer::s_SpotShadowTextureArray = 0;
uint32_t Renderer::s_SpotShadowPrepassShader = 0;

uint32_t Renderer::s_PointShadowFBO = 0;
uint32_t Renderer::s_PointShadowTextureArray = 0;
uint32_t Renderer::s_PointShadowPrepassShader = 0;
uint32_t Renderer::s_SSAOFBO = 0;
uint32_t Renderer::s_SSAOTexture = 0;
uint32_t Renderer::s_SSAONoiseTexture = 0;
uint32_t Renderer::s_SSAOShader = 0;
std::vector<glm::vec3> Renderer::s_SSAOKernel;

uint32_t Renderer::s_SSAOBlurFBO = 0;
uint32_t Renderer::s_SSAOBlurTexture = 0;
uint32_t Renderer::s_SSAOBlurShader = 0;

// (removed s_ConfiguredVAOs)
static std::shared_ptr<VertexArray> s_SkyboxVAO;

void Renderer::Init()
{
    s_Stats.VertexCount = 0;
    RenderCommand::Init();
    DebugDraw::Init();

    // Auto-detect resolution from active context if available
    GLFWwindow* currentWindow = glfwGetCurrentContext();
    if (currentWindow) {
        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(currentWindow, &fbW, &fbH);
        if (fbW > 0 && fbH > 0) {
            s_Width = static_cast<uint32_t>(fbW);
            s_Height = static_cast<uint32_t>(fbH);
        }
    }

    s_UniformBuffer = std::make_shared<UniformBuffer>(sizeof(CameraEnvData), 0);
    
    // Initial sizes, will grow dynamically
    s_PointLightSSBO = ShaderStorageBuffer::Create(sizeof(PointLightData) * 4, 1);
    s_SpotLightSSBO = ShaderStorageBuffer::Create(sizeof(SpotLightData) * 4, 2);
    
    s_InstanceSSBO = ShaderStorageBuffer::Create(MAX_INSTANCES_PER_DRAW * 4 * sizeof(InstanceData), 3);
    s_BoundingSphereSSBO = ShaderStorageBuffer::Create(MAX_INSTANCES_PER_DRAW * 4 * sizeof(BoundingSphere), 7);

    for(int i = 0; i < 16; ++i) {
        glGenBuffers(1, &s_IndirectCommandBufferID[i]);
        glGenBuffers(1, &s_VisibilityBufferID[i]);
    }
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, s_IndirectCommandBufferID[0]);
    glBufferData(GL_DRAW_INDIRECT_BUFFER, 1024 * sizeof(DrawElementsIndirectCommand), nullptr, GL_DYNAMIC_DRAW);

    
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, s_VisibilityBufferID[0]);
    glBufferData(GL_SHADER_STORAGE_BUFFER, MAX_INSTANCES_PER_DRAW * 4 * sizeof(uint32_t), nullptr, GL_DYNAMIC_DRAW);

    
    

    s_MaterialSSBO = ShaderStorageBuffer::Create(1024 * sizeof(MaterialData), 8);
    
    LightCullingCompute::Init();
    
    // Setup Skybox VAO (Full-Screen Triangle, 1 triangle to prevent overshading)
    s_SkyboxVAO = VertexArray::Create();
    
    float skyboxVertices[] = {
        // positions (x, y)
        -1.0f, -1.0f,
         3.0f, -1.0f,
        -1.0f,  3.0f,
    };
    
    uint32_t skyboxIndices[] = {
        0, 1, 2
    };
    
    auto skyboxVBO = VertexBuffer::Create(skyboxVertices, sizeof(skyboxVertices));
    skyboxVBO->SetLayout({ { ShaderDataType::Float2, "a_Position" } });
    s_SkyboxVAO->AddVertexBuffer(skyboxVBO);
    
    auto skyboxIBO = IndexBuffer::Create(skyboxIndices, sizeof(skyboxIndices) / sizeof(uint32_t));
    s_SkyboxVAO->SetIndexBuffer(skyboxIBO);
    
    // Default size, will be resized on first window update
    s_TAA = std::make_unique<TAA>(s_Width, s_Height);

    // Setup Upscale Shader
    const char* vsrc = R"(
        #version 460 core
        layout (location = 0) in vec2 aPos;
        out vec2 TexCoords;
        
        void main() {
            gl_Position = vec4(aPos.x, aPos.y, 1.0, 1.0);
            gl_Position.z = gl_Position.w; // Ensure depth is perfectly 1.0
            TexCoords = aPos * 0.5 + 0.5;
        }
    )";
    const char* fsrc = R"(
        #version 460 core
        layout(location = 0) out vec4 FragColor;
        layout(location = 1) out vec2 gVelocity;
        
        in vec2 TexCoords;
        uniform sampler2D u_SkyboxTexture;
        uniform sampler2D u_MainDepth;
        uniform vec2 u_ScreenSize;
        uniform vec2 u_NearFar;
        uniform float u_DepthThreshold;
        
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
        
        float LinearizeDepth(float depth) 
        {
            float z = depth * 2.0 - 1.0; 
            return (2.0 * u_NearFar.x * u_NearFar.y) / (u_NearFar.y + u_NearFar.x - z * (u_NearFar.y - u_NearFar.x));	
        }
        
        
        void main() {
            vec2 texelSize = 1.0 / vec2(textureSize(u_SkyboxTexture, 0));
            
            float centerDepthRaw = texture(u_MainDepth, TexCoords).r;
            float centerDepth = LinearizeDepth(centerDepthRaw);
            
            vec4 resultColor = vec4(0.0);
            float totalWeight = 0.0;
            
            // 3x3 bilateral filter
            for (int y = -1; y <= 1; ++y) {
                for (int x = -1; x <= 1; ++x) {
                    vec2 offset = vec2(float(x), float(y)) * texelSize;
                    vec2 sampleUV = TexCoords + offset;
                    
                    float sampleDepthRaw = texture(u_MainDepth, sampleUV).r;
                    float depthDiff = abs(centerDepthRaw - sampleDepthRaw);
                    
                    // Gaussian spatial weight (simplified)
                    float spatialWeight = exp(-float(x*x + y*y) / 2.0);
                    
                    // Depth weight: depthDiff is raw depth, which is very non-linear.
                    // Instead of linearizing, use a very small dynamic threshold
                    float dynamicThreshold = u_DepthThreshold * 0.001; 
                    float depthWeight = exp(-(depthDiff * depthDiff) / (dynamicThreshold * dynamicThreshold));
                    
                    float weight = spatialWeight * depthWeight;
                    
                    resultColor += texture(u_SkyboxTexture, sampleUV) * weight;
                    totalWeight += weight;
                }
            }
            
            FragColor = resultColor / max(totalWeight, 0.0001);
            
            // Skybox Analytical Velocity
            if (centerDepthRaw == 1.0) {
                vec2 currentNDC = TexCoords * 2.0 - 1.0;
                vec4 clipPos = vec4(currentNDC, 1.0, 1.0);
                
                vec4 worldPos = u_Camera.UnjitteredRotOnlyViewProjInverse * clipPos;
                worldPos /= max(abs(worldPos.w), 0.00001); 
                
                vec4 prevClipPos = u_Camera.PrevRotOnlyViewProj * worldPos;
                prevClipPos /= max(abs(prevClipPos.w), 0.00001); 
                
                gVelocity = (currentNDC - prevClipPos.xy) * 0.5;
            } else {
                gVelocity = vec2(0.0);
            }
        }
    )";
    GLuint vertexShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertexShader, 1, &vsrc, NULL);
    glCompileShader(vertexShader);
    GLuint fragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fragmentShader, 1, &fsrc, NULL);
    glCompileShader(fragmentShader);
    s_UpscaleShader = glCreateProgram();
    glAttachShader(s_UpscaleShader, vertexShader);
    glAttachShader(s_UpscaleShader, fragmentShader);
    glLinkProgram(s_UpscaleShader);
    glDeleteShader(fragmentShader);

    // Setup Debug Depth Shader
    const char* dVsrc = R"(
        #version 460 core
        layout (location = 0) in vec2 aPos;
        out vec2 TexCoords;
        
        void main() {
            gl_Position = vec4(aPos.x, aPos.y, 1.0, 1.0);
            TexCoords = aPos * 0.5 + 0.5;
        }
    )";
    const char* dFsrc = R"(
        #version 460 core
        out vec4 FragColor;
        in vec2 TexCoords;
        uniform sampler2D u_DepthTexture;
        uniform vec2 u_NearFar;
        
        float LinearizeDepth(float depth) 
        {
            float z = depth * 2.0 - 1.0; 
            return (2.0 * u_NearFar.x * u_NearFar.y) / (u_NearFar.y + u_NearFar.x - z * (u_NearFar.y - u_NearFar.x));	
        }
        
        
        void main() {
            float depthRaw = texture(u_DepthTexture, TexCoords).r;
            float depthLinear = LinearizeDepth(depthRaw) / u_NearFar.y;
            FragColor = vec4(vec3(depthLinear), 1.0);
        }
    )";
    GLuint debugVertexShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(debugVertexShader, 1, &dVsrc, NULL);
    glCompileShader(debugVertexShader);
    GLuint debugFragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(debugFragmentShader, 1, &dFsrc, NULL);
    glCompileShader(debugFragmentShader);
    s_DebugDepthShader = glCreateProgram();
    glAttachShader(s_DebugDepthShader, debugVertexShader);
    glAttachShader(s_DebugDepthShader, debugFragmentShader);
    glLinkProgram(s_DebugDepthShader);
    glDeleteShader(debugVertexShader);
    glDeleteShader(debugFragmentShader);
    
    // Setup Depth Downsample Shader
    const char* dsVsrc = R"(
        #version 460 core
        layout (location = 0) in vec2 aPos;
        out vec2 TexCoords;
        
        void main() {
            gl_Position = vec4(aPos.x, aPos.y, 1.0, 1.0);
            TexCoords = aPos * 0.5 + 0.5;
        }
    )";
    const char* dsFsrc = R"(
        #version 460 core
        in vec2 TexCoords;
        uniform sampler2D u_MainDepth;
        
        void main() {
            gl_FragDepth = texture(u_MainDepth, TexCoords).r;
        }
    )";
    GLuint dsVertexShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(dsVertexShader, 1, &dsVsrc, NULL);
    glCompileShader(dsVertexShader);
    GLuint dsFragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(dsFragmentShader, 1, &dsFsrc, NULL);
    glCompileShader(dsFragmentShader);
    s_DepthDownsampleShader = glCreateProgram();
    glAttachShader(s_DepthDownsampleShader, dsVertexShader);
    glAttachShader(s_DepthDownsampleShader, dsFragmentShader);
    glLinkProgram(s_DepthDownsampleShader);
    glDeleteShader(dsVertexShader);
    glDeleteShader(dsFragmentShader);
    
    // Cleanup shared vertex shader from Upscale
    glDeleteShader(vertexShader);

    // Setup Geometry Prepass Shader (Outputs Depth, Normals and Velocity)
    const char* geomVsrc = R"(
        #version 460 core
        invariant gl_Position;
        layout (location = 0) in vec3 a_Position;
        layout (location = 1) in vec3 a_Normal;

        struct InstanceData {
            mat4 modelMatrix;
            mat4 prevModelMatrix;
            mat4 normalMatrix;
            uint materialIndex;
            uint padding[3];
        };
        layout(std430, binding = 3) readonly restrict buffer InstanceBuffer {
            InstanceData u_Instances[];
        };
        layout(std430, binding = 5) readonly restrict buffer VisibilityBuffer {
            uint u_VisibleInstances[];
        };
        uniform mat4 uViewProj; // Actually JitteredViewProj in global UBO or passed? Wait, we need to pass unjittered and prev. Let's use the SceneDataUBO binding.
        uniform mat4 u_ViewMatrix;
        
        // We need SceneDataUBO for the ViewProjection matrices.
        layout(std140, binding = 0) uniform CameraEnvData {
            mat4 ViewProjection; // Jittered
            mat4 PrevViewProjection;
            mat4 UnjitteredViewProjection;
            mat4 UnjitteredViewProjectionInverse;
            mat4 UnjitteredRotOnlyViewProjInverse;
            mat4 PrevRotOnlyViewProj;
            vec4 Jitter;
            vec4 ViewPosition;
            ivec4 LightCounts;
        } u_Camera;

        out vec3 v_ViewNormal;
        out vec4 v_CurrentClipPos;
        out vec4 v_PrevClipPos;
        
        void main() {
            uint data = u_VisibleInstances[gl_InstanceID + gl_BaseInstance];
            uint orig_idx = data & 0x03FFFFFF;
            InstanceData instance = u_Instances[orig_idx];
            
            v_ViewNormal = mat3(u_ViewMatrix) * mat3(instance.normalMatrix) * a_Normal;
            
            vec4 worldPos = instance.modelMatrix * vec4(a_Position, 1.0);
            vec4 prevWorldPos = instance.prevModelMatrix * vec4(a_Position, 1.0);
            
            v_CurrentClipPos = u_Camera.UnjitteredViewProjection * worldPos;
            v_PrevClipPos = u_Camera.PrevViewProjection * prevWorldPos;
            
            gl_Position = u_Camera.ViewProjection * worldPos;
        }
    )";
    
    const char* geomFsrc = R"(
        #version 460 core
        layout (location = 0) out vec4 gNormal;
        layout (location = 1) out vec2 gVelocity;
        
        in vec3 v_ViewNormal;
        in vec4 v_CurrentClipPos;
        in vec4 v_PrevClipPos;
        
        void main() {
            gNormal = vec4(normalize(v_ViewNormal), 1.0);
            
            vec2 currentNDC = (v_CurrentClipPos.xy / max(abs(v_CurrentClipPos.w), 0.00001));
            vec2 prevNDC    = (v_PrevClipPos.xy / max(abs(v_PrevClipPos.w), 0.00001));
            
            // Convert NDC [-1, 1] to UV space [0, 1] velocity
            gVelocity = (currentNDC - prevNDC) * 0.5;
        }
    )";
    
    uint32_t gVertexShader = glCreateShader(GL_VERTEX_SHADER);
    uint32_t gFragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(gVertexShader, 1, &geomVsrc, NULL);
    glShaderSource(gFragmentShader, 1, &geomFsrc, NULL);
    glCompileShader(gVertexShader);
    glCompileShader(gFragmentShader);
    
    s_GeometryPrepassShader = glCreateProgram();
    glAttachShader(s_GeometryPrepassShader, gVertexShader);
    glAttachShader(s_GeometryPrepassShader, gFragmentShader);
    glLinkProgram(s_GeometryPrepassShader);
    


    
    glDeleteShader(gVertexShader);
    glDeleteShader(gFragmentShader);

    // Setup Cascaded Shadow Map FBO and Texture Array
    glGenFramebuffers(1, &s_ShadowFBO);
    glGenTextures(1, &s_ShadowDepthTextureArray);
    glBindTexture(GL_TEXTURE_2D_ARRAY, s_ShadowDepthTextureArray);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT32F, 
                 SHADOW_MAP_RESOLUTION, SHADOW_MAP_RESOLUTION, NUM_CASCADES, 
                 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    float borderColor[] = { 1.0f, 1.0f, 1.0f, 1.0f };
    glTexParameterfv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BORDER_COLOR, borderColor);
    
    glBindFramebuffer(GL_FRAMEBUFFER, s_ShadowFBO);
    glFramebufferTexture(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_ShadowDepthTextureArray, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        std::cerr << "Renderer: Shadow Framebuffer is not complete!" << std::endl;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Setup Spot Shadow Map FBO
    glGenFramebuffers(1, &s_SpotShadowFBO);
    glGenTextures(1, &s_SpotShadowTextureArray);
    glBindTexture(GL_TEXTURE_2D_ARRAY, s_SpotShadowTextureArray);
    // Assuming max 4 spot shadows for now
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT32F, 
                 SPOT_SHADOW_RESOLUTION, SPOT_SHADOW_RESOLUTION, 4, 
                 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    float borderColorSpot[] = { 1.0f, 1.0f, 1.0f, 1.0f };
    glTexParameterfv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BORDER_COLOR, borderColorSpot);
    
    glBindFramebuffer(GL_FRAMEBUFFER, s_SpotShadowFBO);
    glFramebufferTexture(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_SpotShadowTextureArray, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        std::cerr << "Renderer: Spot Shadow Framebuffer is not complete!" << std::endl;
        
    // Setup Point Shadow Map FBO (Cube Map Array)
    glGenFramebuffers(1, &s_PointShadowFBO);
    glGenTextures(1, &s_PointShadowTextureArray);
    glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, s_PointShadowTextureArray);
    // Max 4 point lights * 6 faces = 24 layers. For CUBE_MAP_ARRAY, depth is multiple of 6.
    glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY, 0, GL_DEPTH_COMPONENT32F, 
                 POINT_SHADOW_RESOLUTION, POINT_SHADOW_RESOLUTION, 4 * 6, 
                 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    
    glBindFramebuffer(GL_FRAMEBUFFER, s_PointShadowFBO);
    glFramebufferTexture(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_PointShadowTextureArray, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        std::cerr << "Renderer: Point Shadow Framebuffer is not complete!" << std::endl;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Setup Shadow Prepass Shader
    
    const char* cullComputeSrc = R"(
        #version 460 core
        layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

        struct DrawElementsIndirectCommand {
            uint count;
            uint instanceCount;
            uint firstIndex;
            uint baseVertex;
            uint baseInstance;
        };
        
        layout(std430, binding = 6) restrict buffer IndirectCommandBuffer {
            DrawElementsIndirectCommand u_Commands[];
        };

        struct InstanceData {
            mat4 modelMatrix;
            mat4 prevModelMatrix;
            mat4 normalMatrix;
            uint materialIndex;
            uint padding[3];
        };
        layout(std430, binding = 3) readonly restrict buffer InstanceBuffer {
            InstanceData u_Instances[];
        };

        struct BoundingSphere {
            vec4 centerRadius; // xyz = center, w = radius
        };
        layout(std430, binding = 7) readonly restrict buffer BoundingSphereBuffer {
            BoundingSphere u_Bounds[];
        };

        layout(std430, binding = 5) writeonly restrict buffer VisibilityBuffer {
            uint u_VisibleInstances[];
        };

        // Uniforms defining the culling job
        uniform vec4 u_FrustumPlanes[6]; // For perspective/ortho
        uniform vec3 u_PointLightPos; // For point light
        uniform float u_PointLightRadius;
        uniform int u_CullMode; // 0 = Frustum, 1 = PointLight (6 faces)
        uniform int u_ExcludeWaterDepthFlag = 0;
        uniform uint u_BatchCount; // How many instances in this batch
        uniform uint u_BatchGlobalOffset; // Offset into global bounds buffer
        uniform uint u_CommandIndex; // Which indirect command to update

        void main() {
            uint idx = gl_GlobalInvocationID.x;
            if (idx >= u_BatchCount) return;

            uint global_idx = u_BatchGlobalOffset + idx;
            if (u_ExcludeWaterDepthFlag != 0 && (u_Instances[global_idx].padding[0] & 1u) != 0u) {
                return;
            }
            vec4 bounds = u_Bounds[global_idx].centerRadius;
            vec3 center = bounds.xyz;
            float radius = bounds.w;

            bool visible = true;
            uint bitmask = 0x3F; // Default all 6 faces visible

            if (u_CullMode == 0) {
                // Frustum culling
                for (int i = 0; i < 6; ++i) {
                    if (i == 4) continue; // Drop near-plane culling entirely
                    if (dot(u_FrustumPlanes[i].xyz, center) + u_FrustumPlanes[i].w < -radius) {
                        visible = false;
                        break;
                    }
                }
            } else if (u_CullMode == 1) {
                // Point light 6-face culling
                float dist = distance(center, u_PointLightPos);
                if (dist > u_PointLightRadius + radius) {
                    visible = false;
                } else {
                    bitmask = 0;
                    vec3 dir = center - u_PointLightPos;
                    float r = radius * 1.41421356f; // sqrt(2) for diagonal extension
                    if (dir.x + r >  abs(dir.y) && dir.x + r >  abs(dir.z)) bitmask |= (1 << 0);
                    if (dir.x - r < -abs(dir.y) && dir.x - r < -abs(dir.z)) bitmask |= (1 << 1);
                    if (dir.y + r >  abs(dir.x) && dir.y + r >  abs(dir.z)) bitmask |= (1 << 2);
                    if (dir.y - r < -abs(dir.x) && dir.y - r < -abs(dir.z)) bitmask |= (1 << 3);
                    if (dir.z + r >  abs(dir.x) && dir.z + r >  abs(dir.y)) bitmask |= (1 << 4);
                    if (dir.z - r < -abs(dir.x) && dir.z - r < -abs(dir.y)) bitmask |= (1 << 5);
                    
                    if (bitmask == 0) visible = false;
                }
            }

            if (visible) {
                uint visible_idx = atomicAdd(u_Commands[u_CommandIndex].instanceCount, 1);
                // pack bitmask in top 6 bits, original global index in bottom 26 bits
                uint data = (bitmask << 26) | (global_idx & 0x03FFFFFF);
                u_VisibleInstances[u_Commands[u_CommandIndex].baseInstance + visible_idx] = data;
            }
        }
    )";

    const char* shadowVsrc = R"(
        #version 460 core
        layout (location = 0) in vec3 a_Position;

        struct InstanceData {
            mat4 modelMatrix;
            mat4 prevModelMatrix;
            mat4 normalMatrix;
            uint materialIndex;
            uint padding[3];
        };

        layout(std430, binding = 3) readonly restrict buffer InstanceBuffer {
            InstanceData u_Instances[];
        };
        layout(std430, binding = 5) readonly restrict buffer VisibilityBuffer {
            uint u_VisibleInstances[];
        };

        uniform mat4 u_LightSpaceMatrix;

        
        void main() {
            uint data = u_VisibleInstances[gl_InstanceID + gl_BaseInstance];
            uint orig_idx = data & 0x03FFFFFF;
            InstanceData instance = u_Instances[orig_idx];
            vec4 worldPos = instance.modelMatrix * vec4(a_Position, 1.0);
            gl_Position = u_LightSpaceMatrix * worldPos;
        }
    )";
    
    const char* shadowFsrc = R"(
        #version 460 core
        
        void main() {
            // Depth is automatically written, no color output needed
        }
    )";
    
    uint32_t shadowVertexShader = glCreateShader(GL_VERTEX_SHADER);
    uint32_t shadowFragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(shadowVertexShader, 1, &shadowVsrc, NULL);
    glShaderSource(shadowFragmentShader, 1, &shadowFsrc, NULL);
    glCompileShader(shadowVertexShader);
    glCompileShader(shadowFragmentShader);
    
    s_ShadowPrepassShader = glCreateProgram();
    glAttachShader(s_ShadowPrepassShader, shadowVertexShader);
    glAttachShader(s_ShadowPrepassShader, shadowFragmentShader);
    glLinkProgram(s_ShadowPrepassShader);
    
    glDeleteShader(shadowVertexShader);
    glDeleteShader(shadowFragmentShader);

    // Setup Spot Shadow Prepass Shader (Exact same as Directional, so we can just reuse the source)
    uint32_t spotShadowVS = glCreateShader(GL_VERTEX_SHADER);
    uint32_t spotShadowFS = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(spotShadowVS, 1, &shadowVsrc, NULL);
    glShaderSource(spotShadowFS, 1, &shadowFsrc, NULL);
    glCompileShader(spotShadowVS);
    glCompileShader(spotShadowFS);
    s_SpotShadowPrepassShader = glCreateProgram();
    glAttachShader(s_SpotShadowPrepassShader, spotShadowVS);
    glAttachShader(s_SpotShadowPrepassShader, spotShadowFS);
    glLinkProgram(s_SpotShadowPrepassShader);
    glDeleteShader(spotShadowVS);
    glDeleteShader(spotShadowFS);

    // Setup Point Shadow Prepass Shader
    const char* pointShadowVsrc = R"(
        #version 460 core
        layout (location = 0) in vec3 a_Position;

        struct InstanceData {
            mat4 modelMatrix;
            mat4 prevModelMatrix;
            mat4 normalMatrix;
            uint materialIndex;
            uint padding[3];
        };

        layout(std430, binding = 3) readonly restrict buffer InstanceBuffer {
            InstanceData u_Instances[];
        };
        layout(std430, binding = 5) readonly restrict buffer VisibilityBuffer {
            uint u_VisibleInstances[];
        };

        flat out uint v_Bitmask;
        
        void main() {
            uint data = u_VisibleInstances[gl_InstanceID + gl_BaseInstance];
            uint orig_idx = data & 0x03FFFFFF;
            v_Bitmask = data >> 26;
            gl_Position = u_Instances[orig_idx].modelMatrix * vec4(a_Position, 1.0);
        }
    )";

    const char* pointShadowGsrc = R"(
        #version 460 core
        layout (triangles) in;
        layout (triangle_strip, max_vertices=18) out;

        uniform mat4 u_ShadowMatrices[6];
        uniform int u_Layer;

        flat in uint v_Bitmask[];
        out vec4 FragPos;

        
        void main() {
            for (int face = 0; face < 6; ++face) {
                gl_Layer = (u_Layer * 6) + face; // built-in variable for cubemap face array layer
                for (int i = 0; i < 3; ++i) {
                    FragPos = gl_in[i].gl_Position;
                    gl_Position = u_ShadowMatrices[face] * FragPos;
                    EmitVertex();
                }
                EndPrimitive();
            }
        }
    )";

    const char* pointShadowFsrc = R"(
        #version 460 core
        in vec4 FragPos;
        
        uniform vec3 u_LightPos;
        uniform float u_FarPlane;

        
        void main() {
            float lightDistance = length(FragPos.xyz - u_LightPos);
            lightDistance = lightDistance / u_FarPlane;
            gl_FragDepth = lightDistance;
        }
    )";
    
    uint32_t pointShadowVS = glCreateShader(GL_VERTEX_SHADER);
    uint32_t pointShadowGS = glCreateShader(GL_GEOMETRY_SHADER);
    uint32_t pointShadowFS = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(pointShadowVS, 1, &pointShadowVsrc, NULL);
    glShaderSource(pointShadowGS, 1, &pointShadowGsrc, NULL);
    glShaderSource(pointShadowFS, 1, &pointShadowFsrc, NULL);
    glCompileShader(pointShadowVS);
    glCompileShader(pointShadowGS);
    glCompileShader(pointShadowFS);
    s_PointShadowPrepassShader = glCreateProgram();
    glAttachShader(s_PointShadowPrepassShader, pointShadowVS);
    glAttachShader(s_PointShadowPrepassShader, pointShadowGS);
    glAttachShader(s_PointShadowPrepassShader, pointShadowFS);
    glLinkProgram(s_PointShadowPrepassShader);
    glDeleteShader(pointShadowVS);
    glDeleteShader(pointShadowGS);
    glDeleteShader(pointShadowFS);

    // Setup SSAO Kernel (64 hemisphere samples)
    std::uniform_real_distribution<float> randomFloats(0.0, 1.0);
    std::default_random_engine generator;
    for (unsigned int i = 0; i < 64; ++i) {
        glm::vec3 sample(
            randomFloats(generator) * 2.0 - 1.0, 
            randomFloats(generator) * 2.0 - 1.0, 
            randomFloats(generator) // Half hemisphere (Z > 0)
        );
        sample = glm::normalize(sample);
        sample *= randomFloats(generator);
        
        // Scale samples closer to origin
        float scale = (float)i / 64.0f;
        scale = glm::mix(0.1f, 1.0f, scale * scale);
        sample *= scale;
        s_SSAOKernel.push_back(sample);
    }
    
    // Setup SSAO Noise Texture (4x4 random rotation vectors)
    std::vector<glm::vec3> ssaoNoise;
    for (unsigned int i = 0; i < 16; i++) {
        glm::vec3 noise(
            randomFloats(generator) * 2.0 - 1.0, 
            randomFloats(generator) * 2.0 - 1.0, 
            0.0f);
        ssaoNoise.push_back(noise);
    }
    glGenTextures(1, &s_SSAONoiseTexture);
    glBindTexture(GL_TEXTURE_2D, s_SSAONoiseTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, 4, 4, 0, GL_RGB, GL_FLOAT, &ssaoNoise[0]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    
    // Setup SSAO Shader
    const char* ssaoVsrc = R"(
        #version 460 core
        layout (location = 0) in vec2 aPos;
        out vec2 TexCoords;
        
        void main() {
            gl_Position = vec4(aPos.x, aPos.y, 0.0, 1.0);
            TexCoords = aPos * 0.5 + 0.5;
        }
    )";
    
    const char* ssaoFsrc = R"(
        #version 460 core
        out float FragColor;
        in vec2 TexCoords;

        uniform sampler2D gDepth;
        uniform sampler2D gNormal;
        uniform sampler2D texNoise;

        uniform vec3 samples[32]; // Reduced from 64 to 32 for performance
        uniform mat4 projection;
        uniform vec2 projParams; // x = near, y = far
        uniform vec2 noiseScale;

        int kernelSize = 32;
        float radius = 0.5;
        float bias = 0.025;
        
        // Manual view pos reconstruction - drastically faster than inverse matrix!
        float getViewDepth(vec2 uv) {
            float z_ndc = texture(gDepth, uv).r * 2.0 - 1.0;
            return -(2.0 * projParams.x * projParams.y) / (projParams.y + projParams.x - z_ndc * (projParams.y - projParams.x));
        }

        vec3 getViewPos(vec2 uv) {
            float z_eye = getViewDepth(uv);
            float x_ndc = uv.x * 2.0 - 1.0;
            float y_ndc = uv.y * 2.0 - 1.0;
            
            float x_eye = x_ndc * -z_eye / projection[0][0];
            float y_eye = y_ndc * -z_eye / projection[1][1];
            
            return vec3(x_eye, y_eye, z_eye);
        }

        
        void main() {
            vec3 fragPos = getViewPos(TexCoords);
            if (fragPos.z >= 0.0) { FragColor = 1.0; return; } // Sky or far plane
            
            vec3 normal = normalize(texture(gNormal, TexCoords).rgb);
            // If normal is missing/empty, skip AO (like for the sky)
            if (length(normal) < 0.1) { FragColor = 1.0; return; }

            vec3 randomVec = normalize(texture(texNoise, TexCoords * noiseScale).xyz);
            
            vec3 tangent = normalize(randomVec - normal * dot(randomVec, normal));
            vec3 bitangent = cross(normal, tangent);
            mat3 TBN = mat3(tangent, bitangent, normal);
            
            float occlusion = 0.0;
            for(int i = 0; i < kernelSize; ++i) {
                vec3 samplePos = TBN * samples[i]; // From tangent to view-space
                samplePos = fragPos + samplePos * radius; 
                
                vec4 offset = vec4(samplePos, 1.0);
                offset = projection * offset; // to clip-space
                offset.xyz /= offset.w; // perspective divide
                offset.xyz = offset.xyz * 0.5 + 0.5; // to range 0.0 - 1.0
                
                // Extremely fast depth fetch!
                float sampleDepth = getViewDepth(offset.xy);
                
                // Range check & accumulate
                float rangeCheck = smoothstep(0.0, 1.0, radius / abs(fragPos.z - sampleDepth));
                occlusion += (sampleDepth >= samplePos.z + bias ? 1.0 : 0.0) * rangeCheck;           
            }
            occlusion = 1.0 - (occlusion / float(kernelSize));
            FragColor = occlusion;
        }
    )";
    
    uint32_t svShader = glCreateShader(GL_VERTEX_SHADER);
    uint32_t sfShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(svShader, 1, &ssaoVsrc, NULL);
    glShaderSource(sfShader, 1, &ssaoFsrc, NULL);
    glCompileShader(svShader);
    glCompileShader(sfShader);
    
    s_CullingComputeShader = glCreateProgram();
    GLuint cullCS = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(cullCS, 1, &cullComputeSrc, NULL);
    glCompileShader(cullCS);
    glAttachShader(s_CullingComputeShader, cullCS);
    glLinkProgram(s_CullingComputeShader);
    glDeleteShader(cullCS);

    s_SSAOShader = glCreateProgram();
    glAttachShader(s_SSAOShader, svShader);
    glAttachShader(s_SSAOShader, sfShader);
    glLinkProgram(s_SSAOShader);
    glDeleteShader(svShader);
    glDeleteShader(sfShader);

    // Setup SSAO Blur Shader
    const char* blurFsrc = R"(
        #version 460 core
        out float FragColor;
        in vec2 TexCoords;
        uniform sampler2D ssaoInput;
        
        void main() {
            vec2 texelSize = 1.0 / vec2(textureSize(ssaoInput, 0));
            float result = 0.0;
            for (int x = -2; x < 2; ++x) {
                for (int y = -2; y < 2; ++y) {
                    vec2 offset = vec2(float(x), float(y)) * texelSize;
                    result += texture(ssaoInput, TexCoords + offset).r;
                }
            }
            FragColor = result / 16.0;
        }
    )";
    
    uint32_t bVShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(bVShader, 1, &ssaoVsrc, NULL);
    glCompileShader(bVShader);

    uint32_t bfShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(bfShader, 1, &blurFsrc, NULL);
    glCompileShader(bfShader);
    s_SSAOBlurShader = glCreateProgram();
    glAttachShader(s_SSAOBlurShader, bVShader); 
    glAttachShader(s_SSAOBlurShader, bfShader);
    glLinkProgram(s_SSAOBlurShader);
    glDeleteShader(bVShader);
    glDeleteShader(bfShader);

    // Setup Tonemap Shader
    const char* tonemapVert = R"(
        #version 460 core
        out vec2 TexCoords;
        void main() {
            float x = -1.0 + float((gl_VertexID & 1) << 2);
            float y = -1.0 + float((gl_VertexID & 2) << 1);
            TexCoords = vec2((x+1.0)*0.5, (y+1.0)*0.5);
            gl_Position = vec4(x, y, 0.0, 1.0);
        }
    )";
    
    const char* tonemapFrag = R"(
        #version 460 core
        in vec2 TexCoords;
        out vec4 FragColor;
        layout(binding = 0) uniform sampler2D u_HDRTexture;
        uniform float u_Exposure;

        // ACES Fitted
        vec3 ACESFilm(vec3 x) {
            float a = 2.51f;
            float b = 0.03f;
            float c = 2.43f;
            float d = 0.59f;
            float e = 0.14f;
            return clamp((x*(a*x+b))/(x*(c*x+d)+e), 0.0, 1.0);
        }

        void main() {
            vec3 color = texture(u_HDRTexture, TexCoords).rgb;
            color *= u_Exposure;
            color = ACESFilm(color);
            // Gamma encode
            color = pow(color, vec3(1.0 / 2.2));
            FragColor = vec4(color, 1.0);
        }
    )";
    
    GLuint tmVS = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(tmVS, 1, &tonemapVert, NULL);
    glCompileShader(tmVS);
    GLuint tmFS = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(tmFS, 1, &tonemapFrag, NULL);
    glCompileShader(tmFS);
    s_TonemapShader = glCreateProgram();
    glAttachShader(s_TonemapShader, tmVS);
    glAttachShader(s_TonemapShader, tmFS);
    glLinkProgram(s_TonemapShader);
    glDeleteShader(tmVS);
    glDeleteShader(tmFS);

    glGenVertexArrays(1, &s_DummyVAO);

    s_GodRaysShader = std::make_shared<Shader>("Utility/shader/sky/GodRays.vert", "Utility/shader/sky/GodRays.frag", true);
    s_GodRaysCompositeShader = std::make_shared<Shader>("Utility/shader/sky/GodRays.vert", "Utility/shader/sky/GodRaysComposite.frag", true);
    s_BuildHiZFromDepthShader = Shader::CreateCompute("Utility/shader/water/BuildHiZ.comp", true, { "HIZ_PASS_FROM_DEPTH" });
    s_BuildHiZMipShader = Shader::CreateCompute("Utility/shader/water/BuildHiZ.comp", true);

    // Initialize FBOs with active window size
    OnWindowResize(s_Width, s_Height);
}

void Renderer::Shutdown()
{
    g_IsContextActive = false;
    
    if (s_DummyVAO) {
        glDeleteVertexArrays(1, &s_DummyVAO);
        s_DummyVAO = 0;
    }
    
    if (s_HalfResFBO) glDeleteFramebuffers(1, &s_HalfResFBO);
    if (s_HalfResColorTexture) glDeleteTextures(1, &s_HalfResColorTexture);
    if (s_HalfResDepthTexture) glDeleteTextures(1, &s_HalfResDepthTexture);
    if (s_GodRaysHalfResFBO) { glDeleteFramebuffers(1, &s_GodRaysHalfResFBO); s_GodRaysHalfResFBO = 0; }
    if (s_GodRaysHalfResTexture) { glDeleteTextures(1, &s_GodRaysHalfResTexture); s_GodRaysHalfResTexture = 0; }
    s_WaterSSRStatusChecked = false;
    if (s_UpscaleShader) glDeleteProgram(s_UpscaleShader);
    if (s_DebugDepthShader) glDeleteProgram(s_DebugDepthShader);
    if (s_DepthDownsampleShader) glDeleteProgram(s_DepthDownsampleShader);
    
    if (s_MainFBO) glDeleteFramebuffers(1, &s_MainFBO);
    if (s_DepthTexture) glDeleteTextures(1, &s_DepthTexture);
    
    if (s_GeometryFBO) glDeleteFramebuffers(1, &s_GeometryFBO);
    if (s_NormalTexture) glDeleteTextures(1, &s_NormalTexture);
    if (s_GeometryPrepassShader) glDeleteProgram(s_GeometryPrepassShader);

    if (s_HiZDepthTexture) { glDeleteTextures(1, &s_HiZDepthTexture); s_HiZDepthTexture = 0; }
    if (s_WaterSSRAuxTexture) { glDeleteTextures(1, &s_WaterSSRAuxTexture); s_WaterSSRAuxTexture = 0; }
    if (s_WaterEnvFallbackTexture) { glDeleteTextures(1, &s_WaterEnvFallbackTexture); s_WaterEnvFallbackTexture = 0; }
    if (s_HalfResSSRTexture) { glDeleteTextures(1, &s_HalfResSSRTexture); s_HalfResSSRTexture = 0; }
    s_HiZMipCount = 0;

    if (s_WaterGroundDepthFBO) { glDeleteFramebuffers(1, &s_WaterGroundDepthFBO); s_WaterGroundDepthFBO = 0; }
    if (s_WaterGroundDepthTex) { glDeleteTextures(1, &s_WaterGroundDepthTex); s_WaterGroundDepthTex = 0; }
    s_WaterGroundDepthResolution = 0;
    s_WaterGroundDepthValid = false;
    s_WaterGroundDepthForceDirty = true;
    s_WaterGroundDepthUpdatedThisFrame = false;
    s_PrevWaterGroundHash = 0;
    
    LightCullingCompute::Shutdown();
    DebugDraw::Shutdown();
    
    s_TAA.reset();
    s_SkyboxVAO.reset();
    s_GodRaysShader.reset();
    s_GodRaysCompositeShader.reset();
    s_BuildHiZFromDepthShader.reset();
    s_BuildHiZMipShader.reset();
    s_UniformBuffer.reset();
    s_PointLightSSBO.reset();
    s_SpotLightSSBO.reset();
    s_InstanceSSBO.reset();
    s_BoundingSphereSSBO.reset();
    s_MaterialSSBO.reset();
    
    for(int i = 0; i < 16; ++i) {
        if (s_IndirectCommandBufferID[i]) glDeleteBuffers(1, &s_IndirectCommandBufferID[i]);
        if (s_VisibilityBufferID[i]) glDeleteBuffers(1, &s_VisibilityBufferID[i]);
        s_IndirectCommandBufferID[i] = 0;
        s_VisibilityBufferID[i] = 0;
    }
    Texture2DArray::ShutdownGlobalFallbackArray();
    s_InstancedQueue.clear();
    s_TransparentQueue.clear();
    s_DepthMaskQueue.clear();
}

void Renderer::OnWindowResize(uint32_t width, uint32_t height)
{
    if (width == 0 || height == 0) return;
    s_Width = width;
    s_Height = height;
    s_ResetHistory = true;

    if (s_TAA) s_TAA->Resize(width, height);
    RenderCommand::SetViewport(0, 0, width, height);

    // Recreate half-res FBO
    if (s_HalfResFBO) glDeleteFramebuffers(1, &s_HalfResFBO);
    if (s_HalfResColorTexture) glDeleteTextures(1, &s_HalfResColorTexture);
    if (s_HalfResDepthTexture) glDeleteTextures(1, &s_HalfResDepthTexture);

    uint32_t cloudW = std::max((uint32_t)1, (uint32_t)(width * s_CloudResolutionScale));
    uint32_t cloudH = std::max((uint32_t)1, (uint32_t)(height * s_CloudResolutionScale));

    glGenFramebuffers(1, &s_HalfResFBO);
    glGenTextures(1, &s_HalfResColorTexture);
    glGenTextures(1, &s_HalfResDepthTexture);
    glBindFramebuffer(GL_FRAMEBUFFER, s_HalfResFBO);

    glBindTexture(GL_TEXTURE_2D, s_HalfResColorTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, cloudW, cloudH, 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_HalfResColorTexture, 0);

    glBindTexture(GL_TEXTURE_2D, s_HalfResDepthTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, cloudW, cloudH, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s_HalfResDepthTexture, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Recreate half-res God Rays FBO (color-only)
    if (s_GodRaysHalfResFBO) { glDeleteFramebuffers(1, &s_GodRaysHalfResFBO); s_GodRaysHalfResFBO = 0; }
    if (s_GodRaysHalfResTexture) { glDeleteTextures(1, &s_GodRaysHalfResTexture); s_GodRaysHalfResTexture = 0; }

    const uint32_t godW = std::max(1u, width / 2u);
    const uint32_t godH = std::max(1u, height / 2u);

    glGenFramebuffers(1, &s_GodRaysHalfResFBO);
    glGenTextures(1, &s_GodRaysHalfResTexture);
    glBindFramebuffer(GL_FRAMEBUFFER, s_GodRaysHalfResFBO);

    glBindTexture(GL_TEXTURE_2D, s_GodRaysHalfResTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, static_cast<GLsizei>(godW), static_cast<GLsizei>(godH), 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_GodRaysHalfResTexture, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);

    const GLenum godRaysStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (godRaysStatus != GL_FRAMEBUFFER_COMPLETE) {
        std::cerr << "[Renderer] ERROR: GodRaysHalfResFBO incomplete on resize (status=0x"
                  << std::hex << godRaysStatus << std::dec << ")\n";
        glDeleteFramebuffers(1, &s_GodRaysHalfResFBO);
        s_GodRaysHalfResFBO = 0;
        glDeleteTextures(1, &s_GodRaysHalfResTexture);
        s_GodRaysHalfResTexture = 0;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    s_WaterSSRStatusChecked = false;

    // Recreate Main FBO and Geometry FBO
    if (s_MainFBO) glDeleteFramebuffers(1, &s_MainFBO);
    if (s_MainColorTexture) glDeleteTextures(1, &s_MainColorTexture);
    if (s_DepthTexture) glDeleteTextures(1, &s_DepthTexture);
    if (s_GeometryFBO) glDeleteFramebuffers(1, &s_GeometryFBO);
    if (s_NormalTexture) glDeleteTextures(1, &s_NormalTexture);
    
    
    if (s_SceneColorCopy) glDeleteTextures(1, &s_SceneColorCopy);
    if (s_SceneDepthCopy) glDeleteTextures(1, &s_SceneDepthCopy);
    
    glGenTextures(1, &s_SceneColorCopy);
    glBindTexture(GL_TEXTURE_2D, s_SceneColorCopy);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    
    glGenTextures(1, &s_SceneDepthCopy);
    glBindTexture(GL_TEXTURE_2D, s_SceneDepthCopy);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, width, height, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    
    glGenFramebuffers(1, &s_MainFBO);
    glGenTextures(1, &s_MainColorTexture);
    glGenTextures(1, &s_DepthTexture);
    glBindFramebuffer(GL_FRAMEBUFFER, s_MainFBO);
    
    
    glBindTexture(GL_TEXTURE_2D, s_MainColorTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_MainColorTexture, 0);

    glBindTexture(GL_TEXTURE_2D, s_DepthTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, width, height, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s_DepthTexture, 0);
    
    // We want to be able to draw/read color for the opaque pass
    // Wait, s_VelocityTexture is generated after s_MainFBO. We will attach it after it is generated!
    // Just set draw buffers for now
    uint32_t attachments[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    glDrawBuffers(2, attachments);
    
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (s_SSAOFBO) glDeleteFramebuffers(1, &s_SSAOFBO);
    if (s_SSAOTexture) glDeleteTextures(1, &s_SSAOTexture);
    if (s_SSAOBlurFBO) glDeleteFramebuffers(1, &s_SSAOBlurFBO);
    if (s_SSAOBlurTexture) glDeleteTextures(1, &s_SSAOBlurTexture);

    // Setup Geometry FBO
    glGenFramebuffers(1, &s_GeometryFBO);
    glGenTextures(1, &s_NormalTexture);
    glGenTextures(1, &s_VelocityTexture);
    glBindFramebuffer(GL_FRAMEBUFFER, s_GeometryFBO);
    
    glBindTexture(GL_TEXTURE_2D, s_NormalTexture);
    // RGB16F is sufficient for normals (better than RGB8 for precision during SSAO)
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_NormalTexture, 0);

    // Velocity Buffer (RG16F is enough for screen space velocity)
    glBindTexture(GL_TEXTURE_2D, s_VelocityTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, width, height, 0, GL_RG, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, s_VelocityTexture, 0);
    
    // Also attach velocity texture to Main FBO so Upscale shader can write to it
    glBindFramebuffer(GL_FRAMEBUFFER, s_MainFBO);
    
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, s_VelocityTexture, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, s_GeometryFBO); // Rebind geometry
    
    // Attach the exact SAME depth texture as the Main FBO
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s_DepthTexture, 0);
    
    uint32_t gAttachments[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    glDrawBuffers(2, gAttachments);
    
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Setup SSAO FBO (Half-Res)
    uint32_t ssaoWidth = std::max((uint32_t)1, width / 2);
    uint32_t ssaoHeight = std::max((uint32_t)1, height / 2);
    
    glGenFramebuffers(1, &s_SSAOFBO);
    glGenTextures(1, &s_SSAOTexture);
    glBindFramebuffer(GL_FRAMEBUFFER, s_SSAOFBO);
    glBindTexture(GL_TEXTURE_2D, s_SSAOTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RED, ssaoWidth, ssaoHeight, 0, GL_RED, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_SSAOTexture, 0);
    glDrawBuffers(1, gAttachments);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Setup SSAO Blur FBO (Half-Res)
    glGenFramebuffers(1, &s_SSAOBlurFBO);
    glGenTextures(1, &s_SSAOBlurTexture);
    glBindFramebuffer(GL_FRAMEBUFFER, s_SSAOBlurFBO);
    glBindTexture(GL_TEXTURE_2D, s_SSAOBlurTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RED, ssaoWidth, ssaoHeight, 0, GL_RED, GL_FLOAT, nullptr);
    // Use GL_LINEAR for upsampling back to full-res!
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_SSAOBlurTexture, 0);
    glDrawBuffers(1, gAttachments);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Recreate Hi-Z min-depth pyramid and Water SSR intermediate textures
    if (s_HiZDepthTexture) { glDeleteTextures(1, &s_HiZDepthTexture); s_HiZDepthTexture = 0; }
    if (s_WaterSSRAuxTexture) { glDeleteTextures(1, &s_WaterSSRAuxTexture); s_WaterSSRAuxTexture = 0; }
    if (s_WaterEnvFallbackTexture) { glDeleteTextures(1, &s_WaterEnvFallbackTexture); s_WaterEnvFallbackTexture = 0; }
    if (s_HalfResSSRTexture) { glDeleteTextures(1, &s_HalfResSSRTexture); s_HalfResSSRTexture = 0; }

    const uint32_t halfW = std::max(1u, width / 2);
    const uint32_t halfH = std::max(1u, height / 2);
    s_HiZMipCount = 1 + static_cast<int>(std::floor(std::log2(std::max(halfW, halfH))));

    auto createStorageTexture2D = [](uint32_t& tex, GLenum internalFormat, int levels, uint32_t texW, uint32_t texH, GLenum minFilter, GLenum magFilter) {
        glCreateTextures(GL_TEXTURE_2D, 1, &tex);
        glTextureStorage2D(tex, levels, internalFormat, static_cast<GLsizei>(texW), static_cast<GLsizei>(texH));
        glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, minFilter);
        glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, magFilter);
        glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };

    createStorageTexture2D(s_HiZDepthTexture, GL_R32F, s_HiZMipCount, halfW, halfH, GL_NEAREST_MIPMAP_NEAREST, GL_NEAREST);
    createStorageTexture2D(s_WaterSSRAuxTexture, GL_RGBA16F, 1, width, height, GL_NEAREST, GL_NEAREST);
    createStorageTexture2D(s_WaterEnvFallbackTexture, GL_RGBA16F, 1, width, height, GL_NEAREST, GL_NEAREST);
    createStorageTexture2D(s_HalfResSSRTexture, GL_RGBA16F, 1, halfW, halfH, GL_LINEAR, GL_LINEAR);
}

void Renderer::BuildHiZPyramid()
{
    if (s_HiZDepthTexture == 0 || s_SceneDepthCopy == 0 || s_HiZMipCount <= 0 || s_Width == 0 || s_Height == 0) {
        return;
    }
    if (!s_BuildHiZFromDepthShader || !s_BuildHiZFromDepthShader->isValid() ||
        !s_BuildHiZMipShader || !s_BuildHiZMipShader->isValid()) {
        return;
    }

    const uint32_t halfW = std::max(1u, s_Width / 2);
    const uint32_t halfH = std::max(1u, s_Height / 2);

    // Mip 0: downsample full-res scene depth copy into half-res min-depth Hi-Z mip 0
    s_BuildHiZFromDepthShader->use();
    glBindTextureUnit(0, s_SceneDepthCopy);
    s_BuildHiZFromDepthShader->setInt("u_SrcDepth", 0);
    glBindImageTexture(1, s_HiZDepthTexture, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
    const GLint fromDepthDstSizeLoc = glGetUniformLocation(s_BuildHiZFromDepthShader->getID(), "u_DstSize");
    glUniform2i(fromDepthDstSizeLoc, static_cast<GLint>(halfW), static_cast<GLint>(halfH));
    s_BuildHiZFromDepthShader->dispatchCompute((halfW + 15) / 16, (halfH + 15) / 16, 1, false);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

    // Mips 1 .. s_HiZMipCount - 1: conservative min-depth reduction
    if (s_HiZMipCount > 1) {
        s_BuildHiZMipShader->use();
        const GLint mipDstSizeLoc = glGetUniformLocation(s_BuildHiZMipShader->getID(), "u_DstSize");
        for (int mip = 1; mip < s_HiZMipCount; ++mip) {
            const uint32_t dstW = std::max(1u, halfW >> mip);
            const uint32_t dstH = std::max(1u, halfH >> mip);
            glBindImageTexture(0, s_HiZDepthTexture, mip - 1, GL_FALSE, 0, GL_READ_ONLY, GL_R32F);
            glBindImageTexture(1, s_HiZDepthTexture, mip, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
            glUniform2i(mipDstSizeLoc, static_cast<GLint>(dstW), static_cast<GLint>(dstH));
            s_BuildHiZMipShader->dispatchCompute((dstW + 15) / 16, (dstH + 15) / 16, 1, false);
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
        }
    }

    glBindImageTexture(0, 0, 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32F);
    glBindImageTexture(1, 0, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
    glBindTextureUnit(0, 0);
    glUseProgram(0);
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void Renderer::BeginWaterSSRAttachments()
{
    if (s_MainFBO == 0 || s_WaterSSRAuxTexture == 0 || s_WaterEnvFallbackTexture == 0) {
        return;
    }

    const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    glClearTexImage(s_WaterSSRAuxTexture, 0, GL_RGBA, GL_FLOAT, clearColor);

    glBindFramebuffer(GL_FRAMEBUFFER, s_MainFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, s_WaterSSRAuxTexture, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT3, GL_TEXTURE_2D, s_WaterEnvFallbackTexture, 0);

    const GLenum bufs[4] = {
        GL_COLOR_ATTACHMENT0,
        GL_COLOR_ATTACHMENT1,
        GL_COLOR_ATTACHMENT2,
        GL_COLOR_ATTACHMENT3
    };
    glDrawBuffers(4, bufs);

    if (!s_WaterSSRStatusChecked) {
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            std::cerr << "[Renderer] ERROR: MainFBO incomplete in BeginWaterSSRAttachments (status=0x"
                      << std::hex << status << std::dec << ")\n";
        }
        s_WaterSSRStatusChecked = true;
    }
}

void Renderer::EndWaterSSRAttachments()
{
    if (s_MainFBO == 0) {
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, s_MainFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT3, GL_TEXTURE_2D, 0, 0);

    const GLenum bufs[2] = {
        GL_COLOR_ATTACHMENT0,
        GL_COLOR_ATTACHMENT1
    };
    glDrawBuffers(2, bufs);
}

void Renderer::SetCloudResolutionScale(float scale)
{
    s_CloudResolutionScale = std::clamp(scale, 0.1f, 1.0f);
    if (s_Width > 0 && s_Height > 0) {
        OnWindowResize(s_Width, s_Height);
    }
}

const RendererStats& Renderer::GetStats()
{
    return s_Stats;
}

void Renderer::ResetStats()
{
    s_Stats.VertexCount = 0;
}

static float GetHaltonSequence(int index, int base) {
    float f = 1.0f;
    float r = 0.0f;
    while (index > 0) {
        f = f / static_cast<float>(base);
        r = r + f * static_cast<float>(index % base);
        index = index / base;
    }
    return r;
}

void Renderer::EnsureWaterGroundDepthResources(int resolution)
{
    if (resolution <= 0) return;
    if (s_WaterGroundDepthFBO != 0 && s_WaterGroundDepthTex != 0 && s_WaterGroundDepthResolution == resolution) {
        return;
    }

    if (s_WaterGroundDepthFBO) {
        glDeleteFramebuffers(1, &s_WaterGroundDepthFBO);
        s_WaterGroundDepthFBO = 0;
    }
    if (s_WaterGroundDepthTex) {
        glDeleteTextures(1, &s_WaterGroundDepthTex);
        s_WaterGroundDepthTex = 0;
    }

    glGenFramebuffers(1, &s_WaterGroundDepthFBO);
    glGenTextures(1, &s_WaterGroundDepthTex);
    glBindTexture(GL_TEXTURE_2D, s_WaterGroundDepthTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, resolution, resolution, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindFramebuffer(GL_FRAMEBUFFER, s_WaterGroundDepthFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, s_WaterGroundDepthTex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        std::cerr << "[Renderer] ERROR: WaterGroundDepthFBO is not complete!\n";
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);

    s_WaterGroundDepthResolution = resolution;
    s_WaterGroundDepthValid = false;
}

void Renderer::BeginScene(const Camera& camera, const CameraEnvData& envData,
                          const std::vector<PointLightData>& pointLights,
                          const std::vector<SpotLightData>& spotLights)
{
    s_CurrWaterGroundHash = 14695981039346656037ULL;
    s_WaterGroundDepthUpdatedThisFrame = false;
    glDepthMask(GL_TRUE);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s_TargetFBO);
    glGetIntegerv(GL_VIEWPORT, s_TargetViewport);
    if (s_TAA && s_TAAEnabled) s_TAA->BeginFrame();
    
    s_SceneMinAABB = glm::vec3(std::numeric_limits<float>::max());
    s_SceneMaxAABB = glm::vec3(std::numeric_limits<float>::lowest());
    
    // TAA Jitter and Matrices
    bool historyJustReset = false;
    if (s_ResetHistory) {
        s_FrameIndex = 0;
        s_IsFirstFrame = true;
        if (s_TAA && s_TAAEnabled) s_TAA->SetFirstFrame(); 
        s_ResetHistory = false;
        historyJustReset = true;
    } else {
        s_IsFirstFrame = false;
    }

    if (s_TAA && s_TAAEnabled) {
        s_FrameIndex = (s_FrameIndex + 1) % 16;
        float haltonX = GetHaltonSequence(s_FrameIndex + 1, 2) - 0.5f;
        float haltonY = GetHaltonSequence(s_FrameIndex + 1, 3) - 0.5f;
        s_CurrentJitter = glm::vec2(haltonX * 2.0f / s_Width, haltonY * 2.0f / s_Height);
    } else {
        s_CurrentJitter = glm::vec2(0.0f);
    }

    glm::mat4 viewMatrix = camera.getViewMatrix();
    glm::mat4 projMatrix = camera.getProjectionMatrix();
    
    glm::mat4 unjitteredProj = projMatrix;
    glm::mat4 jitteredProj = projMatrix;
    jitteredProj[2][0] += s_CurrentJitter.x;
    jitteredProj[2][1] += s_CurrentJitter.y;
    
    glm::mat4 unjitteredVP = unjitteredProj * viewMatrix;
    glm::mat4 jitteredVP = jitteredProj * viewMatrix;
    
    // Rotation only for Skybox
    glm::mat3 rotOnlyView3 = glm::mat3(viewMatrix);
    glm::mat4 rotOnlyView = glm::mat4(rotOnlyView3);
    glm::mat4 unjitteredRotOnlyVP = unjitteredProj * rotOnlyView;

    if (historyJustReset) {
        s_PrevViewProjectionMatrix = unjitteredVP;
        s_PrevRotOnlyViewProjMatrix = unjitteredRotOnlyVP;
    }

    s_EnvData = envData;
    s_EnvData.ViewProjection = jitteredVP;
    s_EnvData.PrevViewProjection = s_PrevViewProjectionMatrix;
    s_EnvData.UnjitteredViewProjection = unjitteredVP;
    s_EnvData.UnjitteredViewProjectionInverse = glm::inverse(unjitteredVP);
    s_EnvData.UnjitteredRotOnlyViewProjInverse = glm::inverse(unjitteredRotOnlyVP);
    s_EnvData.PrevRotOnlyViewProj = s_PrevRotOnlyViewProjMatrix;
    s_EnvData.Jitter = glm::vec4(s_CurrentJitter, 0.0f, 0.0f);
    
    s_EnvData.ViewPosition = glm::vec4(camera.getPosition(), 1.0f);
    s_CameraPosition = camera.getPosition();
    s_ViewMatrix = viewMatrix;
    s_ProjectionMatrix = jitteredProj;
    
    s_CamFov = camera.getFoV();
    s_CamAspect = camera.getAspectRatio();
    s_CamNear = camera.getNear();
    s_CamFar = camera.getFar();
    // CSM calculation moved to EndScene
    
    s_CurrentPointLights = pointLights;
    s_CurrentSpotLights = spotLights;
}

void Renderer::EndScene()
{
    // Fix Feedback Loops: Unbind all textures that might be attached to FBOs!
    for (int i = 0; i < 16; ++i) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, 0);
    }


    // --- STEP -1: Calculate CSM Matrices based on Scene AABB ---
    if (s_EnvData.dirLight.direction.w > 0.5f) {
        // Calculate World-Space Scene AABB from instances
        glm::vec3 minAABB = s_SceneMinAABB;
        glm::vec3 maxAABB = s_SceneMaxAABB;
        
        if (minAABB.x == std::numeric_limits<float>::max()) {
            minAABB = glm::vec3(-100.0f);
            maxAABB = glm::vec3(100.0f);
        }

        s_EnvData.CascadeDistances = glm::vec4(s_CascadeLevels[0], s_CascadeLevels[1], s_CascadeLevels[2], s_CascadeLevels[3]);
        s_EnvData.ShadowParams = glm::ivec4(1, NUM_CASCADES, SHADOW_MAP_RESOLUTION, 0);
        
        std::vector<float> cascadeSplits = { s_CamNear, s_CascadeLevels[0], s_CascadeLevels[1], s_CascadeLevels[2], s_CascadeLevels[3] };
        glm::vec3 lightDir = glm::normalize(glm::vec3(-s_EnvData.dirLight.direction));
        
        for (int i = 0; i < NUM_CASCADES; ++i) {
            float cNear = cascadeSplits[i];
            float cFar = cascadeSplits[i+1];
            
            glm::mat4 proj = glm::perspective(glm::radians(s_CamFov), s_CamAspect, cNear, cFar);
            glm::mat4 invCam = glm::inverse(proj * s_ViewMatrix);
            
            std::vector<glm::vec4> corners;
            for (unsigned int x = 0; x < 2; ++x) {
                for (unsigned int y = 0; y < 2; ++y) {
                    for (unsigned int z = 0; z < 2; ++z) {
                        glm::vec4 pt = invCam * glm::vec4(2.0f * x - 1.0f, 2.0f * y - 1.0f, 2.0f * z - 1.0f, 1.0f);
                        corners.push_back(pt / pt.w);
                    }
                }
            }
            
            glm::vec3 center = glm::vec3(0.0f);
            for (const auto& v : corners) center += glm::vec3(v);
            center /= corners.size();
            
            glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);
            if (glm::abs(glm::dot(lightDir, up)) > 0.999f) up = glm::vec3(0.0f, 0.0f, 1.0f);
            glm::mat4 lightView = glm::lookAt(center + lightDir * 500.0f, center, up);
            
            float minX = std::numeric_limits<float>::max();
            float maxX = std::numeric_limits<float>::lowest();
            float minY = std::numeric_limits<float>::max();
            float maxY = std::numeric_limits<float>::lowest();
            
            // X and Y bounds depend strictly on the camera frustum corners so we don't waste horizontal space
            for (const auto& v : corners) {
                glm::vec4 trf = lightView * v;
                minX = std::min(minX, trf.x);
                maxX = std::max(maxX, trf.x);
                minY = std::min(minY, trf.y);
                maxY = std::max(maxY, trf.y);
            }
            
            // Z bounds depend on the entire scene AABB (which casters can cast into this frustum)
            float minZ = std::numeric_limits<float>::max();
            float maxZ = std::numeric_limits<float>::lowest();
            
            glm::vec3 aabbCorners[8] = {
                glm::vec3(minAABB.x, minAABB.y, minAABB.z),
                glm::vec3(maxAABB.x, minAABB.y, minAABB.z), // Note: maxAABB.x
                glm::vec3(minAABB.x, maxAABB.y, minAABB.z),
                glm::vec3(maxAABB.x, maxAABB.y, minAABB.z),
                glm::vec3(minAABB.x, minAABB.y, maxAABB.z),
                glm::vec3(maxAABB.x, minAABB.y, maxAABB.z),
                glm::vec3(minAABB.x, maxAABB.y, maxAABB.z),
                glm::vec3(maxAABB.x, maxAABB.y, maxAABB.z)
            };
            
            for (int j = 0; j < 8; ++j) {
                // fix maxAABB typo here inline
                glm::vec3 c = aabbCorners[j];
                if(j == 1 || j == 3 || j == 5 || j == 7) c.x = maxAABB.x;
                
                glm::vec4 trf = lightView * glm::vec4(c, 1.0f);
                minZ = std::min(minZ, trf.z);
                maxZ = std::max(maxZ, trf.z);
            }
            
            float zNear = -maxZ;
            float zFar = -minZ;
            
            glm::mat4 lightProj = glm::ortho(minX, maxX, minY, maxY, zNear, zFar);
            s_EnvData.LightSpaceMatrices[i] = lightProj * lightView;
        }
    } else {
        s_EnvData.ShadowParams.x = 0;
    }
    
    s_UniformBuffer->SetData(&s_EnvData, sizeof(CameraEnvData));

    // Upload Global Materials ONCE per frame
    if (!s_GlobalMaterials.empty()) {
        static std::vector<MaterialData> matData;
        matData.clear();
        matData.reserve(s_GlobalMaterials.size());
        for (const auto& mat : s_GlobalMaterials) {
            matData.push_back(mat->GetMaterialData());
        }
        uint32_t offset = s_MaterialSSBO->SetDataDynamic(matData.data(), matData.size() * sizeof(MaterialData));
        s_MaterialSSBO->BindRangeRelative(offset, matData.size() * sizeof(MaterialData));
    } else {
        s_MaterialSSBO->Bind();
    }

            glDisable(GL_BLEND); // Fix: Ensure blending is off for opaque passes
    // --- STEP 0: Upload All Instance Data & Build Indirect Commands ---
    std::vector<DrawElementsIndirectCommand> commands;
    std::vector<InstanceData> allInstances;
    std::vector<BoundingSphere> allBounds;
    uint32_t cmdIndex = 0;
    uint32_t globalInstanceOffset = 0;

    for (auto& [shader, vaoMap] : s_InstancedQueue) {
        for (auto& [vao, batch] : vaoMap) {
            if (batch.Instances.empty()) continue;
            batch.CommandIndex = cmdIndex++;
            batch.GlobalInstanceOffset = globalInstanceOffset;
            batch.IndexCount = vao->GetIndexBuffer()->GetCount();
            
            // instanceCount is 0, compute shader will increment it
            commands.push_back({batch.IndexCount, 0, 0, 0, globalInstanceOffset});
            
            allInstances.insert(allInstances.end(), batch.Instances.begin(), batch.Instances.end());
            allBounds.insert(allBounds.end(), batch.BoundingSpheres.begin(), batch.BoundingSpheres.end());
            globalInstanceOffset += batch.Instances.size();
        }
    }
    
    if (!allInstances.empty()) {
        uint32_t instOffset = s_InstanceSSBO->SetDataDynamic(allInstances.data(), allInstances.size() * sizeof(InstanceData));
        uint32_t boundsOffset = s_BoundingSphereSSBO->SetDataDynamic(allBounds.data(), allBounds.size() * sizeof(BoundingSphere));
        
        // Bind relative so compute and vertex shaders see base array starting from 0
        s_InstanceSSBO->BindRangeRelative(instOffset, allInstances.size() * sizeof(InstanceData));
        s_BoundingSphereSSBO->BindRangeRelative(boundsOffset, allBounds.size() * sizeof(BoundingSphere));
    }
    
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, s_VisibilityBufferID[0]);
    
    s_CullingPassIndex = 0;
    auto DispatchCulling = [&]([[maybe_unused]] const char* passName, const glm::mat4* frustumProjView, const glm::vec3* pointPos, float pointRadius, int cullMode, bool excludeWaterDepth = false) {
        if (commands.empty()) return;
        GLuint currentCmdBuf = s_IndirectCommandBufferID[s_CullingPassIndex];
        GLuint currentVisBuf = s_VisibilityBufferID[s_CullingPassIndex];
        
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, currentCmdBuf);
        glBufferData(GL_SHADER_STORAGE_BUFFER, commands.size() * sizeof(DrawElementsIndirectCommand), commands.data(), GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, currentCmdBuf);
        
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, currentVisBuf);
        glBufferData(GL_SHADER_STORAGE_BUFFER, MAX_INSTANCES_PER_DRAW * 4 * sizeof(uint32_t), nullptr, GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, currentVisBuf);
        
        GLint previousProgram = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
        glUseProgram(s_CullingComputeShader);
        if (cullMode == 0 && frustumProjView) {
            glm::mat4 m = *frustumProjView;
            glm::vec4 planes[6] = {
                glm::vec4(m[0][3] + m[0][0], m[1][3] + m[1][0], m[2][3] + m[2][0], m[3][3] + m[3][0]), // Left
                glm::vec4(m[0][3] - m[0][0], m[1][3] - m[1][0], m[2][3] - m[2][0], m[3][3] - m[3][0]), // Right
                glm::vec4(m[0][3] + m[0][1], m[1][3] + m[1][1], m[2][3] + m[2][1], m[3][3] + m[3][1]), // Bottom
                glm::vec4(m[0][3] - m[0][1], m[1][3] - m[1][1], m[2][3] - m[2][1], m[3][3] - m[3][1]), // Top
                glm::vec4(m[0][3] + m[0][2], m[1][3] + m[1][2], m[2][3] + m[2][2], m[3][3] + m[3][2]), // Near
                glm::vec4(m[0][3] - m[0][2], m[1][3] - m[1][2], m[2][3] - m[2][2], m[3][3] - m[3][2])  // Far
            };
            for (int i = 0; i < 6; ++i) {
                float length = glm::length(glm::vec3(planes[i]));
                if (length > 0.0001f) {
                    planes[i] /= length;
                }
            }
            glUniform4fv(glGetUniformLocation(s_CullingComputeShader, "u_FrustumPlanes"), 6, glm::value_ptr(planes[0]));
        } else if (cullMode == 1) {
            glUniform3fv(glGetUniformLocation(s_CullingComputeShader, "u_PointLightPos"), 1, glm::value_ptr(*pointPos));
            glUniform1f(glGetUniformLocation(s_CullingComputeShader, "u_PointLightRadius"), pointRadius);
        }
        glUniform1i(glGetUniformLocation(s_CullingComputeShader, "u_CullMode"), cullMode);
        glUniform1i(glGetUniformLocation(s_CullingComputeShader, "u_ExcludeWaterDepthFlag"), excludeWaterDepth ? 1 : 0);
        
        for (const auto& [shader, vaoMap] : s_InstancedQueue) {
            for (const auto& [vao, batch] : vaoMap) {
                if (batch.Instances.empty()) continue;
                glUniform1ui(glGetUniformLocation(s_CullingComputeShader, "u_BatchCount"), batch.Instances.size());
                glUniform1ui(glGetUniformLocation(s_CullingComputeShader, "u_BatchGlobalOffset"), batch.GlobalInstanceOffset);
                glUniform1ui(glGetUniformLocation(s_CullingComputeShader, "u_CommandIndex"), batch.CommandIndex);
                glDispatchCompute((batch.Instances.size() + 63) / 64, 1, 1);
            }
        }
        glMemoryBarrier(GL_COMMAND_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT);
        glUseProgram(previousProgram);
    };

    auto DrawIndirect = [&](bool checkDoubleSided = false) {
        if (commands.empty()) return;
        GLuint currentCmdBuf = s_IndirectCommandBufferID[s_CullingPassIndex];
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, currentCmdBuf);
        for (const auto& [shader, vaoMap] : s_InstancedQueue) {
            for (const auto& [vao, batch] : vaoMap) {
                if (batch.Instances.empty()) continue;
                
                if (checkDoubleSided) {
                    uint32_t matIdx = batch.Instances[0].MaterialIndex;
                    bool isDoubleSided = false;
                    if (matIdx < s_GlobalMaterials.size()) {
                        isDoubleSided = s_GlobalMaterials[matIdx]->IsDoubleSided();
                    }
                    if (isDoubleSided) {
                        glDisable(GL_CULL_FACE);
                    } else {
                        glEnable(GL_CULL_FACE);
                        glCullFace(GL_BACK);
                    }
                }
                
                vao->Bind();
                glDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, (void*)(batch.CommandIndex * sizeof(DrawElementsIndirectCommand)));
            }
        }
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        s_CullingPassIndex++;
        
        if (checkDoubleSided) {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
        }
    };

    // --- STEP 0.4: Top-Down Orthographic Water Ground-Depth Pass (Deadzone & Hash Cached) ---
    if (WaterSystem::GetWaterBodyCount() > 0) {
        const auto& wfSettings = WaterSystem::GetScalabilitySettings();
        const float wfExtent = std::max(wfSettings.WaterFieldExtent, 1.0f);
        const int wfRes = std::max(wfSettings.WaterFieldResolution, 64);
        const int orthoRes = std::clamp(wfRes, 256, 1024);
        const float wfTexelSize = wfExtent / static_cast<float>(wfRes);
        const float deadzone = std::clamp(wfExtent * 0.03125f, 8.0f, 24.0f);
        const float orthoExtent = wfExtent + 2.0f * deadzone;

        const glm::vec2 camXZ(s_CameraPosition.x, s_CameraPosition.z);
        const glm::vec2 snappedOrigin = glm::floor(camXZ / wfTexelSize) * wfTexelSize;

        const bool resolutionChanged = (s_WaterGroundDepthResolution != orthoRes);
        const bool hashChanged = (s_CurrWaterGroundHash != s_PrevWaterGroundHash);
        const bool outsideDeadzone = !s_WaterGroundDepthValid ||
            (std::abs(camXZ.x - s_WaterGroundOrigin.x) > deadzone) ||
            (std::abs(camXZ.y - s_WaterGroundOrigin.y) > deadzone);
        const bool extentChanged = (std::abs(s_WaterGroundDepthBounds.z - orthoExtent) > 1e-3f);

        if (s_WaterGroundDepthForceDirty || !s_WaterGroundDepthValid ||
            resolutionChanged || hashChanged || outsideDeadzone || extentChanged) {
            EnsureWaterGroundDepthResources(orthoRes);
            s_WaterGroundOrigin = snappedOrigin;

            const bool hasValidAABB = (s_SceneMinAABB.x <= s_SceneMaxAABB.x);
            const float topY = hasValidAABB ? std::max(s_SceneMaxAABB.y + 10.0f, 100.0f) : 100.0f;
            const float bottomY = hasValidAABB ? std::min(s_SceneMinAABB.y - 10.0f, -120.0f) : -120.0f;
            const float halfOrtho = orthoExtent * 0.5f;
            const float invDepthSpan = 1.0f / std::max(topY - bottomY, 1.0f);

            // Explicit top-down orthographic projection: world XZ -> UV [0, 1], Y in [topY, bottomY] -> depth [0, 1]
            glm::mat4 orthoVP(1.0f);
            orthoVP[0][0] = 1.0f / halfOrtho;
            orthoVP[1][1] = 0.0f;
            orthoVP[2][1] = 1.0f / halfOrtho;
            orthoVP[3][0] = -snappedOrigin.x / halfOrtho;
            orthoVP[3][1] = -snappedOrigin.y / halfOrtho;
            orthoVP[1][2] = -2.0f * invDepthSpan;
            orthoVP[2][2] = 0.0f;
            orthoVP[3][2] = (topY + bottomY) * invDepthSpan;

            glBindFramebuffer(GL_FRAMEBUFFER, s_WaterGroundDepthFBO);
            glViewport(0, 0, orthoRes, orthoRes);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDepthMask(GL_TRUE);
            glClearDepth(1.0);
            glClear(GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LESS);
            glDisable(GL_CULL_FACE);

            if (!commands.empty()) {
                glUseProgram(s_ShadowPrepassShader);
                glUniformMatrix4fv(glGetUniformLocation(s_ShadowPrepassShader, "u_LightSpaceMatrix"), 1, GL_FALSE, glm::value_ptr(orthoVP));
                s_CullingPassIndex = 0;
                DispatchCulling("WaterGroundDepth", &orthoVP, nullptr, 0.0f, 0, true);
                DrawIndirect(false);
                s_CullingPassIndex = 0;
            }

            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);

            s_WaterGroundDepthBounds = glm::vec4(snappedOrigin.x - halfOrtho, snappedOrigin.y - halfOrtho, orthoExtent, orthoExtent);
            s_WaterGroundDepthRange = glm::vec2(topY, bottomY);
            s_PrevWaterGroundHash = s_CurrWaterGroundHash;
            s_WaterGroundDepthValid = true;
            s_WaterGroundDepthForceDirty = false;
            s_WaterGroundDepthUpdatedThisFrame = true;
        }
    }

    // --- STEP 0.5: Cascaded Shadow Mapping Pass ---
    if (s_EnvData.ShadowParams.x > 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, s_ShadowFBO);
        glViewport(0, 0, SHADOW_MAP_RESOLUTION, SHADOW_MAP_RESOLUTION);
        glUseProgram(s_ShadowPrepassShader);
        
        glDepthMask(GL_TRUE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.5f, 10.0f);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        
        for (int i = 0; i < NUM_CASCADES; ++i) {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_ShadowDepthTextureArray, 0, i);
            glClear(GL_DEPTH_BUFFER_BIT);
        }
        
        for (int i = 0; i < NUM_CASCADES; ++i) {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_ShadowDepthTextureArray, 0, i);
            glUniformMatrix4fv(glGetUniformLocation(s_ShadowPrepassShader, "u_LightSpaceMatrix"), 1, GL_FALSE, glm::value_ptr(s_EnvData.LightSpaceMatrices[i]));
            
            DispatchCulling("CSM Pass", &s_EnvData.LightSpaceMatrices[i], nullptr, 0.0f, 0);
            
            glDisable(GL_CULL_FACE); // Simplified double sided check. Can optimize later.
            DrawIndirect();
        }
        
        glDisable(GL_POLYGON_OFFSET_FILL);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
    }

    // --- STEP 0.6: Spot Light Shadow Pass ---
    if (s_EnvData.LightCounts.y > 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, s_SpotShadowFBO);
        glViewport(0, 0, SPOT_SHADOW_RESOLUTION, SPOT_SHADOW_RESOLUTION);
        glUseProgram(s_SpotShadowPrepassShader);
        
        glDepthMask(GL_TRUE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.5f, 10.0f);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        
        int spotIndex = 0;
        for (int i = 0; i < s_EnvData.LightCounts.y; ++i) {
            if (s_CurrentSpotLights[i].position.w < 0.5f) continue;
            if (spotIndex >= 4) { s_CurrentSpotLights[i].shadowParams.x = 0.0f; continue; }
            
            s_CurrentSpotLights[i].shadowParams.x = 1.0f;
            s_CurrentSpotLights[i].shadowParams.y = spotIndex;
            
            float outerCutOff = acos(s_CurrentSpotLights[i].cutoffs.y);
            glm::mat4 lightProj = glm::perspective(outerCutOff * 2.0f, 1.0f, 0.1f, 100.0f);
            glm::vec3 pos = glm::vec3(s_CurrentSpotLights[i].position);
            glm::vec3 dir = glm::vec3(s_CurrentSpotLights[i].direction);
            glm::mat4 lightView = glm::lookAt(pos, pos + dir, abs(dir.y) > 0.999f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f));
            s_CurrentSpotLights[i].lightSpaceMatrix = lightProj * lightView;
            
            glUniformMatrix4fv(glGetUniformLocation(s_SpotShadowPrepassShader, "u_LightSpaceMatrix"), 1, GL_FALSE, &s_CurrentSpotLights[i].lightSpaceMatrix[0][0]);
            
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_SpotShadowTextureArray, 0, spotIndex);
            glClear(GL_DEPTH_BUFFER_BIT);
            
            DispatchCulling("Spot Pass", &s_CurrentSpotLights[i].lightSpaceMatrix, nullptr, 0.0f, 0);
            
            glEnable(GL_CULL_FACE);
            glCullFace(GL_FRONT);
            DrawIndirect();
            
            spotIndex++;
        }
        
        glDisable(GL_POLYGON_OFFSET_FILL);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
    }
    
    // --- STEP 0.7: Point Light Shadow Pass ---
    if (s_EnvData.LightCounts.x > 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, s_PointShadowFBO);
        glViewport(0, 0, POINT_SHADOW_RESOLUTION, POINT_SHADOW_RESOLUTION);
        glUseProgram(s_PointShadowPrepassShader);
        
        glDepthMask(GL_TRUE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.5f, 10.0f);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        
        int shadowMatricesLoc = glGetUniformLocation(s_PointShadowPrepassShader, "u_ShadowMatrices");
        int lightPosLoc = glGetUniformLocation(s_PointShadowPrepassShader, "u_LightPos");
        int farPlaneLoc = glGetUniformLocation(s_PointShadowPrepassShader, "u_FarPlane");
        int layerLoc = glGetUniformLocation(s_PointShadowPrepassShader, "u_Layer");
        
        int pointIndex = 0;
        for (int i = 0; i < s_EnvData.LightCounts.x; ++i) {
            if (s_CurrentPointLights[i].position.w < 0.5f) continue;
            if (pointIndex >= 4) { s_CurrentPointLights[i].shadowParams.x = 0.0f; continue; }
            
            float farPlane = 100.0f; 
            s_CurrentPointLights[i].shadowParams.x = 1.0f;
            s_CurrentPointLights[i].shadowParams.y = pointIndex;
            s_CurrentPointLights[i].shadowParams.z = farPlane;
            
            glm::vec3 lightPos = glm::vec3(s_CurrentPointLights[i].position);
            glm::mat4 shadowProj = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, farPlane);
            
            std::vector<glm::mat4> shadowTransforms = {
                shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3( 1.0, 0.0, 0.0), glm::vec3(0.0,-1.0, 0.0)),
                shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3(-1.0, 0.0, 0.0), glm::vec3(0.0,-1.0, 0.0)),
                shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3( 0.0, 1.0, 0.0), glm::vec3(0.0, 0.0, 1.0)),
                shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3( 0.0,-1.0, 0.0), glm::vec3(0.0, 0.0,-1.0)),
                shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3( 0.0, 0.0, 1.0), glm::vec3(0.0,-1.0, 0.0)),
                shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3( 0.0, 0.0,-1.0), glm::vec3(0.0,-1.0, 0.0))
            };
            
            glUniformMatrix4fv(shadowMatricesLoc, 6, GL_FALSE, &shadowTransforms[0][0][0]);
            glUniform3fv(lightPosLoc, 1, &lightPos[0]);
            glUniform1f(farPlaneLoc, farPlane);
            glUniform1i(layerLoc, pointIndex);
            
            glFramebufferTexture(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_PointShadowTextureArray, 0);
            for (int face = 0; face < 6; ++face) {
                glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_PointShadowTextureArray, 0, pointIndex * 6 + face);
                glClear(GL_DEPTH_BUFFER_BIT);
            }
            glFramebufferTexture(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_PointShadowTextureArray, 0);
            
            DispatchCulling("Point Pass", nullptr, &lightPos, farPlane, 1);
            
            glEnable(GL_CULL_FACE);
            glCullFace(GL_FRONT);
            DrawIndirect();
            
            pointIndex++;
        }
        
        glDisable(GL_POLYGON_OFFSET_FILL);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
    }
    
    // --- STEP 0.8: Upload SSBOs ---
    if (!s_CurrentPointLights.empty()) {
        uint32_t offset = s_PointLightSSBO->SetDataDynamic(s_CurrentPointLights.data(), s_CurrentPointLights.size() * sizeof(PointLightData));
        s_PointLightSSBO->BindRangeRelative(offset, s_CurrentPointLights.size() * sizeof(PointLightData));
    } else {
        s_PointLightSSBO->Bind();
    }
    
    if (!s_CurrentSpotLights.empty()) {
        uint32_t offset = s_SpotLightSSBO->SetDataDynamic(s_CurrentSpotLights.data(), s_CurrentSpotLights.size() * sizeof(SpotLightData));
        s_SpotLightSSBO->BindRangeRelative(offset, s_CurrentSpotLights.size() * sizeof(SpotLightData));
    } else {
        s_SpotLightSSBO->Bind();
    }

    // --- STEP 1: Geometry Prepass (Depth + View-Space Normals) ---
    glBindFramebuffer(GL_FRAMEBUFFER, s_GeometryFBO);
    glViewport(0, 0, s_Width, s_Height);
    
    
    float userClearColor[4];
    glGetFloatv(GL_COLOR_CLEAR_VALUE, userClearColor);
    
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    
    glUseProgram(s_GeometryPrepassShader);
    glUniformMatrix4fv(glGetUniformLocation(s_GeometryPrepassShader, "u_ViewMatrix"), 1, GL_FALSE, &s_ViewMatrix[0][0]);
    
    glm::mat4 camVP = s_ProjectionMatrix * s_ViewMatrix;
    glUniformMatrix4fv(glGetUniformLocation(s_GeometryPrepassShader, "uViewProj"), 1, GL_FALSE, glm::value_ptr(camVP));
    DispatchCulling("Geometry Prepass", &camVP, nullptr, 0.0f, 0);
    DrawIndirect(true);
    
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    // --- STEP 2: SSAO Generation ---
    glBindFramebuffer(GL_FRAMEBUFFER, s_SSAOFBO);
    glViewport(0, 0, std::max((uint32_t)1, s_Width / 2), std::max((uint32_t)1, s_Height / 2));
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(s_SSAOShader);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_DepthTexture);
    glUniform1i(glGetUniformLocation(s_SSAOShader, "gDepth"), 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_NormalTexture);
    glUniform1i(glGetUniformLocation(s_SSAOShader, "gNormal"), 1);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, s_SSAONoiseTexture);
    glUniform1i(glGetUniformLocation(s_SSAOShader, "texNoise"), 2);

    glUniform3fv(glGetUniformLocation(s_SSAOShader, "samples"), 32, (const float*)s_SSAOKernel.data());
    glUniformMatrix4fv(glGetUniformLocation(s_SSAOShader, "projection"), 1, GL_FALSE, &s_ProjectionMatrix[0][0]);
    glUniform2f(glGetUniformLocation(s_SSAOShader, "noiseScale"), (float)(s_Width / 2) / 4.0f, (float)(s_Height / 2) / 4.0f);

    float nearPlane = 0.1f;
    float farPlane = 1000.0f;
    glUniform2f(glGetUniformLocation(s_SSAOShader, "projParams"), nearPlane, farPlane);

    s_SkyboxVAO->Bind();
    RenderCommand::DrawIndexed(s_SkyboxVAO);

    // --- STEP 2.5: SSAO Blur Pass ---
    glBindFramebuffer(GL_FRAMEBUFFER, s_SSAOBlurFBO);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(s_SSAOBlurShader);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_SSAOTexture);
    glUniform1i(glGetUniformLocation(s_SSAOBlurShader, "ssaoInput"), 0);

    s_SkyboxVAO->Bind();
    RenderCommand::DrawIndexed(s_SkyboxVAO);
    
    // --- STEP 3: Light Culling Compute ---
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    LightCullingCompute::Dispatch(s_DepthTexture, glm::vec2(s_Width, s_Height), s_ProjectionMatrix, s_ViewMatrix, s_EnvData.LightCounts.x);

    // --- STEP 4: Main Opaque Pass ---
    glBindFramebuffer(GL_FRAMEBUFFER, s_MainFBO);
    
    glViewport(0, 0, s_Width, s_Height);
    
    
    // Set draw buffers to 1 so DefaultShader doesn't crash on AMD when it only outputs to location=0
    uint32_t mainDrawBuffers[1] = { GL_COLOR_ATTACHMENT0 };
    glDrawBuffers(1, mainDrawBuffers);
    
    // Only clear the color attachment 0 (the HDR buffer), preserve attachment 1 (Velocity)
    glClearBufferfv(GL_COLOR, 0, userClearColor);
    // Don't clear depth here since it was already populated by geometry prepass
    // Actually wait, depth mask is false below anyway, but let's be explicit
    // glClear(GL_COLOR_BUFFER_BIT); // REMOVED to protect velocity buffer
    
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);

    // Re-dispatch culling for the camera so VisibilityBuffer contains the Main Pass results
    DispatchCulling("Main Pass", &camVP, nullptr, 0.0f, 0);

    if (!commands.empty()) {
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, s_IndirectCommandBufferID[s_CullingPassIndex]);
        auto waterSSBO = WaterSystem::GetWaterRegistrySSBO();
        if (waterSSBO) {
            waterSSBO->Bind();
        }
        
        for (auto shaderIt = s_InstancedQueue.begin(); shaderIt != s_InstancedQueue.end(); ++shaderIt) {
            auto shader = shaderIt->first;
            shader->use();
            shader->setVec2("u_ScreenSize", glm::vec2(s_Width, s_Height));
            shader->setInt("u_BodyCount", (int)WaterSystem::GetWaterBodyCount());
            shader->setFloat("u_UnderwaterVisibility", WaterSystem::GetScalabilitySettings().UnderwaterVisibility);
            
            glActiveTexture(GL_TEXTURE10);
            glBindTexture(GL_TEXTURE_2D, s_SSAOBlurTexture);
            shader->setInt("u_SSAOTexture", 10);
            
            glActiveTexture(GL_TEXTURE11);
            glBindTexture(GL_TEXTURE_2D_ARRAY, s_ShadowDepthTextureArray);
            shader->setInt("u_ShadowMap", 11);
            
            glActiveTexture(GL_TEXTURE12);
            glBindTexture(GL_TEXTURE_2D_ARRAY, s_SpotShadowTextureArray);
            shader->setInt("u_SpotShadowMap", 12);
            
            glActiveTexture(GL_TEXTURE13);
            glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, s_PointShadowTextureArray);
            shader->setInt("u_PointShadowMap", 13);
            
            Texture2DArray* fallbackArray = Texture2DArray::GetGlobalFallbackArray();
            if (fallbackArray) {
                fallbackArray->bind(10);
                shader->setInt("u_FallbackTextureArray", 10);
            }
            
            for (auto vaoIt = shaderIt->second.begin(); vaoIt != shaderIt->second.end(); ++vaoIt) {
                auto& batch = vaoIt->second;
                if (batch.Instances.empty()) continue;
                
                uint32_t matIdx = batch.Instances[0].MaterialIndex;
                bool isDoubleSided = false;
                if (matIdx < s_GlobalMaterials.size()) {
                    isDoubleSided = s_GlobalMaterials[matIdx]->IsDoubleSided();
                }
                if (isDoubleSided) {
                    glDisable(GL_CULL_FACE);
                } else {
                    glEnable(GL_CULL_FACE);
                    glCullFace(GL_BACK);
                }
                
                vaoIt->first->Bind();
                glDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, (void*)(batch.CommandIndex * sizeof(DrawElementsIndirectCommand)));
                
                batch.Instances.clear();
                batch.BoundingSpheres.clear();
            }
        }
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
    }
    
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
}



void Renderer::DrawTransparentQueue()
{
    if (s_TransparentQueue.empty() && !s_WaterDrawCallback) return;

    
    // --- NEW: Copy Scene Depth and Color for Refraction/Extinction ---
    glCopyImageSubData(s_MainColorTexture, GL_TEXTURE_2D, 0, 0, 0, 0,
                       s_SceneColorCopy, GL_TEXTURE_2D, 0, 0, 0, 0,
                       s_Width, s_Height, 1);
    glCopyImageSubData(s_DepthTexture, GL_TEXTURE_2D, 0, 0, 0, 0,
                       s_SceneDepthCopy, GL_TEXTURE_2D, 0, 0, 0, 0,
                       s_Width, s_Height, 1);
    
    glBindFramebuffer(GL_FRAMEBUFFER, s_MainFBO);
    
    glViewport(0, 0, s_Width, s_Height);

    // Render depth-only masks (e.g. open boat hull caps) BEFORE water so hardware depth test rejects interior water.
    if (!s_DepthMaskQueue.empty()) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE); // Write depth
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE); // No color
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);

        for (const auto& cmd : s_DepthMaskQueue) {
            auto shader = cmd.material->GetShader();
            shader->use();
            
            MaterialData matData = cmd.material->GetMaterialData();
            uint32_t matOffset = s_MaterialSSBO->SetDataDynamic(&matData, sizeof(MaterialData));
            s_MaterialSSBO->BindRangeRelative(matOffset, sizeof(MaterialData));
            
            InstanceData data;
            data.ModelMatrix = cmd.transform;
            data.PrevModelMatrix = cmd.transform;
            data.NormalMatrix = glm::transpose(glm::inverse(glm::mat3(cmd.transform)));
            data.MaterialIndex = 0; 
            uint32_t instOffset = s_InstanceSSBO->SetDataDynamic(&data, sizeof(InstanceData));
            s_InstanceSSBO->BindRangeRelative(instOffset, sizeof(InstanceData));

            cmd.vertexArray->Bind();
            RenderCommand::DrawIndexed(cmd.vertexArray);
        }
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
    }

    if (s_WaterDrawCallback) s_WaterDrawCallback();

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE); // Don't write to depth buffer for transparent objects


    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Set draw buffers to 1 so transparent passes don't crash AMD drivers
    
        // Bind Scene Color and Depth for Water
        glActiveTexture(GL_TEXTURE10);
        glBindTexture(GL_TEXTURE_2D, s_SceneDepthCopy);
        
        glActiveTexture(GL_TEXTURE11);
        glBindTexture(GL_TEXTURE_2D, s_SceneColorCopy);
        
        uint32_t transDrawBuffers[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
        glDrawBuffers(2, transDrawBuffers); // 1 is velocity
    

    // Draw Transparent Queue
    glDisable(GL_CULL_FACE); // Fix vanishing water when waves crest over camera
    std::sort(s_TransparentQueue.begin(), s_TransparentQueue.end(), [](const TransparentDrawCommand& a, const TransparentDrawCommand& b) {
        return a.CameraDistance > b.CameraDistance;
    });
    
    for (const auto& cmd : s_TransparentQueue) {
        auto shader = cmd.material->GetShader();
        shader->use();
        shader->setVec2("u_CameraNearFar", glm::vec2(s_CamNear, s_CamFar));
        shader->setInt("u_SceneDepth", 10);
        shader->setInt("u_SceneColor", 11);

        
        // Upload material data to SSBO (index 0)
        MaterialData matData = cmd.material->GetMaterialData();
        uint32_t matOffset = s_MaterialSSBO->SetDataDynamic(&matData, sizeof(MaterialData));
        s_MaterialSSBO->BindRangeRelative(matOffset, sizeof(MaterialData));
        
        InstanceData data;
        data.ModelMatrix = cmd.transform;
        data.PrevModelMatrix = cmd.transform;
        data.NormalMatrix = glm::transpose(glm::inverse(cmd.transform));
        data.MaterialIndex = 0; // Fixed index since we draw 1 transparent object at a time
        uint32_t instOffset = s_InstanceSSBO->SetDataDynamic(&data, sizeof(InstanceData));
        s_InstanceSSBO->BindRangeRelative(instOffset, sizeof(InstanceData));
        
        // Force the Visibility Buffer to index 0 so the PBR shader reads the correctly bound instance
        uint32_t zero_idx = 0;
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, s_VisibilityBufferID[0]); // Can use 0 since we just need a dummy buffer
        glBufferData(GL_SHADER_STORAGE_BUFFER, MAX_INSTANCES_PER_DRAW * 4 * sizeof(uint32_t), nullptr, GL_DYNAMIC_DRAW);
        glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof(uint32_t), &zero_idx);
        
        cmd.material->Apply(); // In case any standard uniforms still exist
        cmd.vertexArray->Bind();
        
        RenderCommand::DrawIndexed(cmd.vertexArray);
        s_Stats.VertexCount += cmd.vertexArray->GetIndexBuffer()->GetCount();
    }
    s_TransparentQueue.clear();
    s_DepthMaskQueue.clear();

    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
}

void Renderer::FinishFrame()
{
    if (!s_TransparentQueue.empty()) {
        DrawTransparentQueue();
    }
    
    if (s_UnderwaterCallback) {
        s_UnderwaterCallback(s_MainColorTexture, s_DepthTexture, s_Width, s_Height);
    }

    if (s_TAA && s_TAAEnabled) s_TAA->EndFrame(s_MainColorTexture, s_VelocityTexture, s_DepthTexture);
    
    // Advance frame for SSBOs to sync GPU/CPU and handle ring buffers
    s_PointLightSSBO->NextFrame();
    s_SpotLightSSBO->NextFrame();
    s_InstanceSSBO->NextFrame();
    s_BoundingSphereSSBO->NextFrame();
    s_MaterialSSBO->NextFrame();

    // --- STEP 5: Final Blit to Default Framebuffer ---
    glBindFramebuffer(GL_FRAMEBUFFER, s_TargetFBO);
    glViewport(0, 0, s_Width, s_Height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    
    glUseProgram(s_TonemapShader);
    glUniform1f(glGetUniformLocation(s_TonemapShader, "u_Exposure"), s_Exposure);
    
    glActiveTexture(GL_TEXTURE0);
    if (s_TAA && s_TAAEnabled) {
        glBindTexture(GL_TEXTURE_2D, s_TAA->GetResolveTexture());
    } else {
        glBindTexture(GL_TEXTURE_2D, s_MainColorTexture);
    }
    
    glBindVertexArray(s_DummyVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    
    glEnable(GL_DEPTH_TEST);
    
    s_PrevViewProjectionMatrix = s_EnvData.UnjitteredViewProjection;
    
    glm::mat4 rotOnlyView = glm::mat4(glm::mat3(s_ViewMatrix));
    // MUST use Unjittered projection so we don't bake jitter into skybox velocity
    glm::mat4 unjitteredProj = s_ProjectionMatrix;
    unjitteredProj[2][0] -= s_CurrentJitter.x;
    unjitteredProj[2][1] -= s_CurrentJitter.y;
    s_PrevRotOnlyViewProjMatrix = unjitteredProj * rotOnlyView;
    
    // Restore state
    glBindFramebuffer(GL_FRAMEBUFFER, s_TargetFBO);
    glViewport(s_TargetViewport[0], s_TargetViewport[1], s_TargetViewport[2], s_TargetViewport[3]);
    glDepthMask(GL_TRUE);
}

uint32_t Renderer::RegisterMaterial(const std::shared_ptr<Material>& material)
{
    for (size_t i = 0; i < s_GlobalMaterials.size(); ++i) {
        if (s_GlobalMaterials[i] == material) {
            return (uint32_t)i;
        }
    }
    uint32_t index = (uint32_t)s_GlobalMaterials.size();
    s_GlobalMaterials.push_back(material);
    return index;
}

void Renderer::Submit(const std::shared_ptr<Material>& material, uint32_t materialIndex, const std::shared_ptr<Mesh>& mesh, const glm::mat4& transform, const glm::mat4& prevTransform, bool excludeFromAABB, bool excludeFromWaterDepth)
{
    // Compute exact world-space AABB of this mesh instance and expand the global bounds
    if (!excludeFromAABB) {
        glm::vec3 minB = mesh->GetMinBounds();
        glm::vec3 maxB = mesh->GetMaxBounds();
        
        glm::vec3 corners[8] = {
            glm::vec3(minB.x, minB.y, minB.z),
            glm::vec3(maxB.x, minB.y, minB.z),
            glm::vec3(minB.x, maxB.y, minB.z),
            glm::vec3(maxB.x, maxB.y, minB.z),
            glm::vec3(minB.x, minB.y, maxB.z),
            glm::vec3(maxB.x, minB.y, maxB.z),
            glm::vec3(minB.x, maxB.y, maxB.z),
            glm::vec3(maxB.x, maxB.y, maxB.z)
        };
        
        for (int i = 0; i < 8; ++i) {
            glm::vec3 worldPos = glm::vec3(transform * glm::vec4(corners[i], 1.0f));
            s_SceneMinAABB = glm::min(s_SceneMinAABB, worldPos);
            s_SceneMaxAABB = glm::max(s_SceneMaxAABB, worldPos);
        }
    }

    
    if (material->IsDepthMask()) {
        s_DepthMaskQueue.push_back({ glm::distance(s_CameraPosition, glm::vec3(transform[3])), material, mesh->GetVertexArray(), transform });
    } else if (material->IsTransparent()) {
        s_TransparentQueue.push_back({ glm::distance(s_CameraPosition, glm::vec3(transform[3])), material, mesh->GetVertexArray(), transform });
    } else {
        InstanceData data;
        data.ModelMatrix = transform;
        data.PrevModelMatrix = s_IsFirstFrame ? transform : prevTransform;
        data.NormalMatrix = glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform))));
        data.MaterialIndex = materialIndex;
        data.Padding[0] = excludeFromWaterDepth ? 1u : 0u;
        data.Padding[1] = 0u;
        data.Padding[2] = 0u;

        if (!excludeFromWaterDepth) {
            auto fnvMix = [](uint64_t& h, uint64_t v) {
                h ^= v;
                h *= 1099511628211ULL;
            };
            fnvMix(s_CurrWaterGroundHash, reinterpret_cast<uintptr_t>(mesh->GetVertexArray().get()));
            const float* m = glm::value_ptr(transform);
            uint64_t words[8] = {};
            std::memcpy(words, m, sizeof(glm::mat4));
            for (int i = 0; i < 8; ++i) {
                fnvMix(s_CurrWaterGroundHash, words[i]);
            }
        }
        
        // Calculate Bounding Sphere
        glm::vec3 centerLocal = (mesh->GetMinBounds() + mesh->GetMaxBounds()) * 0.5f;
        float radiusLocal = glm::length(mesh->GetMaxBounds() - centerLocal);
        glm::vec3 centerWorld = glm::vec3(transform * glm::vec4(centerLocal, 1.0f));
        glm::vec3 scale = glm::vec3(
            glm::length(glm::vec3(transform[0])),
            glm::length(glm::vec3(transform[1])),
            glm::length(glm::vec3(transform[2]))
        );
        float maxScale = std::max(std::max(scale.x, scale.y), scale.z);
        float radiusWorld = radiusLocal * maxScale;
        BoundingSphere sphere;
        sphere.CenterRadius = glm::vec4(centerWorld, radiusWorld);
        
        auto shader = material->GetShader();
        auto& batch = s_InstancedQueue[shader][mesh->GetVertexArray()];
        batch.Instances.push_back(data);
        batch.BoundingSpheres.push_back(sphere);
    }

}

void Renderer::DrawSkybox(const std::shared_ptr<Material>& skyboxMat, const Camera& camera)
{
    auto cpuStart = std::chrono::high_resolution_clock::now();
    GLuint tsQueries[5] = { 0, 0, 0, 0, 0 };
    if (s_SkyboxPerfEnabled) {
        glGenQueries(5, tsQueries);
        glQueryCounter(tsQueries[0], GL_TIMESTAMP);
    }

    // Save current FBO and viewport
    GLint currentFBO;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &currentFBO);
    GLint currentViewport[4];
    glGetIntegerv(GL_VIEWPORT, currentViewport);

    // --- STEP 1: Render half-res volumetric clouds ---
    uint32_t cloudW = std::max((uint32_t)1, (uint32_t)(s_Width * s_CloudResolutionScale));
    uint32_t cloudH = std::max((uint32_t)1, (uint32_t)(s_Height * s_CloudResolutionScale));

    // Downsample main depth buffer to half-res depth buffer via hardware blit (preserves Hi-Z)
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s_MainFBO);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_HalfResFBO);
    glBlitFramebuffer(0, 0, s_Width, s_Height, 0, 0, cloudW, cloudH, GL_DEPTH_BUFFER_BIT, GL_NEAREST);

    // Bind the half-res FBO for drawing clouds only (u_SkyRenderPass = 1)
    glBindFramebuffer(GL_FRAMEBUFFER, s_HalfResFBO);
    glViewport(0, 0, cloudW, cloudH);

    // Compute inverse ViewProjection for skybox ray reconstruction
    glm::mat4 view = camera.getViewMatrix();
    glm::mat4 viewNoTranslation = glm::mat4(glm::mat3(view));
    glm::mat4 projection = camera.getProjectionMatrix();
    glm::mat4 inverseViewProj = glm::inverse(projection * viewNoTranslation);

    skyboxMat->SetMat4("u_InverseViewProj", inverseViewProj);
    skyboxMat->SetVec3("u_CameraPos", camera.getPosition());
    skyboxMat->SetInt("u_SkyRenderPass", 1); // Clouds-only -> (scatteredLight, transmittance)
    auto volCloudShader = ResourceManager::GetVolumetricCloudsShader();
    if (volCloudShader && volCloudShader->isValid()) {
        skyboxMat->Apply(volCloudShader); // Binds VolumetricClouds.frag and textures
    } else {
        skyboxMat->Apply(); // Fallback to material's default shader
    }
    s_SkyboxVAO->Bind();

    // Enable depth testing to reject occluded skybox pixels using hardware early-Z
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE); // Don't write to the skybox depth buffer, just test against the scene depth

    RenderCommand::DrawIndexed(s_SkyboxVAO);
    glDepthMask(GL_TRUE); // Restore depth mask
    if (s_SkyboxPerfEnabled) {
        glQueryCounter(tsQueries[1], GL_TIMESTAMP);
    }

    // --- STEP 2 & 3: Full-res Sky Dome + Celestials, then Bilateral Cloud Composite -> currentFBO ---
    glBindFramebuffer(GL_FRAMEBUFFER, currentFBO);
    glViewport(currentViewport[0], currentViewport[1], currentViewport[2], currentViewport[3]);

    if (s_DebugDepthVisualizer) {
        // Debug Mode: Draw the two depth textures (left half: full res, right half: half res)
        glUseProgram(s_DebugDepthShader);
        glUniform2f(glGetUniformLocation(s_DebugDepthShader, "u_NearFar"), camera.getNear(), camera.getFar());
        glDisable(GL_DEPTH_TEST);
        
        // Full Res (Left Half)
        glViewport(0, 0, s_Width / 2, s_Height);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s_DepthTexture);
        glUniform1i(glGetUniformLocation(s_DebugDepthShader, "u_DepthTexture"), 0);
        s_SkyboxVAO->Bind();
        RenderCommand::DrawIndexed(s_SkyboxVAO);
        
        // Half Res (Right Half)
        glViewport(s_Width / 2, 0, s_Width / 2, s_Height);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s_HalfResDepthTexture);
        glUniform1i(glGetUniformLocation(s_DebugDepthShader, "u_DepthTexture"), 0);
        RenderCommand::DrawIndexed(s_SkyboxVAO);
        
        // Restore viewport
        glViewport(currentViewport[0], currentViewport[1], currentViewport[2], currentViewport[3]);
        glEnable(GL_DEPTH_TEST);
    } else {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL); // Pass only where depth is exactly 1.0 (empty sky)
        glDepthMask(GL_FALSE);  // Prevent writing to depth buffer

        // STEP 2: Full-res Sky Dome + Celestials (u_SkyRenderPass = 0) -> COLOR_ATTACHMENT0 only
        if (currentFBO != 0) {
            GLenum skyDrawBuffer = GL_COLOR_ATTACHMENT0;
            glDrawBuffers(1, &skyDrawBuffer);
        }
        skyboxMat->SetInt("u_SkyRenderPass", 0);
        skyboxMat->Apply();
        if (auto skyShader = skyboxMat->GetShader()) {
            glActiveTexture(GL_TEXTURE6);
            glBindTexture(GL_TEXTURE_2D, s_HalfResColorTexture);
            skyShader->setInt("u_HalfResClouds", 6);

            glActiveTexture(GL_TEXTURE7);
            glBindTexture(GL_TEXTURE_2D, s_HalfResDepthTexture);
            skyShader->setInt("u_HalfResDepth", 7);

            skyShader->setInt("u_HasHalfResCloudMask", 1);
            glActiveTexture(GL_TEXTURE0);
        }
        s_SkyboxVAO->Bind();
        RenderCommand::DrawIndexed(s_SkyboxVAO);
        if (s_SkyboxPerfEnabled) {
            glQueryCounter(tsQueries[2], GL_TIMESTAMP);
        }

        // STEP 3: Bilateral Cloud Composite + Analytical Velocity -> COLOR_ATTACHMENT0 & COLOR_ATTACHMENT1
        if (currentFBO != 0) {
            uint32_t skyboxDrawBuffers[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
            glDrawBuffers(2, skyboxDrawBuffers);
        }

        glUseProgram(s_UpscaleShader);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s_HalfResColorTexture);
        glUniform1i(glGetUniformLocation(s_UpscaleShader, "u_SkyboxTexture"), 0);

        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, s_DepthTexture);
        glUniform1i(glGetUniformLocation(s_UpscaleShader, "u_MainDepth"), 1);

        glUniform2f(glGetUniformLocation(s_UpscaleShader, "u_ScreenSize"), (float)s_Width, (float)s_Height);
        glUniform2f(glGetUniformLocation(s_UpscaleShader, "u_NearFar"), camera.getNear(), camera.getFar());
        glUniform1f(glGetUniformLocation(s_UpscaleShader, "u_DepthThreshold"), s_CloudDepthThreshold);

        // Blend scatteredLight + fullResSky * transmittance ONLY on attachment 0 while preserving sky alpha (1.0); velocity on attachment 1 is unblended
        glEnablei(GL_BLEND, 0);
        glBlendFuncSeparatei(0, GL_ONE, GL_SRC_ALPHA, GL_ZERO, GL_ONE);
        glDisablei(GL_BLEND, 1);

        // Draw full screen quad at Z=1.0
        s_SkyboxVAO->Bind();
        RenderCommand::DrawIndexed(s_SkyboxVAO);

        glDisablei(GL_BLEND, 0);
        if (s_SkyboxPerfEnabled) {
            glQueryCounter(tsQueries[3], GL_TIMESTAMP);
        }

        // STEP 4: Crepuscular God Rays (half-res radial march + full-res additive composite) -> COLOR_ATTACHMENT0
        if (skyboxMat->GetUniformOr<int>("u_GodRaysEnabled", 0) == 1 && s_GodRaysShader && s_GodRaysShader->isValid()) {
            auto renderGodRaysPass = [&](uint32_t depthTexture) {
                s_GodRaysShader->use();

                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, s_HalfResColorTexture);
                s_GodRaysShader->setInt("u_CloudTexture", 0);

                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, depthTexture);
                s_GodRaysShader->setInt("u_MainDepth", 1);

                s_GodRaysShader->setMat4("u_ViewProj", projection * viewNoTranslation);
                s_GodRaysShader->setVec3("u_CamForward", camera.getForward());
                s_GodRaysShader->setVec3("u_ActiveLightDir", skyboxMat->GetUniformOr<glm::vec3>("u_ActiveLightDir", glm::vec3(0.0f, 1.0f, 0.0f)));
                s_GodRaysShader->setVec3("u_ActiveLightColor", skyboxMat->GetUniformOr<glm::vec3>("u_ActiveLightColor", glm::vec3(1.0f)));
                s_GodRaysShader->setFloat("u_GodRaysIntensity", skyboxMat->GetUniformOr<float>("u_GodRaysIntensity", 0.45f));
                s_GodRaysShader->setFloat("u_GodRaysDecay", skyboxMat->GetUniformOr<float>("u_GodRaysDecay", 0.96f));
                s_GodRaysShader->setFloat("u_GodRaysDensity", skyboxMat->GetUniformOr<float>("u_GodRaysDensity", 0.85f));
                s_GodRaysShader->setFloat("u_GodRaysWeight", skyboxMat->GetUniformOr<float>("u_GodRaysWeight", 0.25f));
                s_GodRaysShader->setInt("u_GodRaysSamples", skyboxMat->GetUniformOr<int>("u_GodRaysSamples", 16));
                s_GodRaysShader->setInt("u_FrameIndex", static_cast<int>(s_GodRaysFrameIndex++));

                s_SkyboxVAO->Bind();
                RenderCommand::DrawIndexed(s_SkyboxVAO);

                s_GodRaysShader->unuse();
            };

            if (s_GodRaysHalfResFBO != 0 && s_GodRaysCompositeShader && s_GodRaysCompositeShader->isValid()) {
                const uint32_t godW = std::max(1u, s_Width / 2u);
                const uint32_t godH = std::max(1u, s_Height / 2u);

                // Sub-pass A: Half-res radial raymarch into dedicated color-only FBO
                glBindFramebuffer(GL_FRAMEBUFFER, s_GodRaysHalfResFBO);
                glViewport(0, 0, static_cast<GLsizei>(godW), static_cast<GLsizei>(godH));
                glDrawBuffer(GL_COLOR_ATTACHMENT0);
                glDisable(GL_DEPTH_TEST);
                glDisablei(GL_BLEND, 0);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT);

                renderGodRaysPass(s_HalfResDepthTexture);

                // Sub-pass B: Full-res additive composite onto currentFBO
                glBindFramebuffer(GL_FRAMEBUFFER, currentFBO);
                if (currentFBO != 0) {
                    GLenum godRayDrawBuffer = GL_COLOR_ATTACHMENT0;
                    glDrawBuffers(1, &godRayDrawBuffer);
                }
                glViewport(currentViewport[0], currentViewport[1], currentViewport[2], currentViewport[3]);
                glEnablei(GL_BLEND, 0);
                glBlendFunci(0, GL_ONE, GL_ONE);

                s_GodRaysCompositeShader->use();
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, s_GodRaysHalfResTexture);
                s_GodRaysCompositeShader->setInt("u_GodRaysTex", 0);

                s_SkyboxVAO->Bind();
                RenderCommand::DrawIndexed(s_SkyboxVAO);

                s_GodRaysCompositeShader->unuse();
                glDisablei(GL_BLEND, 0);
                glEnable(GL_DEPTH_TEST);
            } else {
                // Fallback: full-res god rays directly onto currentFBO
                if (currentFBO != 0) {
                    GLenum godRayDrawBuffer = GL_COLOR_ATTACHMENT0;
                    glDrawBuffers(1, &godRayDrawBuffer);
                }
                glDisable(GL_DEPTH_TEST);
                glEnablei(GL_BLEND, 0);
                glBlendFunci(0, GL_ONE, GL_ONE);

                renderGodRaysPass(s_DepthTexture);

                glDisablei(GL_BLEND, 0);
                glEnable(GL_DEPTH_TEST);
            }
        }

        glDepthMask(GL_TRUE); // Restore depth mask
        glDepthFunc(GL_LESS); // Restore depth function
    }

    if (s_SkyboxPerfEnabled) {
        auto cpuEnd = std::chrono::high_resolution_clock::now();
        s_LastSkyboxTimings.TotalCpuMs = std::chrono::duration<double, std::milli>(cpuEnd - cpuStart).count();
        glQueryCounter(tsQueries[4], GL_TIMESTAMP);
        uint64_t t[5] = { 0, 0, 0, 0, 0 };
        for (int i = 0; i < 5; ++i) {
            glGetQueryObjectui64v(tsQueries[i], GL_QUERY_RESULT, &t[i]);
        }
        glDeleteQueries(5, tsQueries);
        s_LastSkyboxTimings.Step1_CloudsGpuMs       = static_cast<double>(t[1] - t[0]) * 1e-6;
        s_LastSkyboxTimings.Step2_SkyDomeCirrusGpuMs = static_cast<double>(t[2] - t[1]) * 1e-6;
        s_LastSkyboxTimings.Step3_UpscaleGpuMs      = static_cast<double>(t[3] - t[2]) * 1e-6;
        s_LastSkyboxTimings.Step4_GodRaysGpuMs      = static_cast<double>(t[4] - t[3]) * 1e-6;
        s_LastSkyboxTimings.TotalGpuMs              = static_cast<double>(t[4] - t[0]) * 1e-6;
    }
}

float Renderer::s_CamFov = 45.0f;
glm::vec3 Renderer::s_SceneMinAABB = glm::vec3(0.0f);
glm::vec3 Renderer::s_SceneMaxAABB = glm::vec3(0.0f);
float Renderer::s_CamAspect = 1.0f;
float Renderer::s_CamNear = 0.1f;
float Renderer::s_CamFar = 1000.0f;

std::vector<PointLightData> Renderer::s_CurrentPointLights;
std::vector<SpotLightData> Renderer::s_CurrentSpotLights;
} // namespace HuntEngine

