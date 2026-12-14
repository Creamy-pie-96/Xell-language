#pragma once

// =============================================================================
// spec_provider.hpp — Data-driven completion for known commands
// =============================================================================
// Each command is described by a JSON file (assets/completions/<cmd>.json);
// adding a command needs no code. Format (all keys optional):
//
//   {
//     "command": "git",                 // or "commands": ["git", "hub"]
//     "options": ["--version", "-C"],
//     "option_args": { "-C": "dirs" },  // what follows an option
//     "args": "files",                  // positional arguments (see below)
//     "subcommands": {
//       "checkout": { "options": ["-b"], "option_args": {"-b": "none"},
//                     "args": "branches+files" },
//       "stash": { "subcommands": { "pop": {}, "list": {} } }
//     },
//     "generators": {                   // named dynamic value lists
//       "branches": { "run": ["git", "branch", "--format=%(refname:short)"],
//                     "cache_seconds": 5 },
//       "units": { "run": ["systemctl", "list-unit-files", "--no-legend"],
//                  "field": 0 }      // keep one column (split on whitespace,
//                                    // or on "separator": "==")
//     }
//   }
//
// An "args" value is "files", "dirs", "commands", "none", a generator name,
// several of these joined with "+", or an array of literal words.
//
// Spec folders, first match wins (so a user file overrides a shipped one):
//   $XELL_COMPLETIONS_DIR, <config>/xell/completions,
//   <exe>/../share/xell/completions, ~/.local/share/xell/completions,
//   <exe>/../assets/completions (development build)
// =============================================================================

#include "command_provider.hpp"
#include "path_provider.hpp"
#include "process_capture.hpp"
#include "../../common/json.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

namespace xell
{
namespace completion
{

    struct SpecNode
    {
        std::vector<std::string> options;
        std::map<std::string, std::string> optionArgs;
        std::string args;                      // "files+branches"...
        std::vector<std::string> literalArgs;  // "args": [...]
        std::map<std::string, std::unique_ptr<SpecNode>> subcommands;
    };

    struct SpecGenerator
    {
        std::vector<std::string> run;
        int cacheSeconds = 3;
        int field = -1;        // >= 0: keep only this column of each line
        std::string separator; // column separator; empty = whitespace
    };

    struct CommandSpec
    {
        SpecNode root;
        std::map<std::string, SpecGenerator> generators;
    };

    class SpecProvider : public ICompletionProvider
    {
    public:
        explicit SpecProvider(CommandProvider &commands) : commands_(commands) {}

        /// Folders to read specs from, in priority order.
        static std::vector<std::filesystem::path> defaultSearchDirs()
        {
            namespace fs = std::filesystem;
            std::vector<fs::path> dirs;
            if (const char *d = std::getenv("XELL_COMPLETIONS_DIR"); d && *d)
                dirs.emplace_back(d);
#ifdef _WIN32
            if (const char *a = std::getenv("APPDATA"); a && *a)
                dirs.push_back(fs::path(a) / "xell" / "completions");
#else
            if (const char *x = std::getenv("XDG_CONFIG_HOME"); x && *x)
                dirs.push_back(fs::path(x) / "xell" / "completions");
            else if (std::string h = platform::homeDir(); !h.empty())
                dirs.push_back(fs::path(h) / ".config" / "xell" / "completions");
#endif
            fs::path exe = exeDir();
            if (!exe.empty())
                dirs.push_back(exe.parent_path() / "share" / "xell" / "completions");
            if (std::string h = platform::homeDir(); !h.empty())
                dirs.push_back(fs::path(h) / ".local" / "share" / "xell" / "completions");
            if (!exe.empty())
            {
                dirs.push_back(exe.parent_path() / "assets" / "completions");
                dirs.push_back(exe / "assets" / "completions");
            }
            return dirs;
        }

        void setSearchDirs(std::vector<std::filesystem::path> dirs)
        {
            dirs_ = std::move(dirs);
            loaded_ = false;
        }

        /// (Re)read all spec files.
        void reload()
        {
            namespace fs = std::filesystem;
            specs_.clear();
            if (dirs_.empty())
                dirs_ = defaultSearchDirs();
            for (const auto &dir : dirs_)
            {
                std::error_code ec;
                for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
                {
                    if (it->path().extension() != ".json")
                        continue;
                    loadFile(it->path());
                }
            }
            loaded_ = true;
        }

        bool hasSpec(const std::string &command)
        {
            ensureLoaded();
            return specs_.count(command) > 0;
        }

        void complete(const CompletionContext &ctx, std::vector<Candidate> &out) override
        {
            ensureLoaded();
            if (ctx.words.empty())
                return;
            auto it = specs_.find(commandName(ctx.words[0]));
            if (it == specs_.end())
                return;
            const CommandSpec &spec = *it->second;

            // Walk the words typed so far down the subcommand tree.
            const SpecNode *node = &spec.root;
            int positional = 0;
            std::string pendingOptionArg;
            for (size_t i = 1; i < ctx.words.size(); ++i)
            {
                const std::string &w = ctx.words[i];
                if (!pendingOptionArg.empty())
                {
                    pendingOptionArg.clear(); // this word was the option's value
                    continue;
                }
                if (!w.empty() && w[0] == '-')
                {
                    if (auto oa = node->optionArgs.find(w); oa != node->optionArgs.end())
                        pendingOptionArg = oa->second;
                    continue;
                }
                if (positional == 0)
                {
                    if (auto sc = node->subcommands.find(w); sc != node->subcommands.end())
                    {
                        node = sc->second.get();
                        continue;
                    }
                }
                ++positional;
            }

            if (!pendingOptionArg.empty())
            {
                completeArgs(pendingOptionArg, {}, spec, ctx, out);
                return;
            }
            if (!ctx.current.empty() && ctx.current[0] == '-')
            {
                for (const auto &o : node->options)
                    if (platform::startsWith(o, ctx.current, false))
                        out.push_back({o, o, CandidateKind::Option});
                return;
            }
            if (positional == 0 && !node->subcommands.empty())
            {
                for (const auto &[name, _] : node->subcommands)
                    if (platform::startsWith(name, ctx.current, false))
                        out.push_back({name, name, CandidateKind::Subcommand});
                // A command with subcommands takes them first; its own
                // positional args (if any) are offered too.
                if (node->args.empty() && node->literalArgs.empty())
                    return;
            }
            completeArgs(node->args, node->literalArgs, spec, ctx, out);
        }

    private:
        CommandProvider &commands_;
        std::vector<std::filesystem::path> dirs_;
        std::map<std::string, std::shared_ptr<CommandSpec>> specs_;
        bool loaded_ = false;

        struct CacheEntry
        {
            std::chrono::steady_clock::time_point at;
            std::vector<std::string> lines;
        };
        std::map<std::string, CacheEntry> genCache_;

        void ensureLoaded()
        {
            if (!loaded_)
                reload();
        }

        /// "/usr/bin/git" -> "git"; "git.exe" -> "git" on Windows.
        static std::string commandName(const std::string &word)
        {
            std::filesystem::path p(word);
#ifdef _WIN32
            std::string ext = p.extension().string();
            for (char &c : ext)
                c = platform::lower(c);
            if (ext == ".exe" || ext == ".cmd" || ext == ".bat")
                return p.stem().string();
#endif
            return p.filename().string();
        }

        static std::filesystem::path exeDir()
        {
            namespace fs = std::filesystem;
            std::error_code ec;
#ifdef _WIN32
            char buf[MAX_PATH];
            DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
            if (n > 0 && n < MAX_PATH)
                return fs::path(std::string(buf, n)).parent_path();
#elif defined(__APPLE__)
            char buf[4096];
            uint32_t size = sizeof(buf);
            if (_NSGetExecutablePath(buf, &size) == 0)
                return fs::weakly_canonical(fs::path(buf), ec).parent_path();
#else
            fs::path p = fs::read_symlink("/proc/self/exe", ec);
            if (!ec)
                return p.parent_path();
#endif
            return {};
        }

        void loadFile(const std::filesystem::path &file)
        {
            std::ifstream f(file);
            if (!f)
                return;
            std::stringstream ss;
            ss << f.rdbuf();
            json::Value v;
            try
            {
                v = json::parse(ss.str());
            }
            catch (...)
            {
                return; // a broken spec must never break the prompt
            }
            if (!v.isObject())
                return;

            std::vector<std::string> names;
            if (v.contains("command") && v["command"].isString())
                names.push_back(v["command"].asString());
            if (v.contains("commands") && v["commands"].isArray())
                for (const auto &n : v["commands"].asArray())
                    if (n.isString())
                        names.push_back(n.asString());
            if (names.empty())
                names.push_back(file.stem().string());

            auto spec = std::make_shared<CommandSpec>();
            parseNode(v, spec->root, 0);
            if (v.contains("generators") && v["generators"].isObject())
            {
                for (const auto &[gname, gv] : v["generators"].asObject())
                {
                    if (!gv.isObject() || !gv.contains("run") || !gv["run"].isArray())
                        continue;
                    SpecGenerator g;
                    for (const auto &a : gv["run"].asArray())
                        if (a.isString())
                            g.run.push_back(a.asString());
                    g.cacheSeconds = static_cast<int>(gv.getInt("cache_seconds", 3));
                    g.field = static_cast<int>(gv.getInt("field", -1));
                    g.separator = gv.getString("separator", "");
                    spec->generators[gname] = std::move(g);
                }
            }
            for (const auto &n : names)
                specs_.emplace(n, spec); // emplace: an earlier folder wins
        }

        static void parseNode(const json::Value &v, SpecNode &node, int depth)
        {
            if (!v.isObject() || depth > 16)
                return;
            if (v.contains("options") && v["options"].isArray())
                for (const auto &o : v["options"].asArray())
                    if (o.isString())
                        node.options.push_back(o.asString());
            if (v.contains("option_args") && v["option_args"].isObject())
                for (const auto &[k, a] : v["option_args"].asObject())
                    if (a.isString())
                        node.optionArgs[k] = a.asString();
            if (v.contains("args"))
            {
                if (v["args"].isString())
                    node.args = v["args"].asString();
                else if (v["args"].isArray())
                    for (const auto &a : v["args"].asArray())
                        if (a.isString())
                            node.literalArgs.push_back(a.asString());
            }
            if (v.contains("subcommands") && v["subcommands"].isObject())
                for (const auto &[name, sv] : v["subcommands"].asObject())
                {
                    auto child = std::make_unique<SpecNode>();
                    parseNode(sv, *child, depth + 1);
                    node.subcommands[name] = std::move(child);
                }
        }

        void completeArgs(const std::string &kinds, const std::vector<std::string> &literals,
                          const CommandSpec &spec, const CompletionContext &ctx, std::vector<Candidate> &out)
        {
            for (const auto &l : literals)
                if (platform::startsWith(l, ctx.current, false))
                    out.push_back({l, l, CandidateKind::Value});

            size_t start = 0;
            while (start < kinds.size())
            {
                size_t end = kinds.find('+', start);
                if (end == std::string::npos)
                    end = kinds.size();
                std::string kind = kinds.substr(start, end - start);
                start = end + 1;

                if (kind == "files")
                    PathProvider::completeWord(ctx.current, PathProvider::Filter::Any, out);
                else if (kind == "dirs")
                    PathProvider::completeWord(ctx.current, PathProvider::Filter::DirectoriesOnly, out);
                else if (kind == "commands")
                    commands_.complete(ctx, out);
                else if (auto g = spec.generators.find(kind); g != spec.generators.end())
                {
                    for (const auto &line : runGenerator(g->second))
                        if (platform::startsWith(line, ctx.current, false))
                            out.push_back({line, line, CandidateKind::Value});
                }
                // "none" and unknown kinds: nothing
            }
        }

        const std::vector<std::string> &runGenerator(const SpecGenerator &g)
        {
            std::error_code ec;
            std::string key = std::filesystem::current_path(ec).string();
            for (const auto &a : g.run)
                key += '\x1f' + a;
            auto now = std::chrono::steady_clock::now();
            auto it = genCache_.find(key);
            if (it != genCache_.end() && now - it->second.at < std::chrono::seconds(std::max(0, g.cacheSeconds)))
                return it->second.lines;
            auto &e = genCache_[key];
            e.at = now;
            e.lines = captureLines(g.run);
            if (g.field >= 0)
                for (auto &l : e.lines)
                    l = column(l, g.field, g.separator);
            e.lines.erase(std::remove(e.lines.begin(), e.lines.end(), std::string()), e.lines.end());
            return e.lines;
        }

        static std::string column(const std::string &line, int field, const std::string &sep)
        {
            std::vector<std::string> cols;
            if (sep.empty())
            {
                size_t i = 0;
                while (i < line.size())
                {
                    while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
                        ++i;
                    size_t j = i;
                    while (j < line.size() && line[j] != ' ' && line[j] != '\t')
                        ++j;
                    if (j > i)
                        cols.push_back(line.substr(i, j - i));
                    i = j;
                }
            }
            else
            {
                size_t start = 0;
                while (true)
                {
                    size_t end = line.find(sep, start);
                    cols.push_back(line.substr(start, end == std::string::npos ? std::string::npos : end - start));
                    if (end == std::string::npos)
                        break;
                    start = end + sep.size();
                }
            }
            return field < static_cast<int>(cols.size()) ? cols[static_cast<size_t>(field)] : std::string();
        }
    };

} // namespace completion
} // namespace xell
