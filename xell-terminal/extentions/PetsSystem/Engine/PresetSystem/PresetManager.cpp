// PresetManager.cpp
#include "PresetManager.hpp"
#include "PresetParser.hpp"
#include <iostream>

namespace HuntEngine {

// ─────────────────────────────────────────────────────────────────────────────
//  Static member definitions
// ─────────────────────────────────────────────────────────────────────────────

std::unordered_map<std::string, IPresetHandler*>                       PresetManager::s_Handlers;
std::unordered_map<std::string, std::filesystem::file_time_type>       PresetManager::s_WatchedFiles;
std::unordered_map<std::string, PresetData>                            PresetManager::s_CachedData;
float                                                                   PresetManager::s_PollTimer = 0.0f;

// ─────────────────────────────────────────────────────────────────────────────
//  Registration
// ─────────────────────────────────────────────────────────────────────────────

void PresetManager::RegisterHandler(const std::string& presetType,
                                    IPresetHandler* handler) {
    if (!handler) {
        std::cerr << "[PresetManager] Attempted to register null handler for type \""
                  << presetType << "\"\n";
        return;
    }
    if (s_Handlers.count(presetType)) {
        std::cerr << "[PresetManager] Warning: overwriting existing handler for type \""
                  << presetType << "\"\n";
    }
    s_Handlers[presetType] = handler;
    std::cout << "[PresetManager] Registered handler for type \"" << presetType << "\"\n";
}

void PresetManager::UnregisterHandler(const std::string& presetType) {
    s_Handlers.erase(presetType);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Core two-phase commit
// ─────────────────────────────────────────────────────────────────────────────

bool PresetManager::ParseValidateApply(const std::string& filepath) {
    // ── 1. Parse ────────────────────────────────────────────────────────────
    auto dataOpt = PresetParser::LoadFromFile(filepath);
    if (!dataOpt) {
        std::cerr << "[PresetManager] Parse failed for: " << filepath << "\n";
        return false;
    }
    const PresetData& data = dataOpt.value();

    // ── 2. Route to handler ─────────────────────────────────────────────────
    std::string type = data.GetType();
    if (type == "unknown") {
        std::cerr << "[PresetManager] Preset \"" << filepath
                  << "\" is missing [preset] type = \"...\"\n";
        return false;
    }

    auto it = s_Handlers.find(type);
    if (it == s_Handlers.end()) {
        std::cerr << "[PresetManager] No handler registered for preset type \""
                  << type << "\" (file: " << filepath << ")\n";
        return false;
    }
    IPresetHandler* handler = it->second;

    // ── 3. Validate (Phase 1) ───────────────────────────────────────────────
    //  ValidatePreset must NOT modify any engine state.  If it returns false
    //  the current game state remains exactly as it was before this call.
    if (!handler->ValidatePreset(filepath, data)) {
        std::cerr << "[PresetManager] Validation rejected preset: " << filepath << "\n";
        return false;
    }

    // ── 4. Apply (Phase 2) ──────────────────────────────────────────────────
    //  Guaranteed atomic: if we reach here, the data is valid.
    handler->ApplyPreset(filepath, data);
    s_CachedData[filepath] = data;
    std::cout << "[PresetManager] Applied preset: " << filepath << "\n";
    return true;
}

bool PresetManager::ValidateData(const std::string& filepath, const PresetData& data, std::string* outError) {
    std::string type = data.GetType();
    if (type == "unknown") {
        if (outError) *outError = "Missing [preset] type";
        return false;
    }

    auto it = s_Handlers.find(type);
    if (it == s_Handlers.end() || !it->second) {
        if (outError) *outError = "No handler registered for preset type '" + type + "'";
        return false;
    }

    if (!it->second->ValidatePreset(filepath, data)) {
        if (outError) *outError = "Handler validation rejected preset values";
        return false;
    }
    return true;
}

bool PresetManager::ApplyInMemory(const std::string& filepath, const PresetData& data, std::string* outError) {
    if (!ValidateData(filepath, data, outError)) {
        return false;
    }

    std::string type = data.GetType();
    IPresetHandler* handler = s_Handlers[type];
    handler->ApplyPreset(filepath, data);
    s_CachedData[filepath] = data;
    return true;
}

std::optional<PresetData> PresetManager::GetCachedData(const std::string& filepath) {
    auto it = s_CachedData.find(filepath);
    if (it != s_CachedData.end()) {
        return it->second;
    }
    auto loaded = PresetParser::LoadFromFile(filepath);
    if (loaded) {
        s_CachedData[filepath] = *loaded;
    }
    return loaded;
}
// ─────────────────────────────────────────────────────────────────────────────
//  Helper to encusre File exists
// ─────────────────────────────────────────────────────────────────────────────

bool PresetManager::EnsureFileExists(const std::string& filepath, const std::string& presetType) {
    if (std::filesystem::exists(filepath)) return true;

    auto it = s_Handlers.find(presetType);
    if (it == s_Handlers.end() || !it->second) return false;

    std::string defaultContent = it->second->GetDefaultTemplate();
    if (defaultContent.empty()) return false;

    try {
        std::filesystem::path p(filepath);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }

        std::ofstream out(filepath);
        if (!out.is_open()) return false;

        out << defaultContent;
        out.close();

        std::cout << "[PresetManager] Created default preset file at: " << filepath << "\n";
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[PresetManager] Failed to create default preset: " << e.what() << "\n";
        return false;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Loading API
// ─────────────────────────────────────────────────────────────────────────────

bool PresetManager::LoadAndWatchPreset(const std::string& filepath) {
    if (!std::filesystem::exists(filepath)) {
        std::cout << "[PresetManager] Preset not found: " << filepath << ". Checking for default generator...\n";
        return false;
    }

    bool ok = ParseValidateApply(filepath);

    // Always update the watch timestamp so we do not spam the console on a
    // partial failure either.
    if (std::filesystem::exists(filepath)) {
        s_WatchedFiles[filepath] = std::filesystem::last_write_time(filepath);
    }

    return ok;
}

bool PresetManager::EnsureWatched(const std::string& filepath) {
    if (s_WatchedFiles.count(filepath)) {
        return true; // Already watching — nothing to do.
    }
    return LoadAndWatchPreset(filepath);
}

bool PresetManager::ForceReload(const std::string& filepath) {
    if (!std::filesystem::exists(filepath)) {
        std::cerr << "[PresetManager] ForceReload: file not found: " << filepath << "\n";
        return false;
    }
    std::cout << "[PresetManager] Force-reloading: " << filepath << "\n";
    bool ok = ParseValidateApply(filepath);
    s_WatchedFiles[filepath] = std::filesystem::last_write_time(filepath);
    return ok;
}

void PresetManager::StopWatching(const std::string& filepath) {
    s_WatchedFiles.erase(filepath);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Per-frame hot-reload polling
// ─────────────────────────────────────────────────────────────────────────────

void PresetManager::Update(float deltaTime) {
    s_PollTimer += deltaTime;
    if (s_PollTimer < POLL_INTERVAL) return;
    s_PollTimer = 0.0f;

    for (auto& [filepath, lastTime] : s_WatchedFiles) {
        if (!std::filesystem::exists(filepath)) continue;

        auto currentTime = std::filesystem::last_write_time(filepath);
        if (currentTime <= lastTime) continue;

        std::cout << "[PresetManager] Change detected: " << filepath << "\n";

        // Always advance the stored timestamp even on validation failure so
        // we do not re-fire every 0.5 s until the author corrects the typo.
        lastTime = currentTime;
        ParseValidateApply(filepath);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Introspection helpers
// ─────────────────────────────────────────────────────────────────────────────

bool PresetManager::IsWatching(const std::string& filepath) {
    return s_WatchedFiles.count(filepath) > 0;
}

size_t PresetManager::WatchedCount() {
    return s_WatchedFiles.size();
}

void PresetManager::ForEachWatched(const WatchCallback& cb) {
    for (const auto& [filepath, _] : s_WatchedFiles) {
        cb(filepath);
    }
}

} // namespace HuntEngine