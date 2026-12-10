#pragma once
#include "Shaders/Shader.hpp"
#include "Texture/Texture.hpp"
#include <unordered_map>
#include <glm/glm.hpp>
#include <memory>
#include <variant>
#include <string>

#include "Texture/CubemapTexture.hpp"

#include "Renderer/SceneData.hpp"

namespace HuntEngine {

using UniformValue = std::variant<
    bool, int, float,
    glm::vec2, glm::vec3, glm::vec4,
    glm::mat3, glm::mat4,
    std::shared_ptr<Texture2D>,
    std::shared_ptr<CubemapTexture>,
    std::shared_ptr<Texture3D>
>;

class Material
{
public:
    explicit Material(std::shared_ptr<Shader> shader);
    ~Material() = default;

    Material(const Material&) = delete;
    Material& operator=(const Material&) = delete;
    Material(Material&& other) noexcept = default;
    Material& operator=(Material&& other) noexcept = default;

    void SetUniform(const std::string& name, const UniformValue& value);
    
    // Convenience setters
    void SetTexture(const std::string& name, std::shared_ptr<Texture2D> texture);
    std::shared_ptr<Texture2D> GetTexture(const std::string& name) const;
    bool HasTexture(const std::string& name) const;
    void SetCubemapTexture(const std::string& name, std::shared_ptr<CubemapTexture> texture);
    void SetTexture3D(const std::string& name, std::shared_ptr<Texture3D> texture);
    void SetFloat(const std::string& name, float value);
    void SetInt(const std::string& name, int value);
    void SetVec2(const std::string& name, const glm::vec2& value);
    void SetVec3(const std::string& name, const glm::vec3& value);
    void SetVec4(const std::string& name, const glm::vec4& value);
    void SetMat4(const std::string& name, const glm::mat4& value);

    template <typename T>
    T GetUniformOr(const std::string& name, const T& fallback) const
    {
        auto it = m_Uniforms.find(name);
        if (it != m_Uniforms.end()) {
            if (const auto* val = std::get_if<T>(&it->second)) {
                return *val;
            }
        }
        return fallback;
    }

    // PBR Material Convenience Setters
    void SetAlbedo(const glm::vec4& color);
    void SetAlbedo(const glm::vec3& color);
    void SetAlbedoMap(std::shared_ptr<Texture2D> texture);
    void SetMetallic(float metallic);
    void SetRoughness(float roughness);
    void SetMetallicRoughnessMap(std::shared_ptr<Texture2D> texture);
    void SetNormalMap(std::shared_ptr<Texture2D> texture, float scale = 1.0f);
    void SetAOMap(std::shared_ptr<Texture2D> texture);
    void SetAO(float aoValue);

    void Apply() const;
    void Apply(const std::shared_ptr<Shader>& overrideShader) const;

    std::shared_ptr<Shader> GetShader() const { return m_Shader; }
    std::shared_ptr<Material> Clone() const;

    bool IsDoubleSided() const { return m_IsDoubleSided; }
    void SetDoubleSided(bool doubleSided) { m_IsDoubleSided = doubleSided; }

    bool IsDepthMask() const { return m_IsDepthMask; }
    void SetDepthMask(bool depthMask) { m_IsDepthMask = depthMask; }
    bool IsTransparent() const { return m_IsTransparent; }
    void SetTransparent(bool transparent) { m_IsTransparent = transparent; }

    // Bind a pre-allocated UBO during Apply() — avoids per-frame string-matched setFloat calls
    void SetUniformBuffer(std::shared_ptr<class UniformBuffer> ubo, uint32_t binding);

    MaterialData GetMaterialData() const;

private:
    bool m_IsDoubleSided = false;
    bool m_IsTransparent = false;
    bool m_IsDepthMask = false;
    std::shared_ptr<Shader> m_Shader;
    std::unordered_map<std::string, UniformValue> m_Uniforms;
    std::shared_ptr<class UniformBuffer> m_CustomUBO = nullptr;
    uint32_t m_CustomUBOBinding = 0;
};

} // namespace HuntEngine