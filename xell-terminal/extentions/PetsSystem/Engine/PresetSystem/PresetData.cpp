// PresetData.cpp
#include "PresetData.hpp"
#include <sstream>
#include <stdexcept>
#include <algorithm>
#include <cctype>
#include <vector>
#include <iostream>

// ─────────────────────────────────────────────────────────────────────────────
//  File-local helpers — anonymous namespace so they are visible before
//  the HuntEngine member functions that call them.
// ─────────────────────────────────────────────────────────────────────────────
namespace {

std::string TrimWhitespace(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

// Parses a bracket-optional, comma-or-space-separated list of floats.
// Handles: "0.1, 0.2", "[0.1, 0.2]", "0.1 0.2 0.3", "[1, 0, 0, 1]"
std::vector<float> ParseFloatList(const std::string& raw) {
    std::string s = TrimWhitespace(raw);

    // Strip optional surrounding brackets
    if (!s.empty() && (s.front() == '[' || s.front() == '(')) s.erase(s.begin());
    if (!s.empty() && (s.back()  == ']' || s.back()  == ')')) s.pop_back();

    // Replace commas with spaces so we can use a stringstream uniformly
    std::replace(s.begin(), s.end(), ',', ' ');

    std::vector<float> result;
    std::istringstream iss(s);
    float f;
    while (iss >> f) {
        result.push_back(f);
    }
    return result;
}

} // namespace (anonymous)

namespace HuntEngine {

// ─────────────────────────────────────────────────────────────────────────────
//  Mutator (called by the parser)
// ─────────────────────────────────────────────────────────────────────────────

void PresetData::SetValue(const std::string& section,
                          const std::string& key,
                          const std::string& value) {
    if (m_Data.find(section) == m_Data.end()) {
        m_SectionOrder.push_back(section);
    }
    auto& keys = m_KeyOrder[section];
    if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
        keys.push_back(key);
    }
    m_Data[section][key] = value;
}

void PresetData::SetFieldMeta(const std::string& section,
                              const std::string& key,
                              const PresetFieldMeta& meta) {
    m_Meta[section][key] = meta;
}

const std::vector<std::string>& PresetData::GetKeyOrder(const std::string& section) const {
    static const std::vector<std::string> empty;
    auto it = m_KeyOrder.find(section);
    return (it != m_KeyOrder.end()) ? it->second : empty;
}

std::string PresetData::GetRawValue(const std::string& section, const std::string& key) const {
    return GetString(section, key, "");
}

PresetFieldMeta PresetData::GetFieldMeta(const std::string& section, const std::string& key) const {
    auto secIt = m_Meta.find(section);
    if (secIt == m_Meta.end()) return PresetFieldMeta{};
    auto keyIt = secIt->second.find(key);
    if (keyIt == secIt->second.end()) return PresetFieldMeta{};
    return keyIt->second;
}

PresetValueHint PresetData::InferHintFromValue(const std::string& rawValue) {
    std::string s = TrimWhitespace(rawValue);
    if (s.empty()) return PresetValueHint::String;

    std::string lower = s;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "true" || lower == "false" || lower == "yes" || lower == "no") {
        return PresetValueHint::Bool;
    }

    // Check comma/bracket-separated float vectors (e.g. "0.1, 0.2, 0.3" or "[1, 0, 0, 1]")
    bool hasCommaOrBracket = (s.find(',') != std::string::npos ||
                              s.front() == '[' || s.front() == '(');
    if (hasCommaOrBracket) {
        std::string inner = s;
        if (!inner.empty() && (inner.front() == '[' || inner.front() == '(')) inner.erase(inner.begin());
        if (!inner.empty() && (inner.back() == ']' || inner.back() == ')')) inner.pop_back();
        std::replace(inner.begin(), inner.end(), ',', ' ');
        std::istringstream iss(inner);
        std::vector<float> vals;
        std::string tok;
        bool allFloats = true;
        while (iss >> tok) {
            char* endPtr = nullptr;
            float v = std::strtof(tok.c_str(), &endPtr);
            if (endPtr == tok.c_str() || *endPtr != '\0') {
                allFloats = false;
                break;
            }
            vals.push_back(v);
        }
        if (allFloats) {
            if (vals.size() == 2) return PresetValueHint::Vec2;
            if (vals.size() == 3) return PresetValueHint::Vec3;
            if (vals.size() == 4) return PresetValueHint::Vec4;
        }
    }

    // Single integer check (no decimal point or exponent)
    {
        size_t idx = 0;
        if (s[0] == '+' || s[0] == '-') idx = 1;
        if (idx < s.size() && std::all_of(s.begin() + idx, s.end(), [](unsigned char c) { return std::isdigit(c); })) {
            return PresetValueHint::Int;
        }
    }

    // Single float check
    {
        char* endPtr = nullptr;
        (void)std::strtof(s.c_str(), &endPtr);
        if (endPtr != s.c_str() && *endPtr == '\0') {
            return PresetValueHint::Float;
        }
    }

    return PresetValueHint::String;
}


// ─────────────────────────────────────────────────────────────────────────────
//  Query helpers
// ─────────────────────────────────────────────────────────────────────────────

bool PresetData::HasSection(const std::string& section) const {
    return m_Data.count(section) > 0;
}

bool PresetData::HasKey(const std::string& section, const std::string& key) const {
    auto secIt = m_Data.find(section);
    if (secIt == m_Data.end()) return false;
    return secIt->second.count(key) > 0;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Typed getters
// ─────────────────────────────────────────────────────────────────────────────

std::string PresetData::GetString(const std::string& section,
                                  const std::string& key,
                                  const std::string& defaultVal) const {
    auto secIt = m_Data.find(section);
    if (secIt == m_Data.end()) return defaultVal;
    auto keyIt = secIt->second.find(key);
    if (keyIt == secIt->second.end()) return defaultVal;
    return TrimWhitespace(keyIt->second);
}

int PresetData::GetInt(const std::string& section,
                       const std::string& key,
                       int defaultVal) const {
    std::string raw = GetString(section, key);
    if (raw.empty()) return defaultVal;
    try {
        return std::stoi(raw);
    } catch (const std::exception& e) {
        std::cerr << "[PresetData] Failed to parse int for [" << section << "]." << key
                  << " = \"" << raw << "\": " << e.what() << "\n";
        return defaultVal;
    }
}

bool PresetData::GetBool(const std::string& section,
                         const std::string& key,
                         bool defaultVal) const {
    std::string raw = GetString(section, key);
    if (raw.empty()) return defaultVal;
    // Accept: true/false, 1/0, yes/no (case-insensitive)
    std::string lower = raw;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "true"  || lower == "1" || lower == "yes") return true;
    if (lower == "false" || lower == "0" || lower == "no")  return false;
    std::cerr << "[PresetData] Unrecognised bool value for [" << section << "]." << key
              << " = \"" << raw << "\". Returning default.\n";
    return defaultVal;
}

float PresetData::GetFloat(const std::string& section,
                           const std::string& key,
                           float defaultVal) const {
    std::string raw = GetString(section, key);
    if (raw.empty()) return defaultVal;
    try {
        return std::stof(raw);
    } catch (const std::exception& e) {
        std::cerr << "[PresetData] Failed to parse float for [" << section << "]." << key
                  << " = \"" << raw << "\": " << e.what() << "\n";
        return defaultVal;
    }
}

glm::vec2 PresetData::GetVec2(const std::string& section,
                               const std::string& key,
                               const glm::vec2& defaultVal) const {
    std::string raw = GetString(section, key);
    if (raw.empty()) return defaultVal;
    auto v = ParseFloatList(raw);
    if (v.size() < 2) {
        std::cerr << "[PresetData] vec2 needs 2 components for [" << section << "]." << key
                  << " = \"" << raw << "\"\n";
        return defaultVal;
    }
    return glm::vec2(v[0], v[1]);
}

glm::vec3 PresetData::GetVec3(const std::string& section,
                               const std::string& key,
                               const glm::vec3& defaultVal) const {
    std::string raw = GetString(section, key);
    if (raw.empty()) return defaultVal;
    auto v = ParseFloatList(raw);
    if (v.size() < 3) {
        std::cerr << "[PresetData] vec3 needs 3 components for [" << section << "]." << key
                  << " = \"" << raw << "\"\n";
        return defaultVal;
    }
    return glm::vec3(v[0], v[1], v[2]);
}

glm::vec4 PresetData::GetVec4(const std::string& section,
                               const std::string& key,
                               const glm::vec4& defaultVal) const {
    std::string raw = GetString(section, key);
    if (raw.empty()) return defaultVal;
    auto v = ParseFloatList(raw);
    if (v.size() < 4) {
        std::cerr << "[PresetData] vec4 needs 4 components for [" << section << "]." << key
                  << " = \"" << raw << "\"\n";
        return defaultVal;
    }
    return glm::vec4(v[0], v[1], v[2], v[3]);
}

} // namespace HuntEngine
