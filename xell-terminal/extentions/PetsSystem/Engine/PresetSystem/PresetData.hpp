// PresetData.hpp
#pragma once
#include <string>
#include <unordered_map>
#include <vector>
#include <optional>
#include <glm/glm.hpp>

namespace HuntEngine {

enum class PresetValueHint {
    Auto = 0,
    Bool,
    Int,
    Float,
    Vec2,
    Vec3,
    Vec4,
    Color3,
    Color4,
    String
};

struct PresetFieldMeta {
    PresetValueHint Hint = PresetValueHint::Auto;
    bool HasRange = false;
    float MinVal = 0.0f;
    float MaxVal = 1.0f;
    std::string Tooltip;
};

class PresetData {
public:
    PresetData() = default;

    // Type identifier from the [preset] block
    std::string GetType() const { return GetString("preset", "type", "unknown"); }
    int GetVersion() const { return GetInt("preset", "version", 1); }

    // Typed Getters
    std::string GetString(const std::string& section, const std::string& key, const std::string& defaultVal = "") const;
    int GetInt(const std::string& section, const std::string& key, int defaultVal = 0) const;
    bool GetBool(const std::string& section, const std::string& key, bool defaultVal = false) const;
    float GetFloat(const std::string& section, const std::string& key, float defaultVal = 0.0f) const;
    
    // Parses formats like "0.02, 0.08, 0.12" or "[0.02, 0.08, 0.12]"
    glm::vec2 GetVec2(const std::string& section, const std::string& key, const glm::vec2& defaultVal = glm::vec2(0.0f)) const;
    glm::vec3 GetVec3(const std::string& section, const std::string& key, const glm::vec3& defaultVal = glm::vec3(0.0f)) const;
    glm::vec4 GetVec4(const std::string& section, const std::string& key, const glm::vec4& defaultVal = glm::vec4(0.0f)) const;


    // Validation helpers
    bool HasSection(const std::string& section) const;
    bool HasKey(const std::string& section, const std::string& key) const;

    // Mutators
    void SetValue(const std::string& section, const std::string& key, const std::string& value);
    void SetFieldMeta(const std::string& section, const std::string& key, const PresetFieldMeta& meta);

    // Introspection for dynamic editors & serializers
    const std::vector<std::string>& GetSectionOrder() const { return m_SectionOrder; }
    const std::vector<std::string>& GetKeyOrder(const std::string& section) const;
    std::string GetRawValue(const std::string& section, const std::string& key) const;
    PresetFieldMeta GetFieldMeta(const std::string& section, const std::string& key) const;

    static PresetValueHint InferHintFromValue(const std::string& rawValue);

private:
    // Structure: Sections["appearance"]["transparency"] = "0.84"
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> m_Data;
    std::unordered_map<std::string, std::unordered_map<std::string, PresetFieldMeta>> m_Meta;
    std::vector<std::string> m_SectionOrder;
    std::unordered_map<std::string, std::vector<std::string>> m_KeyOrder;
};

} // namespace HuntEngine