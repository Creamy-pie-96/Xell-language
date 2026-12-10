// PresetManager.hpp
#pragma once
#include "PresetData.hpp"
#include "IPresetHandler.hpp"
#include <string>
#include <unordered_map>
#include <filesystem>
#include <functional>
#include <fstream>

namespace HuntEngine {

// ─────────────────────────────────────────────────────────────────────────────
//  PresetManager
//
//  Central registry for the preset hot-reload system.
//
//  Usage pattern (engine startup):
//    PresetManager::RegisterHandler("water",   &g_WaterPresetHandler);
//    PresetManager::RegisterHandler("weather", &g_WeatherPresetHandler);
//
//  Usage pattern (level / scene setup):
//    PresetManager::LoadAndWatchPreset("Assets/Presets/Ocean.hpreset");
//
//  Usage pattern (main loop):
//    PresetManager::Update(dt);  // polls for file changes once per interval
// ─────────────────────────────────────────────────────────────────────────────
class PresetManager {
public:
    // ── Registration ─────────────────────────────────────────────────────────

    // Register a subsystem handler for a preset type string.
    // `presetType` must match the [preset] type = "..." field in the .hpreset.
    // Handlers are non-owning raw pointers; they must outlive the manager.
    static void RegisterHandler(const std::string& presetType,
                                IPresetHandler* handler);

    // Remove a previously registered handler.  Safe to call even if not found.
    static void UnregisterHandler(const std::string& presetType);

    // ── Loading ───────────────────────────────────────────────────────────────

    // Parse, validate, apply, and begin watching the given .hpreset file.
    // Returns true on success.  On failure the current game state is untouched.
    static bool LoadAndWatchPreset(const std::string& filepath);

    // Like LoadAndWatchPreset, but silently succeeds if the file is already
    // watched (idempotent; useful when called from AssignPresetToEntity).
    static bool EnsureWatched(const std::string& filepath);
    // Auto-generates the file from the registered handler's default template if missing.
    static bool EnsureFileExists(const std::string& filepath, const std::string& presetType);

    // Force-reload a preset without waiting for the file-change poll.
    // Useful for "Reload All Presets" editor buttons.
    static bool ForceReload(const std::string& filepath);

    // Validate and apply in-memory PresetData directly (for live editor tweaking).
    static bool ValidateData(const std::string& filepath, const PresetData& data, std::string* outError = nullptr);
    static bool ApplyInMemory(const std::string& filepath, const PresetData& data, std::string* outError = nullptr);
    static std::optional<PresetData> GetCachedData(const std::string& filepath);

    // Stop watching a file and remove it from the registry.
    static void StopWatching(const std::string& filepath);

    // ── Runtime ───────────────────────────────────────────────────────────────

    // Call this once per frame (or at a cadence of your choosing) to poll for
    // modified .hpreset files.
    static void Update(float deltaTime);

    // ── Introspection (editor / debug) ────────────────────────────────────────

    // Returns true if `filepath` is currently in the watch list.
    static bool IsWatching(const std::string& filepath);

    // Returns the number of files currently being watched.
    static size_t WatchedCount();

    // Iterate over all watched files.
    using WatchCallback = std::function<void(const std::string& filepath)>;
    static void ForEachWatched(const WatchCallback& cb);


private:
    // ── Internal helpers ──────────────────────────────────────────────────────

    // Core two-phase commit, shared by LoadAndWatchPreset and Update.
    // Returns true on success.
    static bool ParseValidateApply(const std::string& filepath);

    // ── State ─────────────────────────────────────────────────────────────────

    // type-string → handler pointer
    static std::unordered_map<std::string, IPresetHandler*> s_Handlers;

    // filepath → last-known modification time
    static std::unordered_map<std::string, std::filesystem::file_time_type> s_WatchedFiles;

    // filepath → last parsed/applied PresetData
    static std::unordered_map<std::string, PresetData> s_CachedData;

    // Countdown timer for the next disk poll
    static float s_PollTimer;

    // How often (in seconds) to check watched files for changes.
    // Checking twice per second is imperceptible to the user and cheap.
    static constexpr float POLL_INTERVAL = 0.5f;
};

} // namespace HuntEngine