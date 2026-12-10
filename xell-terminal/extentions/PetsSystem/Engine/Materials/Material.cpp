#include "Material.hpp"
#include "Renderer/UniformBuffer.hpp"

namespace HuntEngine {

Material::Material(std::shared_ptr<Shader> shader)
    : m_Shader(shader)
{
}

void Material::SetUniform(const std::string& name, const UniformValue& value)
{
    m_Uniforms[name] = value;
}

void Material::SetTexture(const std::string& name, std::shared_ptr<Texture2D> texture)
{
    m_Uniforms[name] = texture;
}

void Material::SetCubemapTexture(const std::string& name, std::shared_ptr<CubemapTexture> texture)
{
    m_Uniforms[name] = texture;
}

void Material::SetTexture3D(const std::string& name, std::shared_ptr<Texture3D> texture)
{
    m_Uniforms[name] = texture;
}

void Material::SetFloat(const std::string& name, float value)
{
    m_Uniforms[name] = value;
}

void Material::SetInt(const std::string& name, int value)
{
    m_Uniforms[name] = value;
}

void Material::SetVec2(const std::string& name, const glm::vec2& value)
{
    m_Uniforms[name] = value;
}

void Material::SetVec3(const std::string& name, const glm::vec3& value)
{
    m_Uniforms[name] = value;
}

void Material::SetVec4(const std::string& name, const glm::vec4& value)
{
    m_Uniforms[name] = value;
}

void Material::SetMat4(const std::string& name, const glm::mat4& value)
{
    m_Uniforms[name] = value;
}

void Material::SetAlbedo(const glm::vec4& color)
{
    SetVec4("u_Albedo", color);
}

void Material::SetAlbedo(const glm::vec3& color)
{
    SetVec3("u_Albedo", color);
}

void Material::SetAlbedoMap(std::shared_ptr<Texture2D> texture)
{
    SetTexture("u_AlbedoMap", texture);
}

void Material::SetMetallic(float metallic)
{
    SetFloat("u_Metallic", metallic);
}

void Material::SetRoughness(float roughness)
{
    SetFloat("u_Roughness", roughness);
}

void Material::SetMetallicRoughnessMap(std::shared_ptr<Texture2D> texture)
{
    SetTexture("u_MetallicRoughnessMap", texture);
}

void Material::SetNormalMap(std::shared_ptr<Texture2D> texture, float scale)
{
    SetTexture("u_NormalMap", texture);
    SetFloat("u_NormalScale", scale);
}

void Material::SetAOMap(std::shared_ptr<Texture2D> texture)
{
    SetTexture("u_AOMap", texture);
}

void Material::SetAO(float aoValue)
{
    SetFloat("u_AO", aoValue);
}

void Material::Apply() const
{
    Apply(m_Shader);
}

void Material::Apply(const std::shared_ptr<Shader>& overrideShader) const
{
    if (!overrideShader || !overrideShader->isValid()) return;

    overrideShader->use();

    uint32_t currentTextureSlot = 0;

    for (const auto& [name, value] : m_Uniforms)
    {
        std::visit([&](auto&& arg) {
            using T = std::decay_t<decltype(arg)>;
            
            if constexpr (std::is_same_v<T, bool>)
                overrideShader->setBool(name, arg);
            else if constexpr (std::is_same_v<T, int>)
                overrideShader->setInt(name, arg);
            else if constexpr (std::is_same_v<T, float>)
                overrideShader->setFloat(name, arg);
            else if constexpr (std::is_same_v<T, glm::vec2>)
                overrideShader->setVec2(name, arg);
            else if constexpr (std::is_same_v<T, glm::vec3>)
                overrideShader->setVec3(name, arg);
            else if constexpr (std::is_same_v<T, glm::vec4>)
                overrideShader->setVec4(name, arg);
            else if constexpr (std::is_same_v<T, glm::mat3>)
                overrideShader->setMat3(name, arg);
            else if constexpr (std::is_same_v<T, glm::mat4>)
                overrideShader->setMat4(name, arg);
            else if constexpr (std::is_same_v<T, std::shared_ptr<Texture2D>>)
            {
                if (arg && arg->isValid())
                {
                    arg->bind(currentTextureSlot);
                    overrideShader->setInt(name, static_cast<int>(currentTextureSlot));
                    currentTextureSlot++;
                }
            }
            else if constexpr (std::is_same_v<T, std::shared_ptr<CubemapTexture>>)
            {
                if (arg)
                {
                    arg->Bind(currentTextureSlot);
                    overrideShader->setInt(name, static_cast<int>(currentTextureSlot));
                    currentTextureSlot++;
                }
            }
            else if constexpr (std::is_same_v<T, std::shared_ptr<Texture3D>>)
            {
                if (arg && arg->isValid())
                {
                    arg->bind(currentTextureSlot);
                    overrideShader->setInt(name, static_cast<int>(currentTextureSlot));
                    currentTextureSlot++;
                }
            }
        }, value);
    }

    // Bind any attached Uniform Buffer Object (e.g. WaterBodyUniforms)
    if (m_CustomUBO) {
        m_CustomUBO->Bind(m_CustomUBOBinding);
    }
}

void Material::SetUniformBuffer(std::shared_ptr<UniformBuffer> ubo, uint32_t binding) {
    m_CustomUBO = ubo;
    m_CustomUBOBinding = binding;
}

std::shared_ptr<Material> Material::Clone() const
{
    auto cloned = std::make_shared<Material>(m_Shader);
    cloned->m_Uniforms = m_Uniforms;
    return cloned;
}

MaterialData Material::GetMaterialData() const
{
    MaterialData data = {};
    
    // Defaults
    data.albedo = glm::vec4(1.0f);
    data.params = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f); // metallic=0, roughness=1, hasAlbedo=0, hasMetallicRoughness=0
    data.params2 = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f); // hasNormalMap=0, hasAOMap=0, normalScale=1.0, aoValue=1.0
    data.albedoMap = 0;
    data.metallicRoughnessMap = 0;
    data.normalMap = 0;
    data.aoMap = 0;
    data.fallbackIndices = glm::ivec4(-1);
    data.uvScale = glm::vec4(1.0f);
    data.uvScale2 = glm::vec4(1.0f);
    
    if (auto it = m_Uniforms.find("u_Albedo"); it != m_Uniforms.end()) {
        if (auto* vec = std::get_if<glm::vec4>(&it->second)) {
            data.albedo = *vec;
        } else if (auto* vec3 = std::get_if<glm::vec3>(&it->second)) {
            data.albedo = glm::vec4(*vec3, 1.0f);
        }
    }
    
    if (auto it = m_Uniforms.find("u_Metallic"); it != m_Uniforms.end()) {
        if (auto* val = std::get_if<float>(&it->second)) {
            data.params.x = *val;
        }
    }
    
    if (auto it = m_Uniforms.find("u_Roughness"); it != m_Uniforms.end()) {
        if (auto* val = std::get_if<float>(&it->second)) {
            data.params.y = *val;
        }
    }

    if (auto it = m_Uniforms.find("u_NormalScale"); it != m_Uniforms.end()) {
        if (auto* val = std::get_if<float>(&it->second)) {
            data.params2.z = *val;
        }
    }

    if (auto it = m_Uniforms.find("u_AO"); it != m_Uniforms.end()) {
        if (auto* val = std::get_if<float>(&it->second)) {
            data.params2.w = *val;
        }
    }
    
    if (auto it = m_Uniforms.find("u_AlbedoMap"); it != m_Uniforms.end()) {
        if (auto* tex = std::get_if<std::shared_ptr<Texture2D>>(&it->second)) {
            if (*tex && (*tex)->isValid()) {
                data.params.z = 1.0f; // hasAlbedoMap
                data.albedoMap = (*tex)->getBindlessHandle();
                if (data.albedoMap != 0) {
                    (*tex)->makeBindlessResident();
                }
                glm::vec2 scale;
                data.fallbackIndices.x = (*tex)->getFallbackLayer(scale);
                data.uvScale.x = scale.x;
                data.uvScale.y = scale.y;
            }
        }
    }
    
    if (auto it = m_Uniforms.find("u_MetallicRoughnessMap"); it != m_Uniforms.end()) {
        if (auto* tex = std::get_if<std::shared_ptr<Texture2D>>(&it->second)) {
            if (*tex && (*tex)->isValid()) {
                data.params.w = 1.0f; // hasMetallicRoughnessMap
                data.metallicRoughnessMap = (*tex)->getBindlessHandle();
                if (data.metallicRoughnessMap != 0) {
                    (*tex)->makeBindlessResident();
                }
                glm::vec2 scale;
                data.fallbackIndices.y = (*tex)->getFallbackLayer(scale);
                data.uvScale.z = scale.x;
                data.uvScale.w = scale.y;
            }
        }
    }

    if (auto it = m_Uniforms.find("u_NormalMap"); it != m_Uniforms.end()) {
        if (auto* tex = std::get_if<std::shared_ptr<Texture2D>>(&it->second)) {
            if (*tex && (*tex)->isValid()) {
                data.params2.x = 1.0f; // hasNormalMap
                data.normalMap = (*tex)->getBindlessHandle();
                if (data.normalMap != 0) {
                    (*tex)->makeBindlessResident();
                }
                glm::vec2 scale;
                data.fallbackIndices.z = (*tex)->getFallbackLayer(scale);
                data.uvScale2.x = scale.x;
                data.uvScale2.y = scale.y;
            }
        }
    }

    if (auto it = m_Uniforms.find("u_AOMap"); it != m_Uniforms.end()) {
        if (auto* tex = std::get_if<std::shared_ptr<Texture2D>>(&it->second)) {
            if (*tex && (*tex)->isValid()) {
                data.params2.y = 1.0f; // hasAOMap
                data.aoMap = (*tex)->getBindlessHandle();
                if (data.aoMap != 0) {
                    (*tex)->makeBindlessResident();
                }
                glm::vec2 scale;
                data.fallbackIndices.w = (*tex)->getFallbackLayer(scale);
                data.uvScale2.z = scale.x;
                data.uvScale2.w = scale.y;
            }
        }
    }
    
    return data;
}

} // namespace HuntEngine

namespace HuntEngine {
std::shared_ptr<Texture2D> Material::GetTexture(const std::string& name) const {
    auto it = m_Uniforms.find(name);
    if (it != m_Uniforms.end()) {
        if (std::holds_alternative<std::shared_ptr<Texture2D>>(it->second)) {
            return std::get<std::shared_ptr<Texture2D>>(it->second);
        }
    }
    return nullptr;
}

bool Material::HasTexture(const std::string& name) const {
    auto it = m_Uniforms.find(name);
    if (it != m_Uniforms.end()) {
        return std::holds_alternative<std::shared_ptr<Texture2D>>(it->second);
    }
    return false;
}
}
