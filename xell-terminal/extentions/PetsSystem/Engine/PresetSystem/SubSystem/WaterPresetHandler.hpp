// WaterPresetHandler.hpp
#pragma once
#include "PresetSystem/IPresetHandler.hpp"
#include "PresetSystem/PresetManager.hpp"
#include "Object/Scene.hpp"
#include <string>
#include <unordered_map>
#include <vector>
#include <entt/entt.hpp>
namespace HuntEngine {

// ─────────────────────────────────────────────────────────────────────────────
//  WaterPresetHandler
//
//  Handles .hpreset files with [preset] type = "water".
//
//  Supports every water component field that is currently integrated into the
//  engine.  See WaterComponents.hpp for the authoritative field list and the
//  table at the bottom of that file for integration status.
//
//  Preset sections:
//    [appearance], [foam], [normals], [caustics], [waves],
//    [fft] (wind_speed, amp_multiplier, global_amplitude, choppiness),
//    [scalability], [scalability.override].
//
//  Workflow:
//    1. Register with the manager:
//         PresetManager::RegisterHandler("water", &g_WaterHandler);
//
//    2. Assign a preset file to an entity (can be called before the file
//       exists on disk — it will start watching once found):
//         g_WaterHandler.AssignPresetToEntity("Assets/Presets/Ocean.hpreset",
//                                             oceanEntity);
//
//    3. Call PresetManager::Update(dt) every frame; WaterPresetHandler
//       receives hot-reload events automatically via ApplyPreset.
// ─────────────────────────────────────────────────────────────────────────────
class WaterPresetHandler : public IPresetHandler {
public:
    explicit WaterPresetHandler(Scene* activeScene) : m_Scene(activeScene) {}

    // ── Entity mapping ────────────────────────────────────────────────────────

    // Map a .hpreset filepath to one or more ECS entities that use it.
    // Automatically triggers an EnsureWatched so the file enters the hot-reload
    // pipeline.  Multiple entities may share the same preset file.
    void AssignPresetToEntity(const std::string& presetPath,
                              entt::entity entity);

    // Remove a specific entity from the map (e.g. when the water body is
    // destroyed).  Stops watching the file if the map becomes empty.
    void UnassignEntity(const std::string& presetPath,
                        entt::entity entity);

    // ── IPresetHandler ────────────────────────────────────────────────────────

    // Validates every field that will be written.  Returns false and prints a
    // descriptive error if any value is out of bounds or logically inconsistent.
    bool ValidatePreset(const std::string& filepath,
                        const PresetData& data) const override;

    // Applies all valid fields to every ECS entity bound to `filepath`.
    // Marks the WaterBodyGPUData dirty so WaterSystem::Update picks it up.
    void ApplyPreset(const std::string& filepath,
                     const PresetData& data) override;

    // ── Scene hot-swap ────────────────────────────────────────────────────────

    // Update the active scene pointer (e.g. after a level transition).
    void SetScene(Scene* scene) { m_Scene = scene; }
    std::string GetDefaultTemplate() const override;

private:
    // ── Helpers ───────────────────────────────────────────────────────────────

    // Clamp a value and log a warning if it was out of range.
    static float ValidatedFloat(const std::string& ctx,
                                float value,
                                float lo, float hi);

    // ── State ─────────────────────────────────────────────────────────────────

    Scene* m_Scene = nullptr;

    // Maps each preset filepath to the ECS entities that use it.
    // One file can drive multiple bodies (e.g. ocean + lake sharing a colour
    // palette file), and one body can switch preset files at runtime.
    std::unordered_map<std::string, std::vector<entt::entity>> m_PresetMap;
};

} // namespace HuntEngine