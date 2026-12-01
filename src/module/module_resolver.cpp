#include "module_resolver.hpp"
#include "../common/json.hpp"
#include "../common/frontend_compiler.hpp"
#include "../lib/errors/error.hpp"
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <filesystem>

// Portable dirname
static std::string parentDir(const std::string &path)
{
    auto pos = path.find_last_of("/\\");
    if (pos == std::string::npos)
        return ".";
    return path.substr(0, pos);
}

namespace xell
{

    std::vector<std::string> ModuleResolver::buildSearchPath(const std::string &fromDir) const
    {
        std::vector<std::string> path;

        // 1. from "dir" — explicit directory
        if (!fromDir.empty())
        {
            std::string resolved = fromDir;
            if (!sourceFile_.empty() && !fromDir.empty() &&
                fromDir[0] != '/' && !(fromDir.size() > 1 && fromDir[1] == ':'))
            {
                resolved = parentDir(sourceFile_) + "/" + fromDir;
            }
            path.push_back(canonicalize(resolved));
        }

        // 2. Directory of the current source file
        if (!sourceFile_.empty())
        {
            path.push_back(parentDir(canonicalize(sourceFile_)));
        }
        else
        {
            path.push_back(".");
        }

        // 3. XELL_PATH environment variable (colon-separated on Unix, semicolon on Windows)
        const char *xellPath = std::getenv("XELL_PATH");
        if (xellPath)
        {
            std::string pathStr(xellPath);
#ifdef _WIN32
            char delim = ';';
#else
            char delim = ':';
#endif
            std::istringstream ss(pathStr);
            std::string dir;
            while (std::getline(ss, dir, delim))
            {
                if (!dir.empty())
                    path.push_back(dir);
            }
        }

        // 4. Standard library directory
        // TODO(bytecode): Add stdlib path from installation
        // For now, check relative to the executable or a known location

        return path;
    }

    std::string ModuleResolver::resolveRelative(const std::string &basePath, const std::string &relative)
    {
        if (!relative.empty() && (relative[0] == '/' || (relative.size() > 1 && relative[1] == ':')))
            return relative; // absolute
        return parentDir(basePath) + "/" + relative;
    }

    std::string ModuleResolver::canonicalize(const std::string &path)
    {
#ifdef _WIN32
        char buf[_MAX_PATH];
        if (_fullpath(buf, path.c_str(), _MAX_PATH))
            return buf;
        return path;
#else
        char *resolved = ::realpath(path.c_str(), nullptr);
        if (resolved)
        {
            std::string result(resolved);
            ::free(resolved);
            return result;
        }
        return path;
#endif
    }

    std::string ModuleResolver::hashFile(const std::string &filePath)
    {
        std::ifstream f(filePath, std::ios::binary);
        if (!f.is_open())
            return "";
        std::ostringstream ss;
        ss << f.rdbuf();
        std::string content = ss.str();
        return hash::sha256_string(content);
    }

    // ====================================================================
    // .xell_meta fast-path reader (JSON parser)
    // ====================================================================
    //
    // Reads .xell_meta JSON and extracts the "modules" mapping:
    //   module_name → filename (relative to the directory)

    std::unordered_map<std::string, std::string>
    ModuleResolver::readMetaIndex(const std::string &dirPath, bool *outMetaExists)
    {
        if (outMetaExists)
            *outMetaExists = false;
        std::unordered_map<std::string, std::string> result;
        namespace fs = std::filesystem;

        fs::path metaPath = fs::path(dirPath) / ".xell_meta";
        if (!fs::exists(metaPath))
            return result;

        std::ifstream f(metaPath.string());
        if (!f.is_open())
            return result;

        std::string content((std::istreambuf_iterator<char>(f)),
                            std::istreambuf_iterator<char>());

        try
        {
            auto root = xell::json::parse(content);
            if (!root.isObject())
                return result;

            if (outMetaExists)
                *outMetaExists = true;

            if (root.has("modules") && root["modules"].isObject())
            {
                const auto &mods = root["modules"].asObject();
                for (const auto &pair : mods)
                {
                    if (pair.second.isObject() && pair.second.has("file") && pair.second["file"].isString())
                    {
                        result[pair.first] = pair.second["file"].asString();
                    }
                }
            }
        }
        catch (const xell::json::ParseError &)
        {
            return result;
        }

        return result;
    }

    // ====================================================================
    // Slow-path scan: parse all .xell files to find module names
    // ====================================================================
    //
    // Scans .xell files and looks for "module NAME :" declarations.
    // This is O(n) in the number of files — much slower than .xell_meta.

    std::unordered_map<std::string, std::string>
    ModuleResolver::slowPathScan(const std::string &dirPath)
    {
        std::unordered_map<std::string, std::string> result;
        namespace fs = std::filesystem;

        if (!fs::exists(dirPath) || !fs::is_directory(dirPath))
            return result;

        for (const auto &entry : fs::directory_iterator(dirPath))
        {
            if (entry.is_regular_file())
            {
                auto ext = entry.path().extension().string();
                if (ext != ".xel" && ext != ".xell")
                    continue;
                std::ifstream f(entry.path().string());
                if (!f.is_open())
                    continue;

                std::string content((std::istreambuf_iterator<char>(f)),
                                    std::istreambuf_iterator<char>());

                try
                {
                    auto prog = FrontendCompiler::parse(
                        content, CompileOptions{entry.path().string()});
                    if (prog)
                    {
                        for (const auto &stmt : prog->statements)
                        {
                            if (auto *md = dynamic_cast<const ModuleDef *>(stmt.get()))
                            {
                                result[md->name] = entry.path().string();
                            }
                            else if (auto *exp = dynamic_cast<const ExportDecl *>(stmt.get()))
                            {
                                if (auto *emd = dynamic_cast<const ModuleDef *>(exp->declaration.get()))
                                    result[emd->name] = entry.path().string();
                            }
                        }
                    }
                }
                catch (...)
                {
                    // Skip files that fail to parse during directory scan
                }
            }
        }

        return result;
    }

    // ====================================================================
    // resolveFromFileSystem — full module resolution pipeline
    // ====================================================================

    std::shared_ptr<XModule> ModuleResolver::resolveFromFileSystem(
        const std::string &moduleName,
        const std::string &fromDir,
        std::vector<std::string> *warnings)
    {
        // Already cached?
        if (isSessionCached(moduleName))
            return getSessionCached(moduleName);

        auto searchPath = buildSearchPath(fromDir);
        std::string foundFilePath;

        for (const auto &dir : searchPath)
        {
            // Fast path: check .xell_meta
            bool metaExists = false;
            auto metaIndex = readMetaIndex(dir, &metaExists);
            if (metaExists)
            {
                auto it = metaIndex.find(moduleName);
                if (it != metaIndex.end())
                {
                    namespace fs = std::filesystem;
                    foundFilePath = (fs::path(dir) / it->second).string();
                    break;
                }
                continue; // .xell_meta exists but doesn't have this module
            }

            // Slow path: scan .xell files
            auto scanned = slowPathScan(dir);
            if (!scanned.empty())
            {
                if (warnings)
                {
                    warnings->push_back("Warning: no .xell_meta found in " + dir +
                                        "\n         scanning all .xell files (slow). Run:\n"
                                        "             xell --make_module " +
                                        dir + "/\n"
                                              "         to index this directory.");
                }

                auto it = scanned.find(moduleName);
                if (it != scanned.end())
                {
                    foundFilePath = it->second;
                    break;
                }
            }
        }

        if (foundFilePath.empty())
            return nullptr;

        // Canonical path for circular detection
        std::string canonical = canonicalize(foundFilePath);

        if (isImporting(canonical))
            throw BringError("Circular import detected: '" + foundFilePath + "'", 0);

        // Execute the file through the callback
        if (!fileExecutor_)
            return nullptr;

        markImporting(canonical);

        try
        {
            auto modulesInFile = fileExecutor_(foundFilePath);
            unmarkImporting(canonical);

            // Cache all modules found in the file
            for (auto &[name, mod] : modulesInFile)
            {
                if (!isSessionCached(name))
                    cacheModule(name, mod);
            }

            // Return the requested module
            auto it = modulesInFile.find(moduleName);
            if (it != modulesInFile.end())
                return it->second;

            // May have been cached by the executor
            return getSessionCached(moduleName);
        }
        catch (...)
        {
            unmarkImporting(canonical);
            throw;
        }
    }

} // namespace xell
