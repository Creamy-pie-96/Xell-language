#pragma once

// =============================================================================
// Archive & Compression builtins — zip, tar, gzip, bzip2, xz
// =============================================================================
// zip, unzip_archive, tar_create, tar_extract,
// gzip_compress, gunzip_decompress,
// bzip2_compress, bunzip2_decompress,
// xz_compress, xz_decompress
//
// All operations wrap system commands for maximum compatibility.
// Each function validates inputs, calls the appropriate tool,
// and throws on failure.
// =============================================================================

#include "builtin_registry.hpp"
#include "../lib/errors/error.hpp"
#include "../shell/shell_runner.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <sstream>
#include <filesystem>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace xell
{

#ifdef _WIN32
    // Windows' own tar.exe (bsdtar: reads/writes zip, takes C:\ paths), even
    // when a GNU tar from Git or MSYS comes first on PATH.
    static inline std::string windowsTar()
    {
        const char *root = std::getenv("SystemRoot");
        std::string p = std::string(root ? root : "C:\\Windows") + "\\System32\\tar.exe";
        std::error_code ec;
        return std::filesystem::exists(p, ec) ? p : std::string("tar");
    }
#endif

    static inline std::string tarProgram()
    {
#ifdef _WIN32
        return windowsTar();
#else
        return "tar";
#endif
    }

    // Helper: run archive command via ShellRunner (direct argv, no shell)
    struct ArchiveRunResult
    {
        int exitCode = -1;
        std::string stderrStr;
    };

    static inline ArchiveRunResult runArchiveArgv(const std::vector<std::string> &argv, const std::string &cwd = "", int line = 0)
    {
        ProcessOptions popts;
        popts.captureStdout = true;
        popts.captureStderr = true;
        popts.stdinMode = "closed";
        if (!cwd.empty())
            popts.cwd = cwd;
        try
        {
            auto res = ShellRunner::run(argv, popts, line);
            std::string err = res.stderrStr;
            while (!err.empty() && (err.back() == '\n' || err.back() == '\r' || err.back() == ' '))
                err.pop_back();
            return {res.exitCode, std::move(err)};
        }
        catch (const std::exception &e)
        {
            return {-1, e.what()};
        }
        catch (...)
        {
            return {-1, ""};
        }
    }

    static inline std::filesystem::path createDestDirTracked(const std::string &dest)
    {
        std::filesystem::path p(dest);
        if (std::filesystem::exists(p))
            return {};
        std::filesystem::path topCreated = p;
        for (std::filesystem::path cur = p; !cur.empty() && cur != cur.parent_path(); cur = cur.parent_path())
        {
            if (std::filesystem::exists(cur))
                break;
            topCreated = cur;
        }
        std::filesystem::create_directories(p);
        return topCreated;
    }

    static inline void throwArchiveError(const char *fnName, const ArchiveRunResult &res, int line)
    {
        std::string msg = std::string(fnName) + "() failed (exit code " + std::to_string(res.exitCode) + ")";
        if (!res.stderrStr.empty())
            msg += ": " + res.stderrStr;
        throw RuntimeError(msg, line);
    }

    static inline void registerArchiveBuiltins(BuiltinTable &t)
    {
        // =================================================================
        // zip_archive(src, dest) — create zip archive
        // src can be a file or directory, dest is the .zip output path
        // =================================================================
        t["zip_archive"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("zip_archive", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("zip_archive() expects (src: string, dest: string)", line);

            std::string src = args[0].asString();
            std::string dest = args[1].asString();

            if (!std::filesystem::exists(src))
                throw FileNotFoundError(src, line);

#ifdef _WIN32
            // bsdtar (Windows' own tar.exe) writes zip; same layout as POSIX
            // zip: a folder's contents at the top, a file by its name only.
            ArchiveRunResult res;
            std::filesystem::path absDest = std::filesystem::absolute(dest);
            std::vector<std::string> argv = {windowsTar(), "-a", "-c", "-f", absDest.string()};
            if (std::filesystem::is_directory(src))
            {
                argv.push_back("-C");
                argv.push_back(src);
                for (auto &e : std::filesystem::directory_iterator(src))
                    argv.push_back(e.path().filename().string());
            }
            else
            {
                std::filesystem::path sp(src);
                argv.push_back("-C");
                argv.push_back(sp.has_parent_path() ? sp.parent_path().string() : ".");
                argv.push_back(sp.filename().string());
            }
            res = runArchiveArgv(argv, "", line);
#else
            ArchiveRunResult res;
            if (std::filesystem::is_directory(src))
            {
                std::string absDest = std::filesystem::absolute(dest).string();
                res = runArchiveArgv({"zip", "-r", absDest, "."}, src, line);
            }
            else
            {
                res = runArchiveArgv({"zip", "-j", dest, "--", src}, "", line);
            }
#endif
            if (res.exitCode != 0)
                throwArchiveError("zip_archive", res, line);
            return XObject::makeBool(true);
        };

        // =================================================================
        // unzip_archive(src, dest=".") — extract zip archive
        // =================================================================
        t["unzip_archive"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.empty() || args.size() > 2)
                throw ArityError("unzip_archive", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("unzip_archive() src must be a string", line);

            std::string src = args[0].asString();
            std::string dest = ".";
            if (args.size() == 2)
            {
                if (!args[1].isString())
                    throw TypeError("unzip_archive() dest must be a string", line);
                dest = args[1].asString();
            }

            if (!std::filesystem::exists(src))
                throw FileNotFoundError(src, line);

            std::filesystem::path createdRoot = createDestDirTracked(dest);

#ifdef _WIN32
            ArchiveRunResult res = runArchiveArgv({windowsTar(), "-x", "-f", src, "-C", dest}, "", line);
#else
            ArchiveRunResult res = runArchiveArgv({"unzip", "-o", "--", src, "-d", dest}, "", line);
#endif
            if (res.exitCode != 0)
            {
                if (!createdRoot.empty())
                {
                    std::error_code ec;
                    std::filesystem::remove_all(createdRoot, ec);
                }
                throwArchiveError("unzip_archive", res, line);
            }
            return XObject::makeBool(true);
        };

        // =================================================================
        // tar_create(src, dest) — create tar archive
        // Detects compression from extension: .tar.gz/.tgz → gzip,
        // .tar.bz2 → bzip2, .tar.xz → xz, .tar → none
        // =================================================================
        t["tar_create"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("tar_create", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("tar_create() expects (src: string, dest: string)", line);

            std::string src = args[0].asString();
            std::string dest = args[1].asString();

            if (!std::filesystem::exists(src))
                throw FileNotFoundError(src, line);

            // Determine compression flag from extension
            std::string flag = "";
            if (dest.size() >= 7 && dest.substr(dest.size() - 7) == ".tar.gz")
                flag = "z";
            else if (dest.size() >= 4 && dest.substr(dest.size() - 4) == ".tgz")
                flag = "z";
            else if (dest.size() >= 8 && dest.substr(dest.size() - 8) == ".tar.bz2")
                flag = "j";
            else if (dest.size() >= 7 && dest.substr(dest.size() - 7) == ".tar.xz")
                flag = "J";
            // else plain .tar

            std::string tarOpt = "-c" + flag + "f";
            ArchiveRunResult res = runArchiveArgv({tarProgram(), tarOpt, dest, "--", src}, "", line);
            if (res.exitCode != 0)
                throwArchiveError("tar_create", res, line);
            return XObject::makeBool(true);
        };

        // =================================================================
        // tar_extract(src, dest=".") — extract tar archive
        // Auto-detects compression from extension
        // =================================================================
        t["tar_extract"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.empty() || args.size() > 2)
                throw ArityError("tar_extract", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("tar_extract() src must be a string", line);

            std::string src = args[0].asString();
            std::string dest = ".";
            if (args.size() == 2)
            {
                if (!args[1].isString())
                    throw TypeError("tar_extract() dest must be a string", line);
                dest = args[1].asString();
            }

            if (!std::filesystem::exists(src))
                throw FileNotFoundError(src, line);

            std::filesystem::path createdRoot = createDestDirTracked(dest);

            ArchiveRunResult res = runArchiveArgv({tarProgram(), "-xf", src, "-C", dest}, "", line);
            if (res.exitCode != 0)
            {
                if (!createdRoot.empty())
                {
                    std::error_code ec;
                    std::filesystem::remove_all(createdRoot, ec);
                }
                throwArchiveError("tar_extract", res, line);
            }
            return XObject::makeBool(true);
        };

        // =================================================================
        // gzip_compress(path) — compress file with gzip
        // Replaces file with .gz version
        // =================================================================
        t["gzip_compress"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("gzip_compress", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("gzip_compress() expects a file path string", line);

            std::string path = args[0].asString();
            if (!std::filesystem::exists(path))
                throw FileNotFoundError(path, line);

            ArchiveRunResult res = runArchiveArgv({"gzip", "-f", "-k", "--", path}, "", line);
            if (res.exitCode != 0)
                throwArchiveError("gzip_compress", res, line);
            return XObject::makeString(path + ".gz");
        };

        // =================================================================
        // gunzip_decompress(path) — decompress .gz file
        // =================================================================
        t["gunzip_decompress"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("gunzip_decompress", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("gunzip_decompress() expects a file path string", line);

            std::string path = args[0].asString();
            if (!std::filesystem::exists(path))
                throw FileNotFoundError(path, line);

            // Determine output name
            std::string outPath = path;
            if (outPath.size() >= 3 && outPath.substr(outPath.size() - 3) == ".gz")
                outPath = outPath.substr(0, outPath.size() - 3);
            else if (outPath.size() >= 4 && outPath.substr(outPath.size() - 4) == ".tgz")
                outPath = outPath.substr(0, outPath.size() - 4) + ".tar";
            else if (outPath.size() >= 2 && (outPath.substr(outPath.size() - 2) == ".z" || outPath.substr(outPath.size() - 2) == ".Z"))
                outPath = outPath.substr(0, outPath.size() - 2);
            else
                outPath += ".out";

            ArchiveRunResult res = runArchiveArgv({"gunzip", "-f", "-k", "--", path}, "", line);
            if (res.exitCode != 0)
                throwArchiveError("gunzip_decompress", res, line);
            return XObject::makeString(outPath);
        };

        // =================================================================
        // bzip2_compress(path) — compress file with bzip2
        // =================================================================
        t["bzip2_compress"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("bzip2_compress", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("bzip2_compress() expects a file path string", line);

            std::string path = args[0].asString();
            if (!std::filesystem::exists(path))
                throw FileNotFoundError(path, line);

            ArchiveRunResult res = runArchiveArgv({"bzip2", "-f", "-k", "--", path}, "", line);
            if (res.exitCode != 0)
                throwArchiveError("bzip2_compress", res, line);
            return XObject::makeString(path + ".bz2");
        };

        // =================================================================
        // bunzip2_decompress(path) — decompress .bz2 file
        // =================================================================
        t["bunzip2_decompress"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("bunzip2_decompress", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("bunzip2_decompress() expects a file path string", line);

            std::string path = args[0].asString();
            if (!std::filesystem::exists(path))
                throw FileNotFoundError(path, line);

            std::string outPath = path;
            if (outPath.size() >= 4 && outPath.substr(outPath.size() - 4) == ".bz2")
                outPath = outPath.substr(0, outPath.size() - 4);
            else
                outPath += ".out";

            ArchiveRunResult res = runArchiveArgv({"bunzip2", "-f", "-k", "--", path}, "", line);
            if (res.exitCode != 0)
                throwArchiveError("bunzip2_decompress", res, line);
            return XObject::makeString(outPath);
        };

        // =================================================================
        // xz_compress(path) — compress file with xz
        // =================================================================
        t["xz_compress"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("xz_compress", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("xz_compress() expects a file path string", line);

            std::string path = args[0].asString();
            if (!std::filesystem::exists(path))
                throw FileNotFoundError(path, line);

            ArchiveRunResult res = runArchiveArgv({"xz", "-f", "-k", "--", path}, "", line);
            if (res.exitCode != 0)
                throwArchiveError("xz_compress", res, line);
            return XObject::makeString(path + ".xz");
        };

        // =================================================================
        // xz_decompress(path) — decompress .xz file
        // =================================================================
        t["xz_decompress"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("xz_decompress", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("xz_decompress() expects a file path string", line);

            std::string path = args[0].asString();
            if (!std::filesystem::exists(path))
                throw FileNotFoundError(path, line);

            std::string outPath = path;
            if (outPath.size() >= 3 && outPath.substr(outPath.size() - 3) == ".xz")
                outPath = outPath.substr(0, outPath.size() - 3);
            else
                outPath += ".out";

            ArchiveRunResult res = runArchiveArgv({"xz", "-d", "-f", "-k", "--", path}, "", line);
            if (res.exitCode != 0)
                throwArchiveError("xz_decompress", res, line);
            return XObject::makeString(outPath);
        };

        // =================================================================
        // zip_list(src) — list member paths in a zip archive
        // =================================================================
        t["zip_list"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("zip_list", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("zip_list() expects a string path", line);
            std::string src = args[0].asString();
            if (!std::filesystem::exists(src))
                throw FileNotFoundError(src, line);
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = true;
            popts.stdinMode = "closed";
#ifdef _WIN32
            auto res = ShellRunner::run({windowsTar(), "-t", "-f", src}, popts, line);
#else
            auto res = ShellRunner::run({"unzip", "-Z1", "--", src}, popts, line);
#endif
            if (res.exitCode != 0)
                throwArchiveError("zip_list", {res.exitCode, res.stderrStr}, line);
            std::vector<XObject> entries;
            std::istringstream iss(res.stdoutStr);
            std::string entry;
            while (std::getline(iss, entry))
            {
                if (!entry.empty() && entry.back() == '\r')
                    entry.pop_back();
                if (!entry.empty())
                    entries.push_back(XObject::makeString(entry));
            }
            return XObject::makeList(std::move(entries));
        };

        // =================================================================
        // tar_list(src) — list member paths in a tar archive
        // =================================================================
        t["tar_list"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("tar_list", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("tar_list() expects a string path", line);
            std::string src = args[0].asString();
            if (!std::filesystem::exists(src))
                throw FileNotFoundError(src, line);
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = true;
            popts.stdinMode = "closed";
            auto res = ShellRunner::run({tarProgram(), "-tf", src}, popts, line);
            if (res.exitCode != 0)
                throwArchiveError("tar_list", {res.exitCode, res.stderrStr}, line);
            std::vector<XObject> entries;
            std::istringstream iss(res.stdoutStr);
            std::string entry;
            while (std::getline(iss, entry))
            {
                if (!entry.empty() && entry.back() == '\r')
                    entry.pop_back();
                if (!entry.empty())
                    entries.push_back(XObject::makeString(entry));
            }
            return XObject::makeList(std::move(entries));
        };
    }

} // namespace xell
