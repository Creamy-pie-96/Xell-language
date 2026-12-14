#include "pet_config.hpp"

#include "common/json.hpp"
#include "settings/settings_paths.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <type_traits>

namespace fs = std::filesystem;

namespace xell::pets
{
    namespace
    {
        enum class Kind
        {
            Float,
            Int,
            Bool
        };

        template <class T>
        constexpr Kind kindOf()
        {
            if constexpr (std::is_same_v<T, bool>)
                return Kind::Bool;
            else if constexpr (std::is_integral_v<T>)
                return Kind::Int;
            else
                return Kind::Float;
        }

        template <class T>
        double toDouble(const T &v)
        {
            if constexpr (std::is_same_v<T, bool>)
                return v ? 1.0 : 0.0;
            else
                return static_cast<double>(v);
        }

        template <class T>
        void fromDouble(T &m, double v)
        {
            if constexpr (std::is_same_v<T, bool>)
                m = v >= 0.5;
            else if constexpr (std::is_integral_v<T>)
                m = static_cast<T>(std::lround(v));
            else
                m = static_cast<T>(v);
        }

        constexpr PetSpecies kSpecies[] = {PetSpecies::Cat, PetSpecies::Fox, PetSpecies::Owl};
    } // namespace

    // ------------------------------------------------------------ field access
#define XELL_GET_CASE(m, g, l, lo, hi, ui) \
    if (key == #m)                          \
    {                                       \
        out = toDouble(obj.m);              \
        return true;                        \
    }
#define XELL_SET_CASE(m, g, l, lo, hi, ui)                                      \
    if (key == #m)                                                              \
    {                                                                           \
        fromDouble(obj.m, std::clamp(v, static_cast<double>(lo), static_cast<double>(hi))); \
        return true;                                                            \
    }
#define XELL_KIND_CASE(T, m)        \
    if (key == #m)                  \
        return kindOf<decltype(T::m)>();

    bool getField(const PetPersonality &obj, std::string_view key, double &out)
    {
        XELL_PET_PERSONALITY_FIELDS(XELL_GET_CASE)
        return false;
    }
    bool setField(PetPersonality &obj, std::string_view key, double v)
    {
        if (!std::isfinite(v))
            return false;
        XELL_PET_PERSONALITY_FIELDS(XELL_SET_CASE)
        return false;
    }
    bool getField(const EmoteTuning &obj, std::string_view key, double &out)
    {
        XELL_PET_EMOTE_FIELDS(XELL_GET_CASE)
        return false;
    }
    bool setField(EmoteTuning &obj, std::string_view key, double v)
    {
        if (!std::isfinite(v))
            return false;
        XELL_PET_EMOTE_FIELDS(XELL_SET_CASE)
        return false;
    }
    bool getField(const SocialTuning &obj, std::string_view key, double &out)
    {
        XELL_PET_SOCIAL_FIELDS(XELL_GET_CASE)
        return false;
    }
    bool setField(SocialTuning &obj, std::string_view key, double v)
    {
        if (!std::isfinite(v))
            return false;
        XELL_PET_SOCIAL_FIELDS(XELL_SET_CASE)
        return false;
    }

    namespace
    {
#define XELL_PERS_KIND(m, g, l, lo, hi, ui) XELL_KIND_CASE(PetPersonality, m)
#define XELL_EMOTE_KIND(m, g, l, lo, hi, ui) XELL_KIND_CASE(EmoteTuning, m)
#define XELL_SOCIAL_KIND(m, g, l, lo, hi, ui) XELL_KIND_CASE(SocialTuning, m)
        Kind kindIn(const PetPersonality *, std::string_view key)
        {
            XELL_PET_PERSONALITY_FIELDS(XELL_PERS_KIND)
            return Kind::Float;
        }
        Kind kindIn(const EmoteTuning *, std::string_view key)
        {
            XELL_PET_EMOTE_FIELDS(XELL_EMOTE_KIND)
            return Kind::Float;
        }
        Kind kindIn(const SocialTuning *, std::string_view key)
        {
            XELL_PET_SOCIAL_FIELDS(XELL_SOCIAL_KIND)
            return Kind::Float;
        }
#undef XELL_PERS_KIND
#undef XELL_EMOTE_KIND
#undef XELL_SOCIAL_KIND
    } // namespace
#undef XELL_GET_CASE
#undef XELL_SET_CASE
#undef XELL_KIND_CASE

    PetConfig PetConfig::defaults()
    {
        PetConfig c;
        for (PetSpecies s : kSpecies)
            c.of(s) = defaultPersonality(s);
        return c;
    }

    const char *speciesKey(PetSpecies s)
    {
        switch (s)
        {
        case PetSpecies::Cat: return "cat";
        case PetSpecies::Fox: return "fox";
        case PetSpecies::Owl: return "owl";
        }
        return "cat";
    }

    // ------------------------------------------------------------- writing
    namespace
    {
        std::string number(double v, Kind k)
        {
            if (k == Kind::Bool)
                return v >= 0.5 ? "true" : "false";
            char buf[48];
            if (k == Kind::Int)
                std::snprintf(buf, sizeof(buf), "%ld", std::lround(v));
            else
            {
                std::snprintf(buf, sizeof(buf), "%.6g", v);
                // keep it a JSON number even for things like 1e-05
                if (std::strchr(buf, 'e') || std::strchr(buf, 'E'))
                    std::snprintf(buf, sizeof(buf), "%.8f", v);
            }
            return buf;
        }

        // { "Group": { "key": value, ... }, ... } in table order
        template <class T, std::size_t N>
        void writeSection(std::ostringstream &o, const T &obj, const PetFieldInfo (&fields)[N], const std::string &pad)
        {
            std::vector<std::string> groups;
            for (const auto &f : fields)
                if (std::find(groups.begin(), groups.end(), f.group) == groups.end())
                    groups.emplace_back(f.group);
            o << "{\n";
            for (std::size_t gi = 0; gi < groups.size(); ++gi)
            {
                o << pad << "  \"" << groups[gi] << "\": {\n";
                std::vector<const PetFieldInfo *> in;
                for (const auto &f : fields)
                    if (groups[gi] == f.group)
                        in.push_back(&f);
                for (std::size_t i = 0; i < in.size(); ++i)
                {
                    double v = 0.0;
                    getField(obj, in[i]->key, v);
                    o << pad << "    \"" << in[i]->key << "\": " << number(v, kindIn(&obj, in[i]->key))
                      << (i + 1 < in.size() ? ",\n" : "\n");
                }
                o << pad << "  }" << (gi + 1 < groups.size() ? ",\n" : "\n");
            }
            o << pad << "}";
        }
    } // namespace

    std::string petConfigToJson(const PetConfig &c)
    {
        std::ostringstream o;
        o << "{\n";
        o << "  \"_about\": \"Xell pets. Every characteristic of each pet; saved edits apply live. "
             "Missing keys use built-in defaults; delete this file to regenerate it.\",\n";
        o << "  \"version\": 1,\n";
        o << "  \"species\": {\n";
        for (std::size_t i = 0; i < kSpeciesCount; ++i)
        {
            o << "    \"" << speciesKey(kSpecies[i]) << "\": ";
            writeSection(o, c.species[i], kPersonalityFields, "    ");
            o << (i + 1 < kSpeciesCount ? ",\n" : "\n");
        }
        o << "  },\n";
        o << "  \"emotes\": ";
        writeSection(o, c.emotes, kEmoteFields, "  ");
        o << ",\n  \"social\": ";
        writeSection(o, c.social, kSocialFields, "  ");
        o << "\n}\n";
        return o.str();
    }

    // ------------------------------------------------------------- reading
    namespace
    {
        // Groups are optional: values may sit in sub-objects or directly in the section.
        void flatten(const json::Value &v, std::map<std::string, const json::Value *> &out)
        {
            if (!v.isObject())
                return;
            for (const auto &[k, child] : v.asObject())
            {
                if (!k.empty() && k[0] == '_')
                    continue;
                if (child.isObject())
                    flatten(child, out);
                else
                    out[k] = &child;
            }
        }

        template <class T, std::size_t N>
        void readSection(const json::Value &section, T &obj, const PetFieldInfo (&fields)[N], const std::string &where,
                         PetConfigParse &r)
        {
            std::map<std::string, const json::Value *> vals;
            flatten(section, vals);
            for (const auto &[k, v] : vals)
            {
                double d = 0.0;
                if (v->isBool())
                    d = v->asBool() ? 1.0 : 0.0;
                else if (v->isNumber())
                    d = v->asFloat();
                else
                {
                    r.unknown.push_back(where + k + " (not a number)");
                    continue;
                }
                if (!setField(obj, k, d))
                    r.unknown.push_back(where + k);
            }
            for (const auto &f : fields)
                if (!vals.count(f.key))
                    r.missing.push_back(where + f.key);
        }
    } // namespace

    PetConfigParse petConfigFromJson(const std::string &text, PetConfig &out)
    {
        PetConfigParse r;
        json::Value root;
        try
        {
            root = json::parse(text);
        }
        catch (const std::exception &e)
        {
            r.error = e.what();
            return r;
        }
        if (!root.isObject())
        {
            r.error = "top level must be an object";
            return r;
        }

        PetConfig c = out;
        for (const auto &[k, v] : root.asObject())
            if (k != "species" && k != "emotes" && k != "social" && k != "version" && (k.empty() || k[0] != '_'))
                r.unknown.push_back(k);

        const json::Value &species = root["species"];
        for (PetSpecies s : kSpecies)
        {
            const std::string name = speciesKey(s);
            readSection(species[name], c.of(s), kPersonalityFields, name + ".", r);
        }
        if (species.isObject())
            for (const auto &[k, v] : species.asObject())
                if (k != "cat" && k != "fox" && k != "owl" && (k.empty() || k[0] != '_'))
                    r.unknown.push_back("species." + k);
        readSection(root["emotes"], c.emotes, kEmoteFields, "emotes.", r);
        readSection(root["social"], c.social, kSocialFields, "social.", r);

        out = c;
        r.ok = true;
        return r;
    }

    // ------------------------------------------------------------- files
    fs::path petConfigPath()
    {
        return fs::path(xterm::settings_paths::getUserConfigDir()) / "pets.json";
    }

    fs::path petMemoryPath()
    {
        return fs::path(xterm::settings_paths::getUserConfigDir()) / "pets_memory.json";
    }

    fs::path installedDefaultPetConfig()
    {
        std::vector<fs::path> candidates;
        if (const char *base = SDL_GetBasePath())
        {
            candidates.push_back(fs::path(base) / "assets/pets/pets.json");
            candidates.push_back(fs::path(base) / ".." / "share" / "xell-terminal" / "assets/pets/pets.json");
        }
#ifndef _WIN32
        if (const char *home = std::getenv("HOME"))
            candidates.push_back(fs::path(home) / ".local/share/xell-terminal/assets/pets/pets.json");
        candidates.push_back("/usr/local/share/xell-terminal/assets/pets/pets.json");
        candidates.push_back("/usr/share/xell-terminal/assets/pets/pets.json");
#endif
        candidates.push_back("assets/pets/pets.json");
        candidates.push_back("extentions/PetsSystem/config/pets.json");
        candidates.push_back("../extentions/PetsSystem/config/pets.json");
        for (const auto &p : candidates)
        {
            std::error_code ec;
            if (fs::is_regular_file(p, ec))
                return p;
        }
        return {};
    }

    bool readTextFile(const fs::path &path, std::string &out)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return false;
        std::ostringstream ss;
        ss << in.rdbuf();
        out = ss.str();
        return true;
    }

    bool writeTextFile(const fs::path &path, const std::string &text)
    {
        std::error_code ec;
        if (path.has_parent_path())
            fs::create_directories(path.parent_path(), ec);
        fs::path tmp = path;
        tmp += ".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out)
            {
                std::cerr << "[pets] cannot write " << tmp.string() << "\n";
                return false;
            }
            out << text;
            if (!out)
            {
                std::cerr << "[pets] write failed: " << tmp.string() << "\n";
                return false;
            }
        }
        fs::rename(tmp, path, ec);
        if (ec)
        {
            fs::remove(path, ec);
            fs::rename(tmp, path, ec);
        }
        if (ec)
        {
            std::cerr << "[pets] cannot replace " << path.string() << ": " << ec.message() << "\n";
            return false;
        }
        return true;
    }

    // ------------------------------------------------------------- store
    void PetConfigStore::init(fs::path path)
    {
        path_ = path.empty() ? petConfigPath() : std::move(path);
        std::error_code ec;
        if (!fs::exists(path_, ec))
        {
            const fs::path shipped = installedDefaultPetConfig();
            std::string text;
            if (!shipped.empty() && readTextFile(shipped, text))
            {
                std::cerr << "[pets] pets.json not found; copied the installed default from " << shipped.string()
                          << " to " << path_.string() << "\n";
            }
            else
            {
                text = petConfigToJson(PetConfig::defaults());
                std::cerr << "[pets] pets.json not found; wrote built-in defaults to " << path_.string() << "\n";
            }
            if (!writeTextFile(path_, text))
                std::cerr << "[pets] using built-in defaults (could not create " << path_.string() << ")\n";
        }
        loadFile(true);
    }

    bool PetConfigStore::stampChanged()
    {
        std::error_code ec;
        const auto t = fs::last_write_time(path_, ec);
        if (ec)
            return false; // file gone: keep what we have
        const auto sz = fs::file_size(path_, ec);
        if (ec)
            return false;
        if (haveStamp_ && t == mtime_ && sz == size_)
            return false;
        mtime_ = t;
        size_ = sz;
        haveStamp_ = true;
        return true;
    }

    bool PetConfigStore::loadFile(bool initial)
    {
        stampChanged(); // remember what we read, even if it's broken (no log spam)
        std::string text;
        if (!readTextFile(path_, text))
        {
            if (initial)
                std::cerr << "[pets] cannot read " << path_.string() << "; using built-in defaults\n";
            return false;
        }
        PetConfig c = PetConfig::defaults();
        const PetConfigParse r = petConfigFromJson(text, c);
        if (!r.ok)
        {
            std::cerr << "[pets] " << path_.string() << ": " << r.error
                      << (initial ? "; using built-in defaults\n" : "; keeping the previous settings\n");
            return false;
        }
        for (const auto &k : r.unknown)
            std::cerr << "[pets] pets.json: unknown setting '" << k << "' (ignored)\n";
        if (!r.missing.empty())
        {
            std::cerr << "[pets] pets.json: " << r.missing.size() << " setting(s) missing, using defaults (e.g. ";
            for (std::size_t i = 0; i < std::min<std::size_t>(4, r.missing.size()); ++i)
                std::cerr << (i ? ", " : "") << r.missing[i];
            std::cerr << "). Settings > Pet > Save fills them in.\n";
        }
        config_ = c;
        ++generation_;
        std::cerr << "[pets] " << (initial ? "loaded " : "reloaded ") << path_.string() << "\n";
        return true;
    }

    bool PetConfigStore::poll(float dt)
    {
        pollTimer_ -= dt;
        if (pollTimer_ > 0.0f)
            return false;
        pollTimer_ = 0.5f;
        if (!stampChanged())
            return false;
        return loadFile(false);
    }

    bool PetConfigStore::reload()
    {
        haveStamp_ = false;
        return loadFile(false);
    }

    bool PetConfigStore::save(const PetConfig &c)
    {
        if (!writeTextFile(path_, petConfigToJson(c)))
            return false;
        config_ = c;
        ++generation_;
        stampChanged(); // our own write: don't reparse it
        return true;
    }
} // namespace xell::pets
