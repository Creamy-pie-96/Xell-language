#pragma once

#include "PresetSystem/IPresetHandler.hpp"
#include "Environment/EnvironmentSystem.hpp"
#include <string>

namespace HuntEngine {

// ─────────────────────────────────────────────────────────────────────────────
//  SkyPresetHandler
//
//  Handles .hpreset files with [preset] type = "sky".
//  Parses [atmosphere], [celestials], [clouds], and [lightning] sections
//  with SkySettings defaults as fallback for omitted keys.
// ─────────────────────────────────────────────────────────────────────────────
class SkyPresetHandler : public IPresetHandler {
public:
    explicit SkyPresetHandler(EnvironmentSystem* env = nullptr)
        : m_Env(env) {}

    void SetEnvironmentSystem(EnvironmentSystem* env) { m_Env = env; }
    EnvironmentSystem* GetEnvironmentSystem() const { return m_Env; }

    bool ValidatePreset(const std::string& filepath,
                        const PresetData& data) const override;

    void ApplyPreset(const std::string& filepath,
                     const PresetData& data) override;

    std::string GetDefaultTemplate() const override;

private:
    static SkySettings ParseSettings(const PresetData& data);

    EnvironmentSystem* m_Env = nullptr;
};

} // namespace HuntEngine
