#pragma once

// =============================================================================
// language_registry.hpp — Plug-and-play language configuration registry
// =============================================================================
// Maps file extensions and filenames to:
//   - Tree-sitter grammar (.so/.dylib/.dll) & query (.scm) paths
//   - LSP server command & root markers
//   - DAP debug adapter command & type
//   - CLI formatter command
//
// Loads bundled assets/languages.json and merges user overrides from
// <userConfigDir>/languages.json so new languages need zero C++ changes.
// =============================================================================

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "common/json.hpp"

namespace xterm
{

    struct TreeSitterConfig
    {
        std::string grammar;    // e.g. "tree-sitter-cpp.so"
        std::string symbol;     // e.g. "tree_sitter_cpp"
        std::string highlights; // e.g. "queries/cpp/highlights.scm"
        std::string folds;      // e.g. "queries/cpp/folds.scm"
        std::string indents;    // e.g. "queries/cpp/indents.scm"
    };

    struct LspServerConfig
    {
        std::vector<std::string> command;     // argv[0..N]
        std::vector<std::string> rootMarkers; // e.g. ["compile_commands.json", ".git"]
        xell::json::Value initializationOptions;
    };

    struct DapAdapterConfig
    {
        std::vector<std::string> adapter; // argv[0..N]
        std::string type;                 // e.g. "lldb", "python", "xell"
        std::string request = "launch";   // "launch" or "attach"
    };

    struct FormatterConfig
    {
        std::vector<std::string> command; // argv[0..N], supports ${file}
        bool formatOnSave = false;
    };

    struct RunConfig
    {
        std::string command; // shell command template, supports ${file}, ${fileStem}, ${fileDir}
    };

    struct ToolInstallConfig
    {
        std::vector<std::string> pip;
        std::vector<std::string> npm;
        std::vector<std::string> rustup;
        std::vector<std::string> go;
        std::vector<std::string> linuxCmd;
        std::vector<std::string> darwinCmd;
        std::vector<std::string> win32Cmd;
    };

    struct LanguageConfig
    {
        std::string id;
        std::string name;
        std::vector<std::string> extensions;
        std::vector<std::string> filenames;
        int tabSize = 4;
        bool insertSpaces = true;
        std::string lineComment;
        TreeSitterConfig treeSitter;
        LspServerConfig lsp;
        DapAdapterConfig dap;
        FormatterConfig formatter;
        RunConfig run;
        ToolInstallConfig install;
    };

    class LanguageRegistry
    {
    public:
        /// Load or merge language definitions from a JSON file.
        /// Subsequent calls merge/override by language id.
        bool loadFromFile(const std::string &path)
        {
            std::ifstream f(path);
            if (!f.is_open())
                return false;

            std::string content((std::istreambuf_iterator<char>(f)),
                                std::istreambuf_iterator<char>());
            return loadFromString(content);
        }

        bool loadFromString(const std::string &jsonText)
        {
            xell::json::Value root;
            try
            {
                root = xell::json::parse(jsonText);
            }
            catch (...)
            {
                return false;
            }

            if (!root.isObject() || !root.has("languages") || !root["languages"].isObject())
                return false;

            for (const auto &[langId, entry] : root["languages"].asObject())
            {
                if (!entry.isObject())
                    continue;

                LanguageConfig cfg = languages_.count(langId) ? languages_[langId] : LanguageConfig{};
                cfg.id = langId;

                if (entry.has("name") && entry["name"].isString())
                    cfg.name = entry["name"].asString();
                else if (cfg.name.empty())
                    cfg.name = langId;

                if (entry.has("extensions") && entry["extensions"].isArray())
                    cfg.extensions = parseStringArray(entry["extensions"]);

                if (entry.has("filenames") && entry["filenames"].isArray())
                    cfg.filenames = parseStringArray(entry["filenames"]);

                if (entry.has("tabSize") && entry["tabSize"].isInt())
                    cfg.tabSize = static_cast<int>(entry["tabSize"].asInt());

                if (entry.has("insertSpaces") && entry["insertSpaces"].isBool())
                    cfg.insertSpaces = entry["insertSpaces"].asBool();

                if (entry.has("lineComment") && entry["lineComment"].isString())
                    cfg.lineComment = entry["lineComment"].asString();

                if (entry.has("treeSitter") && entry["treeSitter"].isObject())
                {
                    const auto &ts = entry["treeSitter"];
                    if (ts.has("grammar")) cfg.treeSitter.grammar = ts.getString("grammar", cfg.treeSitter.grammar);
                    if (ts.has("symbol")) cfg.treeSitter.symbol = ts.getString("symbol", cfg.treeSitter.symbol);
                    if (ts.has("highlights")) cfg.treeSitter.highlights = ts.getString("highlights", cfg.treeSitter.highlights);
                    if (ts.has("folds")) cfg.treeSitter.folds = ts.getString("folds", cfg.treeSitter.folds);
                    if (ts.has("indents")) cfg.treeSitter.indents = ts.getString("indents", cfg.treeSitter.indents);
                }

                if (entry.has("lsp") && entry["lsp"].isObject())
                {
                    const auto &lsp = entry["lsp"];
                    if (lsp.has("command") && lsp["command"].isArray())
                        cfg.lsp.command = parseStringArray(lsp["command"]);
                    if (lsp.has("rootMarkers") && lsp["rootMarkers"].isArray())
                        cfg.lsp.rootMarkers = parseStringArray(lsp["rootMarkers"]);
                    if (lsp.has("initializationOptions"))
                        cfg.lsp.initializationOptions = lsp["initializationOptions"];
                }

                if (entry.has("dap") && entry["dap"].isObject())
                {
                    const auto &dap = entry["dap"];
                    if (dap.has("adapter") && dap["adapter"].isArray())
                        cfg.dap.adapter = parseStringArray(dap["adapter"]);
                    if (dap.has("type"))
                        cfg.dap.type = dap.getString("type", cfg.dap.type);
                    if (dap.has("request"))
                        cfg.dap.request = dap.getString("request", cfg.dap.request);
                }

                if (entry.has("formatter") && entry["formatter"].isObject())
                {
                    const auto &fmt = entry["formatter"];
                    if (fmt.has("command") && fmt["command"].isArray())
                        cfg.formatter.command = parseStringArray(fmt["command"]);
                    if (fmt.has("formatOnSave") && fmt["formatOnSave"].isBool())
                        cfg.formatter.formatOnSave = fmt["formatOnSave"].asBool();
                }

                if (entry.has("run") && entry["run"].isObject())
                {
                    const auto &rn = entry["run"];
                    if (rn.has("command"))
                        cfg.run.command = rn.getString("command", cfg.run.command);
                }

                if (entry.has("install") && entry["install"].isObject())
                {
                    const auto &inst = entry["install"];
                    if (inst.has("pip") && inst["pip"].isArray())
                        cfg.install.pip = parseStringArray(inst["pip"]);
                    if (inst.has("npm") && inst["npm"].isArray())
                        cfg.install.npm = parseStringArray(inst["npm"]);
                    if (inst.has("rustup") && inst["rustup"].isArray())
                        cfg.install.rustup = parseStringArray(inst["rustup"]);
                    if (inst.has("go") && inst["go"].isArray())
                        cfg.install.go = parseStringArray(inst["go"]);
                    if (inst.has("linux") && inst["linux"].isArray())
                        cfg.install.linuxCmd = parseStringArray(inst["linux"]);
                    if (inst.has("darwin") && inst["darwin"].isArray())
                        cfg.install.darwinCmd = parseStringArray(inst["darwin"]);
                    if (inst.has("win32") && inst["win32"].isArray())
                        cfg.install.win32Cmd = parseStringArray(inst["win32"]);
                }

                languages_[langId] = std::move(cfg);
            }

            rebuildIndexes();
            return true;
        }

        const LanguageConfig *detectByPath(const std::string &filePath) const
        {
            if (filePath.empty())
                return nullptr;

            std::filesystem::path p(filePath);
            std::string fname = p.filename().string();
            auto fnIt = filenameToId_.find(fname);
            if (fnIt != filenameToId_.end())
                return getById(fnIt->second);

            std::string ext = toLower(p.extension().string());
            if (!ext.empty())
            {
                auto extIt = extToId_.find(ext);
                if (extIt != extToId_.end())
                    return getById(extIt->second);
            }
            return nullptr;
        }

        const LanguageConfig *getById(const std::string &id) const
        {
            auto it = languages_.find(id);
            return (it != languages_.end()) ? &it->second : nullptr;
        }

        const std::unordered_map<std::string, LanguageConfig> &allLanguages() const
        {
            return languages_;
        }

    private:
        std::unordered_map<std::string, LanguageConfig> languages_;
        std::unordered_map<std::string, std::string> extToId_;
        std::unordered_map<std::string, std::string> filenameToId_;

        static std::string toLower(std::string s)
        {
            std::transform(s.begin(), s.end(), s.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        }

        static std::vector<std::string> parseStringArray(const xell::json::Value &arr)
        {
            std::vector<std::string> out;
            if (!arr.isArray())
                return out;
            for (const auto &v : arr.asArray())
            {
                if (v.isString())
                    out.push_back(v.asString());
            }
            return out;
        }

        void rebuildIndexes()
        {
            extToId_.clear();
            filenameToId_.clear();
            for (const auto &[id, cfg] : languages_)
            {
                for (const auto &ext : cfg.extensions)
                    extToId_[toLower(ext)] = id;
                for (const auto &fn : cfg.filenames)
                    filenameToId_[fn] = id;
            }
        }
    };

} // namespace xterm
