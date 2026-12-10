#pragma once
#include "PresetData.hpp"
#include <string>

namespace HuntEngine {

// ─────────────────────────────────────────────────────────────────────────────
//  IPresetHandler
//
//  Subsystems (WaterPresetHandler, WeatherPresetHandler, …) implement this
//  interface and register themselves with the PresetManager.
//
//  Two-phase commit protocol:
//    1. ValidatePreset() — check bounds, required keys, type constraints.
//                          Return false to atomically reject the reload.
//    2. ApplyPreset()    — guaranteed to be called only if Validate returned
//                          true.  Push validated values to ECS / GPU.
//
//  The filepath is provided separately so that handlers (e.g. Water) that
//  maintain a file→entity map can look up their target entities without
//  coupling the interface to a string that is conceptually manager-level data.
// ─────────────────────────────────────────────────────────────────────────────
class IPresetHandler {
public:
    virtual ~IPresetHandler() = default;

    // Phase 1 — pure schema / semantic validation.
    // `filepath` is the absolute or relative path to the .hpreset file; it can
    // be used for diagnostics or entity-map look-up, but must NOT modify state.
    virtual bool ValidatePreset(const std::string& filepath,
                                const PresetData& data) const = 0;

    // Phase 2 — atomic commit.
    // Called only when ValidatePreset returned true for the same (filepath, data).
    virtual void ApplyPreset(const std::string& filepath,
                             const PresetData& data) = 0;

    virtual std::string GetDefaultTemplate() const {return "";}
};

} // namespace HuntEngine