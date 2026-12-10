// PresetParser.hpp
#pragma once
#include "PresetData.hpp"
#include <string>
#include <optional>

namespace HuntEngine {

class PresetParser {
public:
    // Returns nullopt if the file cannot be read or parsing fails
    static std::optional<PresetData> LoadFromFile(const std::string& filepath);

    // Saves PresetData back to filepath, preserving comments and formatting where possible
    static bool SaveToFile(const std::string& filepath, const PresetData& data);
};

} // namespace HuntEngine