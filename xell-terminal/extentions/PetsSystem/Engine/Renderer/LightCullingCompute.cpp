#include <glad/glad.h>
#include "LightCullingCompute.hpp"
#include <cmath>

namespace HuntEngine {

std::shared_ptr<Shader> LightCullingCompute::s_ComputeShader;
std::shared_ptr<ShaderStorageBuffer> LightCullingCompute::s_VisibleLightIndicesSSBO;
uint32_t LightCullingCompute::s_MaxLightsPerTile = 1024; // safe max

void LightCullingCompute::Init() {
    const char* computeSource = R"(
#version 460 core

layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

uniform sampler2D u_DepthMap;

uniform mat4 u_Projection;
uniform mat4 u_View;
uniform vec2 u_ScreenSize;
uniform int u_PointLightCount;

struct PointLightData {
    vec4 Position;
    vec4 Ambient;
    vec4 Diffuse;
    vec4 Specular;
    vec4 Attenuation;
    vec4 ShadowParams;
};

layout(std430, binding = 1) readonly buffer PointLightSSBO {
    PointLightData PointLights[];
};

layout(std430, binding = 4) writeonly buffer VisibleLightIndices {
    uint Indices[];
};

shared uint minDepthInt;
shared uint maxDepthInt;
shared uint visibleLightCount;
shared uint visibleLightIndices[1024];

#define MAX_LIGHTS_PER_TILE 1024

void main() {
    if (gl_LocalInvocationIndex == 0) {
        minDepthInt = 0xFFFFFFFF;
        maxDepthInt = 0;
        visibleLightCount = 0;
    }
    
    barrier();

    ivec2 texCoords = ivec2(gl_GlobalInvocationID.xy);
    float depth = 1.0;
    if (texCoords.x < u_ScreenSize.x && texCoords.y < u_ScreenSize.y) {
        depth = texelFetch(u_DepthMap, texCoords, 0).r;
    }

    uint depthInt = floatBitsToUint(depth);
    atomicMin(minDepthInt, depthInt);
    atomicMax(maxDepthInt, depthInt);
    
    barrier();

    float minDepth = uintBitsToFloat(minDepthInt);
    float maxDepth = uintBitsToFloat(maxDepthInt);

    vec2 tileScale = u_ScreenSize / (2.0 * vec2(16.0));
    vec2 tileBias = tileScale - vec2(gl_WorkGroupID.xy);
    
    vec4 col1 = vec4(-u_Projection[0][0] * tileScale.x, 0.0, tileBias.x, 0.0);
    vec4 col2 = vec4(0.0, -u_Projection[1][1] * tileScale.y, tileBias.y, 0.0);
    vec4 col4 = vec4(0.0, 0.0, 1.0, 0.0);
    
    vec4 frustumPlanes[4];
    frustumPlanes[0] = col4 + col1;
    frustumPlanes[1] = col4 - col1;
    frustumPlanes[2] = col4 + col2;
    frustumPlanes[3] = col4 - col2;
    
    for (int i = 0; i < 4; i++) {
        frustumPlanes[i] /= length(frustumPlanes[i].xyz);
    }
    
    uint lightCount = u_PointLightCount;
    
    for (uint i = gl_LocalInvocationIndex; i < lightCount; i += 256) {
        PointLightData light = PointLights[i];
        
        vec4 viewPos = u_View * vec4(light.Position.xyz, 1.0);
        float radius = light.Position.w;
        
        bool inFrustum = true;
        for (int j = 0; j < 4; j++) {
            float dist = dot(frustumPlanes[j], viewPos);
            if (dist < -radius) {
                inFrustum = false;
                break;
            }
        }
        
        if (inFrustum) {
            uint offset = atomicAdd(visibleLightCount, 1);
            if (offset < MAX_LIGHTS_PER_TILE) {
                visibleLightIndices[offset] = i;
            }
        }
    }
    
    barrier();
    
    if (gl_LocalInvocationIndex == 0) {
        uint tileIndex = gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x;
        uint baseIndex = tileIndex * (1 + MAX_LIGHTS_PER_TILE);
        
        uint finalLightCount = min(visibleLightCount, uint(MAX_LIGHTS_PER_TILE));
        
        Indices[baseIndex] = finalLightCount;
        for (uint i = 0; i < finalLightCount; i++) {
            Indices[baseIndex + 1 + i] = visibleLightIndices[i];
        }
    }
}
)";

    s_ComputeShader = Shader::CreateCompute(computeSource, false);
    
    uint32_t maxTiles = ((3840 + 15) / 16) * ((2160 + 15) / 16);
    uint32_t size = maxTiles * (1 + s_MaxLightsPerTile) * sizeof(uint32_t);
    
    s_VisibleLightIndicesSSBO = ShaderStorageBuffer::Create(size, 4);
}

void LightCullingCompute::Shutdown() {
    s_ComputeShader.reset();
    s_VisibleLightIndicesSSBO.reset();
}

void LightCullingCompute::Dispatch(uint32_t depthTexture, const glm::vec2& screenSize, const glm::mat4& projection, const glm::mat4& view, uint32_t pointLightCount) {
    uint32_t numTilesX = static_cast<uint32_t>(std::ceil(screenSize.x / 16.0f));
    uint32_t numTilesY = static_cast<uint32_t>(std::ceil(screenSize.y / 16.0f));
    
    s_ComputeShader->use();
    s_ComputeShader->setMat4("u_Projection", projection);
    s_ComputeShader->setMat4("u_View", view);
    s_ComputeShader->setVec2("u_ScreenSize", screenSize);
    s_ComputeShader->setInt("u_PointLightCount", (int)pointLightCount);
    
    s_ComputeShader->setInt("u_DepthMap", 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, depthTexture);
    
    s_VisibleLightIndicesSSBO->Bind(); // Binds range for current frame
    
    glDispatchCompute(numTilesX, numTilesY, 1);
    
    // Ensure compute shader finishes writing before fragment shader reads
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    
    // VERY IMPORTANT: Unbind the depth texture from GL_TEXTURE0!
    // If we leave it bound, the subsequent opaque pass will have a feedback loop
    // (depth texture attached to FBO AND bound as a sampler), which causes
    // AMD drivers to silently fail/corrupt the depth buffer!
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void LightCullingCompute::BindVisibleLightIndices(uint32_t binding) {
    // Actually the SSBO is already bound via Bind() to its configured binding (4).
    // The fragment shader just needs to read from binding 4.
}

} // namespace HuntEngine
