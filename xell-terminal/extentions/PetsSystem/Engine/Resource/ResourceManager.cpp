#include "ResourceManager.hpp"
#include <glad/glad.h>
#include <algorithm>
#include <iostream>

namespace HuntEngine {

std::unordered_map<std::string, std::weak_ptr<Shader>> ResourceManager::s_Shaders;
std::unordered_map<std::string, std::weak_ptr<Texture2D>> ResourceManager::s_Textures;

std::shared_ptr<Shader> ResourceManager::LoadShader(const std::string& name, const std::string& vertexPath, const std::string& fragmentPath)
{
    auto it = s_Shaders.find(name);
    if (it != s_Shaders.end()) {
        if (auto shared = it->second.lock()) {
            return shared;
        }
    }

    auto shader = std::make_shared<Shader>(vertexPath, fragmentPath, true);
    if (shader && shader->isValid()) {
        s_Shaders[name] = shader;
        return shader;
    }
    
    return nullptr;
}

std::shared_ptr<Texture2D> ResourceManager::LoadTexture(const std::string& path)
{
    auto it = s_Textures.find(path);
    if (it != s_Textures.end()) {
        if (auto shared = it->second.lock()) {
            return shared;
        }
    }

    try {
        auto texture = std::make_shared<Texture2D>(path, true);
        if (texture && texture->isValid()) {
            s_Textures[path] = texture;
            return texture;
        }
    } catch (...) {
        std::cerr << "ResourceManager: Failed to load texture: " << path << std::endl;
    }

    return nullptr;
}

std::shared_ptr<Shader> ResourceManager::GetDefaultShader()
{
    const std::string name = "HuntEngine_DefaultShader";
    auto it = s_Shaders.find(name);
    if (it != s_Shaders.end()) {
        if (auto shared = it->second.lock()) {
            return shared;
        }
    }

    const char* vsrc = R"(
        #version 460 core
        invariant gl_Position;
        layout (location = 0) in vec3 a_Position;
        layout (location = 1) in vec3 a_Normal;
        layout (location = 2) in vec2 a_TexCoord;
        layout (location = 3) in vec4 a_Color;
        layout (location = 4) in vec3 a_Tangent;

        struct PointLightData {
            vec4 position;
            vec4 ambient;
            vec4 diffuse;
            vec4 specular;
            vec4 attenuation;
        };

        struct SpotLightData {
            vec4 position;
            vec4 direction;
            vec4 ambient;
            vec4 diffuse;
            vec4 specular;
            vec4 attenuation;
            vec4 cutoffs;
        };
        
        struct InstanceData {
            mat4 modelMatrix;
            mat4 prevModelMatrix;
            mat4 normalMatrix;
            uint materialIndex;
            uint padding[3];
        };

        layout (std140, binding = 0) uniform CameraEnvData {
            mat4 uViewProj;
            mat4 PrevViewProjection;
            mat4 UnjitteredViewProjection;
            mat4 UnjitteredViewProjectionInverse;
            mat4 UnjitteredRotOnlyViewProjInverse;
            mat4 PrevRotOnlyViewProj;
            vec4 Jitter;
            vec4 uViewPos;
            ivec4 uLightCounts;
            
            vec4 dirDir;
            vec4 dirAmb;
            vec4 dirDiff;
            vec4 dirSpec;
            
            vec4 envParams;
            vec4 windDir;
            
            mat4 lightSpaceMatrices[4];
            vec4 cascadeDistances;
            ivec4 shadowParams;
        };
        
        layout (std430, binding = 3) readonly restrict buffer InstanceBuffer {
            InstanceData u_Instances[];
        };
        layout (std430, binding = 5) readonly restrict buffer VisibilityBuffer {
            uint u_VisibleInstances[];
        };

        out vec2 v_TexCoord;
        out vec3 v_Normal;
        out vec4 v_Color;
        out vec3 v_FragPos;
        out vec3 v_Tangent;
        flat out uint v_MaterialIndex;

        void main() {
            uint data = u_VisibleInstances[gl_InstanceID + gl_BaseInstance];
            uint orig_idx = data & 0x03FFFFFF;
            InstanceData instance = u_Instances[orig_idx];
            v_MaterialIndex = instance.materialIndex;
            v_TexCoord = a_TexCoord;
            v_Color = a_Color;
            
            mat3 normalMat = mat3(instance.normalMatrix);
            v_Normal = normalMat * a_Normal;
            v_Tangent = normalMat * a_Tangent;
            
            vec4 worldPos = instance.modelMatrix * vec4(a_Position, 1.0);
            v_FragPos = worldPos.xyz;
            gl_Position = uViewProj * worldPos;
        }
    )";

    const char* fsrc = R"(
        #version 460 core
        #extension GL_ARB_bindless_texture : enable
        
        struct PointLightData {
            vec4 position;
            vec4 ambient;
            vec4 diffuse;
            vec4 specular;
            vec4 attenuation;
            vec4 shadowParams;
        };

        struct SpotLightData {
            vec4 position;
            vec4 direction;
            vec4 ambient;
            vec4 diffuse;
            vec4 specular;
            vec4 attenuation;
            vec4 cutoffs;
            mat4 lightSpaceMatrix;
            vec4 shadowParams;
        };

        layout (std140, binding = 0) uniform CameraEnvData {
            mat4 uViewProj;
            mat4 PrevViewProjection;
            mat4 UnjitteredViewProjection;
            mat4 UnjitteredViewProjectionInverse;
            mat4 UnjitteredRotOnlyViewProjInverse;
            mat4 PrevRotOnlyViewProj;
            vec4 Jitter;
            vec4 uViewPos;
            ivec4 uLightCounts;
            
            vec4 dirDir;
            vec4 dirAmb;
            vec4 dirDiff;
            vec4 dirSpec;
            
            vec4 envParams;
            vec4 windDir;
            
            mat4 lightSpaceMatrices[4];
            vec4 cascadeDistances;
            ivec4 shadowParams;
        };
        
        layout (std430, binding = 1) readonly restrict buffer PointLightBuffer {
            PointLightData u_PointLights[];
        };
        
        layout (std430, binding = 2) readonly restrict buffer SpotLightBuffer {
            SpotLightData u_SpotLights[];
        };
        
        layout (std430, binding = 4) readonly restrict buffer VisibleLightIndices {
            uint u_VisibleLightIndices[];
        };

        struct MaterialData {
            vec4 albedo;
            vec4 params; // x = metallic, y = roughness, z = hasAlbedoMap, w = hasMetallicRoughnessMap
            vec4 params2; // x = hasNormalMap, y = hasAOMap, z = normalScale, w = aoValue
            uvec2 albedoMap; // bindless handle
            uvec2 metallicRoughnessMap; // bindless handle
            uvec2 normalMap; // bindless handle
            uvec2 aoMap; // bindless handle
            ivec4 fallbackIndices; // x = albedoLayer, y = metallicRoughnessLayer, z = normalLayer, w = aoLayer
            vec4 uvScale; // xy = albedo scale, zw = metallicRoughness scale
            vec4 uvScale2; // xy = normal scale, zw = ao scale
        };

        layout (std430, binding = 8) readonly restrict buffer MaterialBuffer {
            MaterialData u_Materials[];
        };

        in vec2 v_TexCoord;
        in vec3 v_Normal;
        in vec4 v_Color;
        in vec3 v_FragPos;
        in vec3 v_Tangent;
        flat in uint v_MaterialIndex;
        
        out vec4 FragColor;
        
        uniform vec2 u_ScreenSize;
        uniform sampler2D u_SSAOTexture;
        uniform sampler2DArray u_ShadowMap;
        uniform sampler2DArray u_SpotShadowMap;
        uniform samplerCubeArray u_PointShadowMap;
        
        // Fallback for non-bindless path
        uniform sampler2DArray u_FallbackTextureArray;

        struct WaterBodyGPUData {
            vec4 TransmittanceColor;
            vec4 ScatterColor;
            vec4 FoamParams;
            vec4 NormalParams;
            vec4 FlowParams;
            vec4 ShoreFoamParams;
            vec4 CausticParams;
            vec4 DepthParams;
            vec4 GerstnerDir[8];
            vec4 GerstnerSteep[8];
            vec4 FFTBlend;
            vec4 BoundsXZ;
            ivec4 BodyMeta;
        };

        layout (std430, binding = 9) readonly restrict buffer WaterBodyBuffer {
            WaterBodyGPUData u_WaterBodies[];
        };

        uniform int u_BodyCount;
        uniform float u_UnderwaterVisibility;

        vec3 ComputeWaterExtinctionCoeff(WaterBodyGPUData body) {
            float transparency = clamp(body.GerstnerSteep[0].y, 0.001, 1.0);
            float sigmaEff = body.DepthParams.x * (-log(transparency));
            vec3 rawExtinction = -log(max(body.TransmittanceColor.rgb, vec3(0.001)));
            float maxExtinction = max(rawExtinction.r, max(rawExtinction.g, rawExtinction.b));
            return sigmaEff * (rawExtinction / max(maxExtinction, 0.0001));
        }

        const float PI = 3.14159265359;
        
        
        float CalculateSpotShadow(vec3 fragPosWorldSpace, vec3 normal, vec3 lightDir, mat4 lightSpaceMatrix, float layer) {
            vec4 fragPosLightSpace = lightSpaceMatrix * vec4(fragPosWorldSpace, 1.0);
            vec3 projCoords = fragPosLightSpace.xyz / fragPosLightSpace.w;
            projCoords = projCoords * 0.5 + 0.5;
            
            if (projCoords.z > 1.0) return 0.0;
            
            // Standard PCF
            float shadow = 0.0;
            vec2 texelSize = 1.0 / vec2(textureSize(u_SpotShadowMap, 0));
            
            float dotNL = max(0.0, dot(normal, lightDir));
            float biasMultiplier = sqrt(1.0 - dotNL*dotNL);
            vec3 offsetPos = fragPosWorldSpace + normal * (0.01 + 0.02 * biasMultiplier);
            vec4 offsetLightSpace = lightSpaceMatrix * vec4(offsetPos, 1.0);
            vec3 offsetProjCoords = offsetLightSpace.xyz / offsetLightSpace.w;
            offsetProjCoords = offsetProjCoords * 0.5 + 0.5;
            float currentDepth = offsetProjCoords.z;
            
            for(int x = -1; x <= 1; ++x) {
                for(int y = -1; y <= 1; ++y) {
                    float pcfDepth = texture(u_SpotShadowMap, vec3(projCoords.xy + vec2(x, y) * texelSize, layer)).r; 
                    shadow += currentDepth > pcfDepth ? 1.0 : 0.0;        
                }    
            }
            shadow /= 9.0;
            return shadow;
        }

        // Array of offset directions for sampling
        vec3 sampleOffsetDirections[20] = vec3[]
        (
           vec3( 1,  1,  1), vec3( 1, -1,  1), vec3(-1, -1,  1), vec3(-1,  1,  1), 
           vec3( 1,  1, -1), vec3( 1, -1, -1), vec3(-1, -1, -1), vec3(-1,  1, -1),
           vec3( 1,  1,  0), vec3( 1, -1,  0), vec3(-1, -1,  0), vec3(-1,  1,  0),
           vec3( 1,  0,  1), vec3(-1,  0,  1), vec3( 1,  0, -1), vec3(-1,  0, -1),
           vec3( 0,  1,  1), vec3( 0, -1,  1), vec3( 0, -1, -1), vec3( 0,  1, -1)
        );

        float CalculatePointShadow(vec3 fragPosWorldSpace, vec3 normal, vec3 lightPos, float layer, float farPlane) {
            vec3 fragToLight = fragPosWorldSpace - lightPos;
            float currentDepth = length(fragToLight) / farPlane;
            
            float shadow = 0.0;
            float bias = 0.01; 
            int samples = 20;
            float viewDistance = length(uViewPos.xyz - fragPosWorldSpace);
            float diskRadius = (1.0 + (viewDistance / farPlane)) / 50.0;
            
            for(int i = 0; i < samples; ++i) {
                float closestDepth = texture(u_PointShadowMap, vec4(fragToLight + sampleOffsetDirections[i] * diskRadius, layer)).r;
                if(currentDepth - bias > closestDepth) shadow += 1.0;
            }
            shadow /= float(samples);
            return shadow;
        }

        float CalculateShadow(vec3 fragPosWorldSpace, vec3 normal, vec3 lightDir, vec3 viewPos) {
            if (shadowParams.x == 0) return 0.0;
            
            // Get view-space Z distance to accurately pick the cascade.
            // In a standard perspective matrix, clipSpace.w is equal to -viewSpace.z.
            vec4 clipSpace = uViewProj * vec4(fragPosWorldSpace, 1.0);
            float viewDistance = abs(clipSpace.w);
            
            int layer = -1;
            for (int i = 0; i < shadowParams.y; ++i) {
                if (viewDistance < cascadeDistances[i]) {
                    layer = i;
                    break;
                }
            }
            if (layer == -1) layer = shadowParams.y - 1;
            
            // Normal offset bias is kept minimal, as hardware Polygon Offset handles slope scaling.
            float dotNL = max(0.0, dot(normal, lightDir));
            float biasMultiplier = sqrt(1.0 - dotNL*dotNL);
            vec3 offsetPos = fragPosWorldSpace + normal * (0.01 + 0.02 * biasMultiplier);
            
            vec4 fragPosLightSpace = lightSpaceMatrices[layer] * vec4(offsetPos, 1.0);
            vec3 projCoords = fragPosLightSpace.xyz / fragPosLightSpace.w;
            projCoords = projCoords * 0.5 + 0.5;
            
            if(projCoords.z > 1.0)
                return 0.0;
                
            float currentDepth = projCoords.z;
            
            // Minimal depth bias since glPolygonOffset does the heavy lifting
            float bias = 0.0005 * (1.0 + float(layer) * 0.5);
            
            float shadow = 0.0;
            vec2 texelSize = 1.0 / vec2(textureSize(u_ShadowMap, 0));
            
            for(int x = -1; x <= 1; ++x) {
                for(int y = -1; y <= 1; ++y) {
                    float pcfDepth = texture(u_ShadowMap, vec3(projCoords.xy + vec2(x, y) * texelSize, float(layer))).r; 
                    shadow += currentDepth - bias > pcfDepth ? 1.0 : 0.0;        
                }    
            }
            shadow /= 9.0;
            
            // Optional: Blend cascades at edges (skipped for simplicity, can be added later)
            
            return shadow;
        }

        float DistributionGGX(vec3 N, vec3 H, float roughness)
        {
            float a = roughness*roughness;
            float a2 = a*a;
            float NdotH = max(dot(N, H), 0.0);
            float NdotH2 = NdotH*NdotH;

            float nom   = a2;
            float denom = (NdotH2 * (a2 - 1.0) + 1.0);
            denom = PI * denom * denom;

            return nom / max(denom, 0.0000001);
        }

        float GeometrySchlickGGX(float NdotV, float roughness)
        {
            float r = (roughness + 1.0);
            float k = (r*r) / 8.0;

            float nom   = NdotV;
            float denom = NdotV * (1.0 - k) + k;

            return nom / denom;
        }

        float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness)
        {
            float NdotV = max(dot(N, V), 0.0);
            float NdotL = max(dot(N, L), 0.0);
            float ggx2 = GeometrySchlickGGX(NdotV, roughness);
            float ggx1 = GeometrySchlickGGX(NdotL, roughness);

            return ggx1 * ggx2;
        }

        vec3 fresnelSchlick(float cosTheta, vec3 F0)
        {
            return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
        }

        vec3 CalcRadiance(vec3 L, vec3 radiance, vec3 N, vec3 V, vec3 albedo, float metallic, float roughness, vec3 F0) {
            vec3 H = normalize(V + L);
            float NdotL = max(dot(N, L), 0.0);

            // Cook-Torrance BRDF
            float NDF = DistributionGGX(N, H, roughness);   
            float G   = GeometrySmith(N, V, L, roughness);      
            vec3 F    = fresnelSchlick(max(dot(H, V), 0.0), F0);
            
            vec3 numerator    = NDF * G * F; 
            float denominator = 4.0 * max(dot(N, V), 0.0) * NdotL + 0.0001;
            vec3 specular = numerator / denominator;
            
            vec3 kS = F;
            vec3 kD = vec3(1.0) - kS;
            kD *= 1.0 - metallic;	  

            return (kD * albedo / PI + specular) * radiance * NdotL;
        }

        void main() {
            MaterialData mat = u_Materials[v_MaterialIndex];
            vec4 albedo = mat.albedo * v_Color;
            
            if (mat.params.z > 0.5) { // hasAlbedoMap
                vec4 texColor = vec4(1.0);
                bool sampled = false;
                
                #if defined(GL_ARB_bindless_texture)
                if (mat.albedoMap.x != 0u || mat.albedoMap.y != 0u) {
                    sampler2D albedoSampler = sampler2D(mat.albedoMap);
                    texColor = texture(albedoSampler, v_TexCoord * mat.uvScale.xy);
                    sampled = true;
                }
                #endif
                
                if (!sampled && mat.fallbackIndices.x >= 0) {
                    texColor = texture(u_FallbackTextureArray, vec3(v_TexCoord * mat.uvScale.xy, float(mat.fallbackIndices.x)));
                }
                
                // Simple sRGB to linear conversion
                texColor.rgb = pow(texColor.rgb, vec3(2.2));
                albedo *= texColor;
            }
            
            float metallic = mat.params.x;
            float roughness = mat.params.y;
            
            if (mat.params.w > 0.5) { // hasMetallicRoughnessMap
                vec4 mr = vec4(1.0);
                bool sampled = false;
                
                #if defined(GL_ARB_bindless_texture)
                if (mat.metallicRoughnessMap.x != 0u || mat.metallicRoughnessMap.y != 0u) {
                    sampler2D mrSampler = sampler2D(mat.metallicRoughnessMap);
                    mr = texture(mrSampler, v_TexCoord * mat.uvScale.zw);
                    sampled = true;
                }
                #endif
                
                if (!sampled && mat.fallbackIndices.y >= 0) {
                    mr = texture(u_FallbackTextureArray, vec3(v_TexCoord * mat.uvScale.zw, float(mat.fallbackIndices.y)));
                }
                
                roughness *= mr.g;
                metallic *= mr.b;
            }
            
            vec3 N = normalize(v_Normal);
            if (mat.params2.x > 0.5) { // hasNormalMap
                vec3 sampledNorm = vec3(0.5, 0.5, 1.0);
                bool sampled = false;
                
                #if defined(GL_ARB_bindless_texture)
                if (mat.normalMap.x != 0u || mat.normalMap.y != 0u) {
                    sampler2D normalSampler = sampler2D(mat.normalMap);
                    sampledNorm = texture(normalSampler, v_TexCoord * mat.uvScale2.xy).rgb;
                    sampled = true;
                }
                #endif
                
                if (!sampled && mat.fallbackIndices.z >= 0) {
                    sampledNorm = texture(u_FallbackTextureArray, vec3(v_TexCoord * mat.uvScale2.xy, float(mat.fallbackIndices.z))).rgb;
                }
                
                vec3 tangentNormal = sampledNorm * 2.0 - 1.0;
                tangentNormal.xy *= mat.params2.z; // normal scale
                
                vec3 T = normalize(v_Tangent - dot(v_Tangent, N) * N);
                if (length(v_Tangent) < 0.01) {
                    // Screen-space derivative cotangent frame fallback
                    vec3 dp1 = dFdx(v_FragPos);
                    vec3 dp2 = dFdy(v_FragPos);
                    vec2 duv1 = dFdx(v_TexCoord);
                    vec2 duv2 = dFdy(v_TexCoord);
                    vec3 dp2perp = cross(dp2, N);
                    vec3 dp1perp = cross(N, dp1);
                    T = normalize(dp2perp * duv1.x + dp1perp * duv2.x);
                }
                vec3 B = normalize(cross(N, T));
                mat3 TBN = mat3(T, B, N);
                N = normalize(TBN * tangentNormal);
            }

            vec3 V = normalize(uViewPos.xyz - v_FragPos);
            
            // Apply Wetness (envParams.x)
            float wetness = envParams.x;
            albedo.rgb *= mix(1.0, 0.5, wetness); // Darken albedo when wet
            roughness = mix(roughness, 0.05, wetness); // Smooth surface when wet
            
            vec3 F0 = vec3(0.04); 
            // Increase F0 when wet to simulate water puddle reflectivity
            F0 = mix(F0, vec3(0.02), wetness); 
            F0 = mix(F0, albedo.rgb, metallic);
            
            vec3 Lo = vec3(0.0);
            
            // Submerged water extinction evaluation (Approach A.3)
            vec3 sunTransmittance = vec3(1.0);
            vec3 ambientTransmittance = vec3(1.0);

            if (u_BodyCount > 0) {
                int bestBodyIdx = -1;
                int bestPriority = -999999;
                for (int i = 0; i < u_BodyCount; ++i) {
                    if (u_WaterBodies[i].BodyMeta.x == 5) continue; // Exclude waterfalls
                    bool inside = true;
                    if (u_WaterBodies[i].BodyMeta.x != 0) { // Not infinite ocean
                        vec4 b = u_WaterBodies[i].BoundsXZ;
                        if (v_FragPos.x < b.x || v_FragPos.x > b.z || v_FragPos.z < b.y || v_FragPos.z > b.w) {
                            inside = false;
                        }
                    }
                    if (inside && u_WaterBodies[i].BodyMeta.y > bestPriority) {
                        bestPriority = u_WaterBodies[i].BodyMeta.y;
                        bestBodyIdx = i;
                    }
                }

                if (bestBodyIdx >= 0) {
                    float surfaceZ = u_WaterBodies[bestBodyIdx].DepthParams.w;
                    float depthBelowSurface = surfaceZ - v_FragPos.y;
                    if (depthBelowSurface > 0.0) {
                        vec3 baseExtinction = ComputeWaterExtinctionCoeff(u_WaterBodies[bestBodyIdx]);
                        float vis = (u_UnderwaterVisibility > 0.0) ? u_UnderwaterVisibility : 0.25;
                        vec3 extinctionCoeff = vis * baseExtinction;

                        vec3 L_air = (dirDir.w > 0.5) ? normalize(-dirDir.xyz) : vec3(0.0, 1.0, 0.0);
                        vec3 refractedRay = (L_air.y > 0.0) ? refract(-L_air, vec3(0.0, 1.0, 0.0), 1.0 / 1.3333) : vec3(0.0);
                        vec3 sunDirWater = (length(refractedRay) > 0.001) ? normalize(-refractedRay) : L_air;

                        float sunPath = depthBelowSurface / max(sunDirWater.y, 0.05);
                        vec3 rawSunT = exp(-extinctionCoeff * sunPath);
                        vec3 rawAmbientT = exp(-extinctionCoeff * depthBelowSurface);

                        // Smooth fade over first 1.0m to eliminate flat-rest waterline flicker
                        float submersionBlend = smoothstep(0.0, 1.0, depthBelowSurface);
                        sunTransmittance = clamp(mix(vec3(1.0), rawSunT, submersionBlend), vec3(0.0), vec3(1.0));
                        ambientTransmittance = clamp(mix(vec3(1.0), rawAmbientT, submersionBlend), vec3(0.0), vec3(1.0));
                    }
                }
            }

            // Directional Light
            if (dirDir.w > 0.5) {
                vec3 L = normalize(-dirDir.xyz);
                // Optical Fresnel transmission and beam solid-angle compression (tau_flux = cosTheta_air / cosTheta_water * (1 - F))
                float cosAir = max(L.y, 0.001);
                float sinWater2 = (1.0 - cosAir * cosAir) / (1.3333 * 1.3333);
                float cosWater = sqrt(max(1.0 - sinWater2, 0.001));
                float F_water = 0.02 + 0.98 * pow(1.0 - cosAir, 5.0);
                float tau_flux = clamp((cosAir / cosWater) * (1.0 - F_water), 0.7, 1.3);

                vec3 radiance = dirDiff.rgb * sunTransmittance * tau_flux;
                
                float rawShadow = CalculateShadow(v_FragPos, N, L, uViewPos.xyz);
                // Submerged forward Mie scattering softens underwater shadows (prevents pitch black air shadows on seabed)
                float shadow = mix(rawShadow, rawShadow * 0.5, ambientTransmittance.b < 0.99 ? 0.4 : 0.0);
                
                Lo += (1.0 - shadow) * CalcRadiance(L, radiance, N, V, albedo.rgb, metallic, roughness, F0);
            }

            
            // Point Lights (Tile-based Forward+ Culling)
            ivec2 tileCoords = ivec2(gl_FragCoord.xy) / 16;
            ivec2 numTiles = ivec2(ceil(u_ScreenSize / 16.0));
            uint tileIndex = uint(tileCoords.y * numTiles.x + tileCoords.x);
            uint baseIndex = tileIndex * (1u + 1024u); // 1024 is MAX_LIGHTS_PER_TILE
            
            uint numPointsInTile = u_VisibleLightIndices[baseIndex];
            
            for(uint j = 0; j < numPointsInTile; j++) {
                uint i = u_VisibleLightIndices[baseIndex + 1 + j];
                
                if(u_PointLights[i].position.w < 0.5) continue;
                
                vec3 L = normalize(u_PointLights[i].position.xyz - v_FragPos);
                float distance = length(u_PointLights[i].position.xyz - v_FragPos);
                float attenuation = 1.0 / (u_PointLights[i].attenuation.x + u_PointLights[i].attenuation.y * distance + u_PointLights[i].attenuation.z * (distance * distance));
                vec3 radiance = u_PointLights[i].diffuse.rgb * attenuation;
                
                float shadow = 0.0;
                if (u_PointLights[i].shadowParams.x > 0.5) {
                    shadow = CalculatePointShadow(v_FragPos, N, u_PointLights[i].position.xyz, u_PointLights[i].shadowParams.y, u_PointLights[i].shadowParams.z);
                }
                
                Lo += (1.0 - shadow) * CalcRadiance(L, radiance, N, V, albedo.rgb, metallic, roughness, F0);
            }
            
            // Spot Lights
            int numSpots = uLightCounts.y;
            for(int i = 0; i < numSpots; i++) {
                if(u_SpotLights[i].position.w < 0.5) continue;
                
                vec3 L = normalize(u_SpotLights[i].position.xyz - v_FragPos);
                float distance = length(u_SpotLights[i].position.xyz - v_FragPos);
                float attenuation = 1.0 / (u_SpotLights[i].attenuation.x + u_SpotLights[i].attenuation.y * distance + u_SpotLights[i].attenuation.z * (distance * distance));
                
                float theta = dot(L, normalize(-u_SpotLights[i].direction.xyz)); 
                float epsilon = u_SpotLights[i].cutoffs.x - u_SpotLights[i].cutoffs.y;
                float intensity = clamp((theta - u_SpotLights[i].cutoffs.y) / epsilon, 0.0, 1.0);
                
                vec3 radiance = u_SpotLights[i].diffuse.rgb * attenuation * intensity;
                
                float shadow = 0.0;
                if (u_SpotLights[i].shadowParams.x > 0.5) {
                    shadow = CalculateSpotShadow(v_FragPos, N, L, u_SpotLights[i].lightSpaceMatrix, u_SpotLights[i].shadowParams.y);
                }
                
                Lo += (1.0 - shadow) * CalcRadiance(L, radiance, N, V, albedo.rgb, metallic, roughness, F0);
            }

            // Ambient Occlusion
            float ao = mat.params2.w; // scalar aoValue (default 1.0)
            if (mat.params2.y > 0.5) { // hasAOMap
                vec4 aoSample = vec4(1.0);
                bool sampled = false;
                
                #if defined(GL_ARB_bindless_texture)
                if (mat.aoMap.x != 0u || mat.aoMap.y != 0u) {
                    sampler2D aoSampler = sampler2D(mat.aoMap);
                    aoSample = texture(aoSampler, v_TexCoord * mat.uvScale2.zw);
                    sampled = true;
                }
                #endif
                
                if (!sampled && mat.fallbackIndices.w >= 0) {
                    aoSample = texture(u_FallbackTextureArray, vec3(v_TexCoord * mat.uvScale2.zw, float(mat.fallbackIndices.w)));
                }
                
                ao *= aoSample.r;
            }

            // Screen Space Ambient Occlusion (SSAO)
            vec2 screenTexCoords = gl_FragCoord.xy / u_ScreenSize;
            float ssao = texture(u_SSAOTexture, screenTexCoords).r;

            // Ambient modulated by Material AO and SSAO, attenuated by submerged depth
            vec3 ambient = vec3(0.03) * albedo.rgb * ao * ssao; 
            if (dirDir.w > 0.5) {
               ambient *= dirAmb.rgb;
            }
            ambient *= ambientTransmittance;
            
            vec3 color = ambient + Lo;
            
            // Physically grounded natural lightning illumination
            // Bounces off upward-facing surfaces according to material albedo and specular wetness
            if (envParams.y > 0.0) {
                vec3 flashColor = vec3(0.92, 0.96, 1.0);
                float skyUp = clamp(N.y * 0.7 + 0.3, 0.0, 1.0);
                vec3 groundFlash = albedo.rgb * skyUp * flashColor * (envParams.y * 1.5);
                groundFlash += F0 * flashColor * (envParams.y * 0.6) * (1.0 - roughness);
                color += groundFlash;
            }
            
            FragColor = vec4(color, albedo.a);
        }
    )";
    
    auto shader = std::make_shared<Shader>(vsrc, fsrc, false);
    shader->bindUniformBlock("CameraEnvData", 0);
    s_Shaders[name] = shader;
    return shader;
}

void ResourceManager::CleanUp()
{
    for (auto it = s_Shaders.begin(); it != s_Shaders.end(); ) {
        if (it->second.expired()) {
            it = s_Shaders.erase(it);
        } else {
            ++it;
        }
    }
    
    for (auto it = s_Textures.begin(); it != s_Textures.end(); ) {
        if (it->second.expired()) {
            it = s_Textures.erase(it);
        } else {
            ++it;
        }
    }
}

std::shared_ptr<Shader> ResourceManager::GetSkyboxCubemapShader()
{
    static std::shared_ptr<Shader> skyboxShader;
    
    if (!skyboxShader)
    {
        std::string vertexSrc = R"(
        #version 460 core
        layout (location = 0) in vec3 a_Position;

        out vec3 v_TexCoords;

        layout (std140, binding = 0) uniform CameraData {
            mat4 uProjection;
            mat4 uView;
            vec4 uViewPos;
        };

        void main() {
            v_TexCoords = a_Position;
            // Remove translation from the view matrix
            mat4 rotView = mat4(mat3(uView));
            vec4 clipPos = uProjection * rotView * vec4(a_Position, 1.0);
            
            // Force Z to W so depth is always 1.0 (far plane)
            gl_Position = clipPos.xyww;
        }
        )";

        std::string fragmentSrc = R"(
        #version 460 core
        in vec3 v_TexCoords;
        out vec4 FragColor;

        uniform samplerCube u_Skybox;

        void main() {
            FragColor = texture(u_Skybox, v_TexCoords);
        }
        )";

        skyboxShader = std::make_shared<Shader>(vertexSrc, fragmentSrc, false);
    }
    
    return skyboxShader;
}

std::shared_ptr<Shader> ResourceManager::GetSkyboxProceduralShader()
{
    static std::shared_ptr<Shader> proceduralShader;
    
    if (!proceduralShader)
    {
        proceduralShader = std::make_shared<Shader>(
            "Utility/shader/sky/SkyboxProcedural.vert",
            "Utility/shader/sky/SkyDome.frag"
        );
    }
    
    return proceduralShader;
}

std::shared_ptr<Shader> ResourceManager::GetVolumetricCloudsShader()
{
    static std::shared_ptr<Shader> volumetricCloudsShader;

    if (!volumetricCloudsShader)
    {
        volumetricCloudsShader = std::make_shared<Shader>(
            "Utility/shader/sky/SkyboxProcedural.vert",
            "Utility/shader/sky/VolumetricClouds.frag"
        );
    }

    return volumetricCloudsShader;
}

std::shared_ptr<Shader> ResourceManager::GetParticleShader()
{
    static std::shared_ptr<Shader> particleShader;
    
    if (!particleShader)
    {
        std::string vertexSrc = R"(
        #version 460 core
        
        // Quad Geometry
        layout (location = 0) in vec2 a_QuadPosition;
        layout (location = 1) in vec2 a_QuadTexCoord;
        
        // Instance Data
        layout (location = 2) in vec4 a_PositionSize;
        layout (location = 3) in vec4 a_ColorAlpha;
        layout (location = 4) in vec4 a_VelocityOrRotation;

        out vec2 v_TexCoord;
        out vec4 v_Color;

        layout (std140, binding = 0) uniform CameraEnvData {
            mat4 uViewProj;
            mat4 PrevViewProjection;
            mat4 UnjitteredViewProjection;
            mat4 UnjitteredViewProjectionInverse;
            mat4 UnjitteredRotOnlyViewProjInverse;
            mat4 PrevRotOnlyViewProj;
            vec4 Jitter;
            vec4 uViewPos;
            ivec4 uLightCounts;
            vec4 uDirLightDir;
            vec4 uDirLightAmbient;
            vec4 uDirLightDiffuse;
            vec4 uDirLightSpecular;
            vec4 uEnvironmentParams;
            vec4 uWindDirection;
        };

        uniform vec3 u_CameraRight;
        uniform vec3 u_CameraUp;
        uniform int u_IsRain;

        void main() {
            v_TexCoord = a_QuadTexCoord;
            v_Color = a_ColorAlpha;
            
            vec3 particleCenter = a_PositionSize.xyz;
            float size = a_PositionSize.w;
            
            vec3 velocity = a_VelocityOrRotation.xyz;
            vec3 dir = length(velocity) > 0.01 ? normalize(velocity) : vec3(0, -1, 0);
            
            vec3 vertexPos;
            if (u_IsRain == 1) {
                // Streak mode: stretch along velocity
                vec3 cameraForward = cross(u_CameraRight, u_CameraUp);
                vec3 right = cross(dir, cameraForward);
                float rightLen = length(right);
                right = (rightLen < 0.0001) ? u_CameraRight : (right / rightLen);
                
                // Stretch quad: Y axis along velocity, X axis along right
                float stretch = length(velocity) * 0.1;
                vertexPos = particleCenter 
                          + right * a_QuadPosition.x * size 
                          + dir * a_QuadPosition.y * size * stretch;
            } else {
                // Billboard mode with slight motion blur (stretch)
                float rotation = a_VelocityOrRotation.w;
                float c = cos(rotation);
                float s = sin(rotation);
                
                // Rotate quad coordinates
                vec2 rotatedPos = vec2(
                    a_QuadPosition.x * c - a_QuadPosition.y * s,
                    a_QuadPosition.x * s + a_QuadPosition.y * c
                );
                
                // Apply a very slight stretch along velocity direction in world space
                float stretch = length(velocity) * 0.02; // very mild stretch for snow
                vec3 cameraForward = cross(u_CameraRight, u_CameraUp);
                vec3 right = cross(dir, cameraForward);
                float rightLen = length(right);
                right = (rightLen < 0.0001) ? u_CameraRight : (right / rightLen);
                
                // We mix standard billboard up/right with the velocity vectors
                vec3 upVector = normalize(mix(u_CameraUp, -dir, 0.5));
                vec3 rightVector = normalize(mix(u_CameraRight, right, 0.5));
                
                vertexPos = particleCenter 
                          + rightVector * rotatedPos.x * size 
                          + upVector * rotatedPos.y * size * (1.0 + stretch);
            }
            
            gl_Position = uViewProj * vec4(vertexPos, 1.0);
        }
        )";

        std::string fragmentSrc = R"(
        #version 460 core
        
        in vec2 v_TexCoord;
        in vec4 v_Color;
        
        out vec4 FragColor;

        void main() {
            // Soft radial falloff for natural snowflake/raindrop
            vec2 p = v_TexCoord - vec2(0.5);
            float dist = length(p) * 2.0; // 0 at center, 1 at edge
            
            // Gaussian-ish curve for softer edges than smoothstep
            float alpha = exp(-dist * dist * 4.0);
            
            // Softly fade the very outer edge to 0 to prevent box clipping
            alpha *= (1.0 - smoothstep(0.6, 1.0, dist));
            
            FragColor = v_Color * vec4(1.0, 1.0, 1.0, alpha);
        }
        )";

        particleShader = std::make_shared<Shader>(vertexSrc, fragmentSrc, false);
        particleShader->bindUniformBlock("CameraEnvData", 0);
    }
    
    return particleShader;
}

std::shared_ptr<Shader> ResourceManager::GetWaterShader()
{
    static std::shared_ptr<Shader> waterShader;
    if (!waterShader) {
        waterShader = std::make_shared<Shader>("Utility/shader/Water.vert", "Utility/shader/Water.frag");
    }
    return waterShader;
}

std::shared_ptr<Shader> ResourceManager::GetCloudNoiseComputeShader()
{
    static std::shared_ptr<Shader> computeShader;
    
    if (!computeShader)
    {
        computeShader = Shader::CreateCompute("Utility/shader/sky/CloudNoise.comp");
    }
    
    return computeShader;
}

std::shared_ptr<Texture3D> ResourceManager::GetCloudNoiseTexture()
{
    static std::shared_ptr<Texture3D> cloudNoiseTexture;
    
    if (!cloudNoiseTexture)
    {
        // 128x128x128 3D texture
        const int size = 128;
        cloudNoiseTexture = std::make_shared<Texture3D>(size, size, size, nullptr, TextureFormat::RGBA8, true);
        cloudNoiseTexture->setWrapS(TextureWrap::Repeat);
        cloudNoiseTexture->setWrapT(TextureWrap::Repeat);
        cloudNoiseTexture->setWrapR(TextureWrap::Repeat);
        
        auto computeShader = GetCloudNoiseComputeShader();
        if (computeShader && computeShader->isValid())
        {
            computeShader->use();
            // Bind image unit 0 for writing
            cloudNoiseTexture->bindImage(0, GL_WRITE_ONLY, GL_RGBA8);
            
            // Local size is 8x8x8
            const int localSize = 8;
            int dispatchCount = size / localSize;
            
            // Run compute shader
            computeShader->dispatchCompute(dispatchCount, dispatchCount, dispatchCount);
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
            
            // Generate mipmaps for faster raymarching sampling (LOD based on distance)
            cloudNoiseTexture->generateMipmaps();
            
            computeShader->unuse();
        }
    }
    
    return cloudNoiseTexture;
}

std::shared_ptr<Shader> ResourceManager::GetWeatherMapShader()
{
    static std::shared_ptr<Shader> weatherShader;

    if (!weatherShader)
    {
        weatherShader = Shader::CreateCompute("Utility/shader/sky/WeatherMap.comp");
    }

    return weatherShader;
}

std::shared_ptr<Texture2D> ResourceManager::GetWeatherMapTexture()
{
    static std::shared_ptr<Texture2D> weatherMapTexture;

    if (!weatherMapTexture)
    {
        const int size = 512;
        weatherMapTexture = std::make_shared<Texture2D>(size, size, nullptr, TextureFormat::RGBA8, true);
        weatherMapTexture->setWrapS(TextureWrap::Repeat);
        weatherMapTexture->setWrapT(TextureWrap::Repeat);

        auto computeShader = GetWeatherMapShader();
        if (computeShader && computeShader->isValid())
        {
            computeShader->use();
            weatherMapTexture->bindImage(0, GL_WRITE_ONLY, GL_RGBA8);

            const int localSize = 16;
            int dispatchCount = size / localSize;
            computeShader->dispatchCompute(dispatchCount, dispatchCount, 1);
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);

            weatherMapTexture->generateMipmaps();
            computeShader->unuse();
        }
    }

    return weatherMapTexture;
}

std::shared_ptr<Texture2D> ResourceManager::GetCirrusLUTTexture()
{
    static std::shared_ptr<Texture2D> cirrusLUTTexture;

    if (!cirrusLUTTexture)
    {
        const int size = 512;
        cirrusLUTTexture = std::make_shared<Texture2D>(size, size, nullptr, TextureFormat::RGBA8, true);
        cirrusLUTTexture->setWrapS(TextureWrap::Repeat);
        cirrusLUTTexture->setWrapT(TextureWrap::Repeat);
        cirrusLUTTexture->setMinFilter(TextureFilter::LinearMipmapLinear);
        cirrusLUTTexture->setMagFilter(TextureFilter::Linear);

        float maxAniso = 1.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &maxAniso);
        cirrusLUTTexture->setAnisotropy(std::min(8.0f, maxAniso));

        auto computeShader = Shader::CreateCompute("Utility/shader/sky/GenerateCirrusLUT.comp");
        if (computeShader && computeShader->isValid())
        {
            computeShader->use();
            cirrusLUTTexture->bindImage(0, GL_WRITE_ONLY, GL_RGBA8);

            const int localSize = 16;
            const int dispatchCount = size / localSize;
            computeShader->dispatchCompute(dispatchCount, dispatchCount, 1);
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);

            cirrusLUTTexture->generateMipmaps();
            glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
            computeShader->unuse();
        }
        else
        {
            std::cerr << "[ResourceManager] ERROR: Failed to load or compile Utility/shader/sky/GenerateCirrusLUT.comp\n";
            const unsigned char clearColor[4] = { 0, 0, 0, 0 };
            glClearTexImage(cirrusLUTTexture->getRendererID(), 0, GL_RGBA, GL_UNSIGNED_BYTE, clearColor);
            cirrusLUTTexture->generateMipmaps();
            glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
        }
    }

    return cirrusLUTTexture;
}

} // namespace HuntEngine
