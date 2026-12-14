#pragma once
// pets.json: every pet characteristic (per species) plus the shared emote / social rules.
//
// Code defaults (defaultPersonality, EmoteTuning{}, SocialTuning{}) are the fallback for anything
// missing. The file lives in the user's config dir; if it isn't there it is seeded from the
// installed default, or generated from the code defaults. PetConfigStore watches it and reloads
// on change, so edits (by hand or from Settings > Pet) apply live.

#include "pet_config_schema.hpp"
#include "pet_types.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace xell::pets
{
    struct PetConfig
    {
        std::array<PetPersonality, kSpeciesCount> species{};
        EmoteTuning emotes{};
        SocialTuning social{};

        static PetConfig defaults();
        const PetPersonality &of(PetSpecies s) const { return species[static_cast<std::size_t>(s)]; }
        PetPersonality &of(PetSpecies s) { return species[static_cast<std::size_t>(s)]; }
    };

    const char *speciesKey(PetSpecies s); // "cat", "fox", "owl"

    // --- field access by JSON key (values are clamped to the schema's range) ---
    bool getField(const PetPersonality &p, std::string_view key, double &out);
    bool setField(PetPersonality &p, std::string_view key, double v);
    bool getField(const EmoteTuning &t, std::string_view key, double &out);
    bool setField(EmoteTuning &t, std::string_view key, double v);
    bool getField(const SocialTuning &t, std::string_view key, double &out);
    bool setField(SocialTuning &t, std::string_view key, double v);

    // --- serialization ---
    std::string petConfigToJson(const PetConfig &c);

    struct PetConfigParse
    {
        bool ok = false;
        std::string error;                 // parse error (with line / column)
        std::vector<std::string> unknown;  // keys we don't know (typos?)
        std::vector<std::string> missing;  // keys not in the file (code defaults used)
    };
    // Overlays the file onto `out` (which should start as defaults). On a parse error `out` is untouched.
    PetConfigParse petConfigFromJson(const std::string &text, PetConfig &out);

    // --- locations ---
    std::filesystem::path petConfigPath();     // <user config>/pets.json
    std::filesystem::path petMemoryPath();     // <user config>/pets_memory.json (what pets learned)
    std::filesystem::path installedDefaultPetConfig(); // shipped pets.json, empty if none

    // Writes atomically (temp file + rename). false on failure (logged).
    bool writeTextFile(const std::filesystem::path &path, const std::string &text);
    bool readTextFile(const std::filesystem::path &path, std::string &out);

    class PetConfigStore
    {
    public:
        // Loads the file, seeding it first if missing. Logs what happened.
        void init(std::filesystem::path path = {});
        // Checks the file now and then; true when a changed file was loaded into config().
        bool poll(float dt);
        // Re-reads right away; true if loaded.
        bool reload();
        // Writes c to the file and adopts it.
        bool save(const PetConfig &c);

        const PetConfig &config() const { return config_; }
        const std::filesystem::path &path() const { return path_; }
        std::uint64_t generation() const { return generation_; } // bumps on every adopted change

    private:
        bool loadFile(bool initial);
        bool stampChanged();

        std::filesystem::path path_;
        PetConfig config_ = PetConfig::defaults();
        std::filesystem::file_time_type mtime_{};
        std::uintmax_t size_ = 0;
        bool haveStamp_ = false;
        float pollTimer_ = 0.0f;
        std::uint64_t generation_ = 0;
    };
} // namespace xell::pets
