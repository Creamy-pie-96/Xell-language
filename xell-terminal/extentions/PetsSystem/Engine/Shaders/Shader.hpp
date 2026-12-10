#pragma once

#include <string>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
namespace HuntEngine {
class Shader
{
public:
    Shader(const std::string& vertexShader, const std::string& fragmentShader, bool fromFile = true, const std::vector<std::string>& defines = {});
    ~Shader();
    
    struct ComputeTag {};
    
    // Factory for compute shaders
    static std::shared_ptr<Shader> CreateCompute(const std::string& computeSource, bool fromFile = true, const std::vector<std::string>& defines = {});

    // Rule of 5
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    Shader(Shader&& other) noexcept;
    Shader& operator=(Shader&& other) noexcept;

    void use();
    void unuse();
    uint32_t getID() const { return id; }
    
    // Compute shader support
    void dispatchCompute(uint32_t num_groups_x, uint32_t num_groups_y, uint32_t num_groups_z, bool insertBarrier = true) const;
    
    void setBool(const std::string& name, bool value) const;
    void setInt(const std::string& name, int value) const;
    void setFloat(const std::string& name, float value) const;
    void setVec2(const std::string& name, float x, float y) const;
    void setVec2(const std::string& name, const glm::vec2& v) const;
    void setVec3(const std::string& name, float x, float y, float z) const;
    void setVec3(const std::string& name, const glm::vec3& v) const;
    void setVec4(const std::string& name, float x, float y, float z, float w) const;
    void setVec4(const std::string& name, const glm::vec4& v) const;
    void setMat3(const std::string& name, const glm::mat3& mat) const;
    void setMat4(const std::string& name, const glm::mat4& mat) const;
    void bindUniformBlock(const std::string& name, uint32_t bindingPoint) const;
    bool isValid() const { return m_Valid; }

private:
    uint32_t id = 0;
    bool m_Valid = false;
    bool m_IsCompute = false;
    mutable std::unordered_map<std::string, int32_t> m_UniformLocationCache;
    
    int32_t getUniformLocation(const std::string& name) const;
    uint32_t compileShader(uint32_t shaderType, const char* shaderSource, const std::string& shaderName);
    void checkCompileErrors(uint32_t shader, const std::string& type);
    void loadShader(const std::string& vertexShaderPath, const std::string& fragmentShaderPath, const std::vector<std::string>& defines = {});
    void compileShaderSource(const std::string& vertexShaderSrc, const std::string& fragmentShaderSrc);
    
    // Private constructor for compute
    Shader(const std::string& computeSource, ComputeTag, bool fromFile, const std::vector<std::string>& defines);
};
} // namespace HuntEngine