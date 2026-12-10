// PresetParser.cpp
#include "PresetParser.hpp"

// inih is a single-file C library.  ini.c is not listed as a CMake source, so
// we embed it directly here.  The extern "C" guards in ini.h ensure correct
// C linkage regardless of the C++ translation unit.
extern "C" {
#include "ini.c"
}

#include <fstream>
#include <sstream>
#include <unordered_set>
#include <algorithm>
#include <cctype>
#include <iostream>

namespace HuntEngine {

namespace {

std::string TrimStr(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

PresetValueHint ParseTypeHint(const std::string& token) {
    std::string lower = token;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "bool")   return PresetValueHint::Bool;
    if (lower == "int")    return PresetValueHint::Int;
    if (lower == "float")  return PresetValueHint::Float;
    if (lower == "vec2")   return PresetValueHint::Vec2;
    if (lower == "vec3")   return PresetValueHint::Vec3;
    if (lower == "vec4")   return PresetValueHint::Vec4;
    if (lower == "color3") return PresetValueHint::Color3;
    if (lower == "color4" || lower == "color") return PresetValueHint::Color4;
    if (lower == "string") return PresetValueHint::String;
    return PresetValueHint::Auto;
}

void ParseCommentMetadata(const std::string& comment, PresetFieldMeta& meta) {
    // Parse @type:xxx, @range:min..max, @tooltip:...
    auto findTag = [&](const std::string& tag) -> std::string {
        size_t pos = comment.find(tag);
        if (pos == std::string::npos) return "";
        pos += tag.size();
        if (tag == "@tooltip:") {
            return TrimStr(comment.substr(pos));
        }
        size_t end = comment.find_first_of(" \t\r\n;", pos);
        return TrimStr(comment.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
    };

    std::string typeStr = findTag("@type:");
    if (!typeStr.empty()) {
        meta.Hint = ParseTypeHint(typeStr);
    }

    std::string rangeStr = findTag("@range:");
    if (!rangeStr.empty()) {
        size_t dots = rangeStr.find("..");
        if (dots != std::string::npos) {
            try {
                meta.MinVal = std::stof(rangeStr.substr(0, dots));
                meta.MaxVal = std::stof(rangeStr.substr(dots + 2));
                if (meta.MaxVal > meta.MinVal) {
                    meta.HasRange = true;
                }
            } catch (...) {
            }
        }
    }

    std::string tooltipStr = findTag("@tooltip:");
    if (!tooltipStr.empty()) {
        meta.Tooltip = tooltipStr;
    }
}

void ScanInlineMetadata(const std::string& filepath, PresetData& data) {
    std::ifstream in(filepath);
    if (!in.is_open()) return;

    std::string line;
    std::string currentSection;
    while (std::getline(in, line)) {
        std::string trimmed = TrimStr(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') continue;

        if (trimmed.front() == '[' && trimmed.back() == ']') {
            currentSection = TrimStr(trimmed.substr(1, trimmed.size() - 2));
            continue;
        }

        size_t eqPos = line.find('=');
        size_t commentPos = line.find(';');
        if (eqPos == std::string::npos || commentPos == std::string::npos || commentPos < eqPos) {
            continue;
        }

        std::string key = TrimStr(line.substr(0, eqPos));
        std::string comment = line.substr(commentPos + 1);
        if (comment.find('@') == std::string::npos) continue;

        PresetFieldMeta meta = data.GetFieldMeta(currentSection, key);
        ParseCommentMetadata(comment, meta);
        data.SetFieldMeta(currentSection, key, meta);
    }
}

} // namespace

// inih C-callback
static int ValueHandler(void* user, const char* section, const char* name, const char* value) {
    PresetData* data = static_cast<PresetData*>(user);
    data->SetValue(section, name, value);
    return 1;
}

std::optional<PresetData> PresetParser::LoadFromFile(const std::string& filepath) {
    PresetData data;
    
    // inih returns 0 on success, line number on parse error, -1 on file open error
    int result = ini_parse(filepath.c_str(), ValueHandler, &data);
    
    if (result < 0) {
        std::cerr << "[PresetParser] Failed to open preset file: " << filepath << "\n";
        return std::nullopt;
    }
    if (result > 0) {
        std::cerr << "[PresetParser] Parse error in " << filepath << " on line " << result << "\n";
        return std::nullopt;
    }

    ScanInlineMetadata(filepath, data);
    return data;
}

bool PresetParser::SaveToFile(const std::string& filepath, const PresetData& data) {
    std::vector<std::string> lines;
    {
        std::ifstream in(filepath);
        if (in.is_open()) {
            std::string line;
            while (std::getline(in, line)) {
                lines.push_back(line);
            }
        }
    }

    std::unordered_map<std::string, std::unordered_set<std::string>> writtenKeys;
    std::vector<std::string> outLines;
    outLines.reserve(lines.size() + 16);

    std::string currentSection;
    auto flushMissingKeysForSection = [&](const std::string& sec) {
        if (sec.empty() || !data.HasSection(sec)) return;
        const auto& keyOrder = data.GetKeyOrder(sec);
        const auto& written = writtenKeys[sec];
        for (const auto& k : keyOrder) {
            if (written.count(k) == 0) {
                outLines.push_back(k + " = " + data.GetRawValue(sec, k));
                writtenKeys[sec].insert(k);
            }
        }
    };

    for (const auto& line : lines) {
        std::string trimmed = TrimStr(line);
        if (!trimmed.empty() && trimmed.front() == '[' && trimmed.back() == ']') {
            flushMissingKeysForSection(currentSection);
            currentSection = TrimStr(trimmed.substr(1, trimmed.size() - 2));
            outLines.push_back(line);
            continue;
        }

        // Preserve comment-only or blank lines
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') {
            outLines.push_back(line);
            continue;
        }

        size_t eqPos = line.find('=');
        if (eqPos != std::string::npos && !currentSection.empty()) {
            std::string key = TrimStr(line.substr(0, eqPos));
            if (data.HasKey(currentSection, key)) {
                writtenKeys[currentSection].insert(key);

                // Preserve prefix up to '=' and any space right after '='
                size_t valStart = eqPos + 1;
                while (valStart < line.size() && (line[valStart] == ' ' || line[valStart] == '\t')) {
                    ++valStart;
                }
                std::string prefix = line.substr(0, valStart);

                // Preserve any trailing inline comment (e.g. " ; @type:color")
                std::string suffix;
                size_t commentPos = line.find(';', valStart);
                if (commentPos != std::string::npos) {
                    size_t wsBeforeComment = commentPos;
                    while (wsBeforeComment > valStart && (line[wsBeforeComment - 1] == ' ' || line[wsBeforeComment - 1] == '\t')) {
                        --wsBeforeComment;
                    }
                    suffix = line.substr(wsBeforeComment);
                }

                outLines.push_back(prefix + data.GetRawValue(currentSection, key) + suffix);
                continue;
            }
        }

        outLines.push_back(line);
    }

    flushMissingKeysForSection(currentSection);

    // Append any brand-new sections not present in the original file
    for (const auto& sec : data.GetSectionOrder()) {
        if (writtenKeys.find(sec) != writtenKeys.end()) continue;
        if (!outLines.empty() && !outLines.back().empty()) {
            outLines.push_back("");
        }
        outLines.push_back("[" + sec + "]");
        for (const auto& k : data.GetKeyOrder(sec)) {
            outLines.push_back(k + " = " + data.GetRawValue(sec, k));
        }
    }

    std::ofstream out(filepath, std::ios::trunc);
    if (!out.is_open()) {
        std::cerr << "[PresetParser] Failed to open file for writing: " << filepath << "\n";
        return false;
    }

    for (size_t i = 0; i < outLines.size(); ++i) {
        out << outLines[i];
        if (i + 1 < outLines.size()) out << "\n";
    }
    out << "\n";
    return true;
}

} // namespace HuntEngine