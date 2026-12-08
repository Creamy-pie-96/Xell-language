#pragma once

// =============================================================================
// Text Processing builtins — Unix-like text tools implemented in pure C++
// =============================================================================
// head, tail, tail_follow, grep, grep_regex, grep_recursive,
// sed, awk, cut, sort_file, uniq, wc, tee, tr, patch, less, more, xargs
//
// All functions work in both command-style (just prints) and function-style
// (returns a value). The parser desugars `head "file.txt" 10` into
// `head("file.txt", 10)`, so a single BuiltinFn handles both.
// =============================================================================

#include "builtin_registry.hpp"
#include "../lib/errors/error.hpp"
#include "../shell/shell_runner.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <regex>
#include <deque>
#include <thread>
#include <chrono>
#include <cctype>
#include <functional>

namespace xell
{

    inline void registerTextProcBuiltins(BuiltinTable &t)
    {
        auto splitByDelim = [](const std::string &s, const std::string &delim) -> std::vector<std::string>
        {
            std::vector<std::string> parts;
            size_t start = 0;
            while (true)
            {
                size_t pos = s.find(delim, start);
                if (pos == std::string::npos)
                {
                    parts.push_back(s.substr(start));
                    break;
                }
                parts.push_back(s.substr(start, pos - start));
                start = pos + delim.size();
            }
            return parts;
        };

        // =================================================================
        // head(path, n=10) — first N lines of a file → list of strings
        // =================================================================
        t["head"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("head", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("head() expects a string path", line);
            int64_t n = 10;
            if (args.size() == 2)
            {
                if (!args[1].isInt())
                    throw TypeError("head() expects an integer for line count", line);
                n = args[1].asInt();
            }
            std::ifstream ifs(args[0].asString());
            if (!ifs)
                throw FileNotFoundError(args[0].asString(), line);
            std::vector<XObject> result;
            std::string l;
            for (int64_t i = 0; i < n && std::getline(ifs, l); i++)
                result.push_back(XObject::makeString(l));
            return XObject::makeList(std::move(result));
        };

        // =================================================================
        // tail(path, n=10) — last N lines of a file → list of strings
        // =================================================================
        t["tail"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("tail", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("tail() expects a string path", line);
            int64_t n = 10;
            if (args.size() == 2)
            {
                if (!args[1].isInt())
                    throw TypeError("tail() expects an integer for line count", line);
                n = args[1].asInt();
            }
            std::ifstream ifs(args[0].asString());
            if (!ifs)
                throw FileNotFoundError(args[0].asString(), line);
            if (n <= 0)
                return XObject::makeList({});
            std::deque<std::string> buf;
            std::string l;
            while (std::getline(ifs, l))
            {
                buf.push_back(l);
                if (static_cast<int64_t>(buf.size()) > n)
                    buf.pop_front();
            }
            std::vector<XObject> result;
            for (auto &s : buf)
                result.push_back(XObject::makeString(s));
            return XObject::makeList(std::move(result));
        };

        // =================================================================
        // tail_follow(path, n=10, duration_ms=5000) — follow file growth
        // Returns lines added during the monitoring window (capped at last n if n > 0)
        // =================================================================
        t["tail_follow"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 3)
                throw ArityError("tail_follow", args.size() > 3 ? 3 : 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("tail_follow() expects a string path", line);
            int64_t n = 10;
            int64_t durationMs = 5000;
            if (args.size() >= 2)
            {
                if (!args[1].isInt())
                    throw TypeError("tail_follow() expects an integer for line count", line);
                n = args[1].asInt();
            }
            if (args.size() >= 3)
            {
                if (!args[2].isInt())
                    throw TypeError("tail_follow() expects an integer for duration_ms", line);
                durationMs = args[2].asInt();
            }

            std::string path = args[0].asString();
            {
                std::ifstream ifs(path);
                if (!ifs)
                    throw FileNotFoundError(path, line);
            }
            std::error_code ec;
            auto startSize = std::filesystem::file_size(path, ec);
            if (ec)
                throw IOError("tail_follow(): cannot stat " + path + ": " + ec.message(), line);

            auto start = std::chrono::steady_clock::now();
            std::deque<std::string> newLines;
            while (std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now() - start)
                       .count() < durationMs)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                std::error_code loopEc;
                auto curSize = std::filesystem::file_size(path, loopEc);
                if (loopEc)
                    break;
                if (curSize < startSize)
                    startSize = 0; // handle file truncation
                if (curSize > startSize)
                {
                    std::ifstream ifs(path, std::ios::binary);
                    if (!ifs)
                        break;
                    ifs.seekg(static_cast<std::streamoff>(startSize));
                    std::string l;
                    while (std::getline(ifs, l))
                    {
                        newLines.push_back(l);
                        if (n > 0 && static_cast<int64_t>(newLines.size()) > n)
                            newLines.pop_front();
                    }
                    startSize = curSize;
                }
            }
            std::vector<XObject> out;
            if (n <= 0)
                return XObject::makeList({});
            for (auto &s : newLines)
                out.push_back(XObject::makeString(std::move(s)));
            return XObject::makeList(std::move(out));
        };

        // =================================================================
        // grep(pattern, path) — search file for lines containing pattern
        // Returns list of matching lines
        // =================================================================
        t["grep"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("grep", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("grep() expects two strings (pattern, path)", line);
            std::string pattern = args[0].asString();
            std::ifstream ifs(args[1].asString());
            if (!ifs)
                throw FileNotFoundError(args[1].asString(), line);
            std::vector<XObject> result;
            std::string l;
            while (std::getline(ifs, l))
            {
                if (l.find(pattern) != std::string::npos)
                    result.push_back(XObject::makeString(l));
            }
            return XObject::makeList(std::move(result));
        };

        // =================================================================
        // grep_regex(pattern, path) — search using regex
        // Returns list of matching lines
        // =================================================================
        t["grep_regex"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("grep_regex", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("grep_regex() expects two strings (pattern, path)", line);
            std::regex re;
            try
            {
                re = std::regex(args[0].asString());
            }
            catch (const std::regex_error &e)
            {
                throw RuntimeError("grep_regex(): invalid regex: " + std::string(e.what()), line);
            }
            std::ifstream ifs(args[1].asString());
            if (!ifs)
                throw FileNotFoundError(args[1].asString(), line);
            std::vector<XObject> result;
            std::string l;
            while (std::getline(ifs, l))
            {
                if (std::regex_search(l, re))
                    result.push_back(XObject::makeString(l));
            }
            return XObject::makeList(std::move(result));
        };

        // =================================================================
        // grep_recursive(pattern, dir) — search recursively in all files
        // Returns list of maps: {file, line_number, text}
        // =================================================================
        t["grep_recursive"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("grep_recursive", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("grep_recursive() expects two strings (pattern, dir)", line);
            std::string pattern = args[0].asString();
            std::string dir = args[1].asString();
            std::error_code ec;
            if (!std::filesystem::exists(dir, ec))
                throw FileNotFoundError(dir, line);
            if (!std::filesystem::is_directory(dir, ec))
                throw IOError("grep_recursive(): not a directory: " + dir, line);

            std::vector<XObject> results;
            for (auto &entry : std::filesystem::recursive_directory_iterator(
                     dir, std::filesystem::directory_options::skip_permission_denied, ec))
            {
                if (!entry.is_regular_file(ec) || ec)
                    continue;
                // Skip binary files (heuristic: check first 512 bytes for null)
                std::ifstream check(entry.path(), std::ios::binary);
                char buf[512];
                check.read(buf, sizeof(buf));
                auto bytesRead = check.gcount();
                bool binary = false;
                for (int i = 0; i < bytesRead; i++)
                {
                    if (buf[i] == '\0')
                    {
                        binary = true;
                        break;
                    }
                }
                if (binary)
                    continue;

                std::ifstream ifs(entry.path());
                std::string l;
                int64_t lineNum = 0;
                while (std::getline(ifs, l))
                {
                    lineNum++;
                    if (l.find(pattern) != std::string::npos)
                    {
                        XMap m;
                        m.set("file", XObject::makeString(entry.path().string()));
                        m.set("line_number", XObject::makeInt(lineNum));
                        m.set("text", XObject::makeString(l));
                        results.push_back(XObject::makeMap(std::move(m)));
                    }
                }
            }
            return XObject::makeList(std::move(results));
        };

        // =================================================================
        // sed(pattern, replacement, path) — search and replace in file
        // Returns the modified content as string (does NOT modify file)
        // =================================================================
        t["sed"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 3 || args.size() > 4)
                throw ArityError("sed", 3, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString() || !args[2].isString())
                throw TypeError("sed() expects strings (pattern, replacement, path)", line);
            bool inPlace = false;
            if (args.size() == 4)
            {
                if (!args[3].isBool())
                    throw TypeError("sed() in_place flag must be a bool", line);
                inPlace = args[3].asBool();
            }

            std::regex re;
            try
            {
                re = std::regex(args[0].asString());
            }
            catch (const std::regex_error &e)
            {
                throw RuntimeError("sed(): invalid regex: " + std::string(e.what()), line);
            }

            std::ifstream ifs(args[2].asString(), std::ios::binary);
            if (!ifs)
                throw FileNotFoundError(args[2].asString(), line);
            std::ostringstream rawBuf;
            rawBuf << ifs.rdbuf();
            std::string rawContent = rawBuf.str();
            ifs.close();
            bool hadTrailingNewline = !rawContent.empty() && rawContent.back() == '\n';

            std::istringstream iss(rawContent);
            std::ostringstream oss;
            std::string l;
            bool first = true;
            while (std::getline(iss, l))
            {
                if (!first)
                    oss << "\n";
                first = false;
                oss << std::regex_replace(l, re, args[1].asString());
            }
            if (hadTrailingNewline)
                oss << "\n";
            std::string result = oss.str();

            if (inPlace)
            {
                std::ofstream ofs(args[2].asString(), std::ios::binary);
                if (!ofs)
                    throw IOError("sed(): cannot write to " + args[2].asString(), line);
                ofs << result;
            }
            return XObject::makeString(result);
        };

        // =================================================================
        // awk(program, path) — simplified awk: split lines by whitespace,
        // evaluate field references like $1, $2, $0 (whole line), $NF (last)
        // Returns list of result strings
        // =================================================================
        t["awk"] = [splitByDelim](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("awk", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("awk() expects strings (program, path)", line);
            std::string program = args[0].asString();
            std::string delim = " ";
            if (args.size() == 3)
            {
                if (!args[2].isString())
                    throw TypeError("awk() delimiter must be a string", line);
                delim = args[2].asString();
                if (delim.empty())
                    throw ValueError("awk() delimiter cannot be empty", line);
            }

            std::ifstream ifs(args[1].asString());
            if (!ifs)
                throw FileNotFoundError(args[1].asString(), line);

            // Parse field references from program: $0, $1, $2, ..., $NF
            // Simple format: space-separated field references
            // e.g. "$1" or "$1 $3" or "$0"
            std::vector<int> fields; // -1 = $0 (whole line), -2 = $NF (last)
            std::istringstream pss(program);
            std::string tok;
            while (pss >> tok)
            {
                if (tok[0] == '$')
                {
                    std::string num = tok.substr(1);
                    if (num == "0")
                        fields.push_back(-1);
                    else if (num == "NF")
                        fields.push_back(-2);
                    else
                    {
                        bool allDigits = !num.empty();
                        for (unsigned char c : num)
                        {
                            if (!std::isdigit(c))
                            {
                                allDigits = false;
                                break;
                            }
                        }
                        if (!allDigits)
                            throw ValueError("awk(): invalid field reference: " + tok, line);
                        try
                        {
                            int fnum = std::stoi(num);
                            if (fnum < 1)
                                throw ValueError("awk(): invalid field reference: " + tok, line);
                            fields.push_back(fnum);
                        }
                        catch (const ValueError &)
                        {
                            throw;
                        }
                        catch (...)
                        {
                            throw ValueError("awk(): invalid field reference: " + tok, line);
                        }
                    }
                }
                else
                {
                    throw RuntimeError("awk(): expected field reference ($N), got: " + tok, line);
                }
            }

            if (fields.empty())
                throw RuntimeError("awk(): no field references in program", line);

            // Split helper
            auto splitLine = [&](const std::string &s) -> std::vector<std::string>
            {
                std::vector<std::string> parts;
                if (delim == " ")
                {
                    // Split by whitespace (awk default)
                    std::istringstream iss(s);
                    std::string w;
                    while (iss >> w)
                        parts.push_back(w);
                }
                else
                {
                    parts = splitByDelim(s, delim);
                }
                return parts;
            };

            std::vector<XObject> results;
            std::string l;
            while (std::getline(ifs, l))
            {
                auto parts = splitLine(l);
                std::ostringstream out;
                for (size_t i = 0; i < fields.size(); i++)
                {
                    if (i > 0)
                        out << " ";
                    int f = fields[i];
                    if (f == -1)
                        out << l; // $0
                    else if (f == -2)
                        out << (parts.empty() ? "" : parts.back()); // $NF
                    else if (f >= 1 && f <= (int)parts.size())
                        out << parts[f - 1];
                    // out of range fields are silently empty (awk behavior)
                }
                results.push_back(XObject::makeString(out.str()));
            }
            return XObject::makeList(std::move(results));
        };

        // =================================================================
        // cut(path, delim, fields) — extract columns from each line
        // fields is a list of 1-based column indices
        // Returns list of extracted strings
        // =================================================================
        t["cut"] = [splitByDelim](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("cut", 3, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("cut() expects a string path", line);
            if (!args[1].isString())
                throw TypeError("cut() expects a string delimiter", line);
            if (!args[2].isList())
                throw TypeError("cut() expects a list of field indices", line);

            std::string delim = args[1].asString();
            if (delim.empty())
                throw ValueError("cut() delimiter cannot be empty", line);
            XList fieldList;
            {
                auto lk = args[2].lock();
                fieldList = args[2].asList();
            }
            std::vector<int64_t> fieldIndices;
            for (auto &f : fieldList)
            {
                if (!f.isInt())
                    throw TypeError("cut() field indices must be integers", line);
                fieldIndices.push_back(f.asInt());
            }

            std::ifstream ifs(args[0].asString());
            if (!ifs)
                throw FileNotFoundError(args[0].asString(), line);

            std::vector<XObject> results;
            std::string l;
            while (std::getline(ifs, l))
            {
                auto parts = splitByDelim(l, delim);

                std::ostringstream out;
                for (size_t i = 0; i < fieldIndices.size(); i++)
                {
                    if (i > 0)
                        out << delim;
                    int64_t idx = fieldIndices[i];
                    if (idx >= 1 && idx <= static_cast<int64_t>(parts.size()))
                        out << parts[static_cast<size_t>(idx - 1)];
                }
                results.push_back(XObject::makeString(out.str()));
            }
            return XObject::makeList(std::move(results));
        };

        // =================================================================
        // sort_file(path, reverse=false) — sort lines alphabetically
        // Returns sorted list of strings
        // =================================================================
        t["sort_file"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("sort_file", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("sort_file() expects a string path", line);
            bool reverse = false;
            if (args.size() == 2)
            {
                if (!args[1].isBool())
                    throw TypeError("sort_file() reverse flag must be a bool", line);
                reverse = args[1].asBool();
            }

            std::ifstream ifs(args[0].asString());
            if (!ifs)
                throw FileNotFoundError(args[0].asString(), line);
            std::vector<std::string> lines;
            std::string l;
            while (std::getline(ifs, l))
                lines.push_back(l);

            if (reverse)
                std::sort(lines.begin(), lines.end(), std::greater<std::string>());
            else
                std::sort(lines.begin(), lines.end());

            std::vector<XObject> result;
            for (auto &s : lines)
                result.push_back(XObject::makeString(s));
            return XObject::makeList(std::move(result));
        };

        // =================================================================
        // uniq(path) — remove consecutive duplicate lines
        // Returns list of unique lines
        // =================================================================
        t["uniq"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("uniq", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("uniq() expects a string path", line);
            std::ifstream ifs(args[0].asString());
            if (!ifs)
                throw FileNotFoundError(args[0].asString(), line);
            std::vector<XObject> result;
            std::string l, prev;
            bool hasPrev = false;
            while (std::getline(ifs, l))
            {
                if (!hasPrev || l != prev)
                {
                    result.push_back(XObject::makeString(l));
                    prev = l;
                    hasPrev = true;
                }
            }
            return XObject::makeList(std::move(result));
        };

        // =================================================================
        // wc(path) — count lines, words, bytes
        // Returns map {lines, words, bytes}
        // =================================================================
        t["wc"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("wc", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("wc() expects a string path", line);
            std::ifstream ifs(args[0].asString());
            if (!ifs)
                throw FileNotFoundError(args[0].asString(), line);
            int64_t lineCount = 0, wordCount = 0;
            std::string l;
            while (std::getline(ifs, l))
            {
                lineCount++;
                std::istringstream iss(l);
                std::string w;
                while (iss >> w)
                    wordCount++;
            }
            std::error_code ec;
            auto fsz = std::filesystem::file_size(args[0].asString(), ec);
            int64_t byteCount = ec ? 0 : static_cast<int64_t>(fsz);
            XMap result;
            result.set("lines", XObject::makeInt(lineCount));
            result.set("words", XObject::makeInt(wordCount));
            result.set("bytes", XObject::makeInt(byteCount));
            return XObject::makeMap(std::move(result));
        };

        // =================================================================
        // tee(content, path) — write content to file AND return it
        // =================================================================
        t["tee"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("tee", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("tee() expects a string content", line);
            if (!args[1].isString())
                throw TypeError("tee() expects a string path", line);
            std::string content = args[0].asString();
            std::ofstream ofs(args[1].asString());
            if (!ofs)
                throw IOError("tee(): cannot write to " + args[1].asString(), line);
            ofs << content;
            return XObject::makeString(content);
        };

        // =================================================================
        // tr(from, to, input) — translate characters
        // Maps each char in 'from' to the corresponding char in 'to'
        // Returns translated string
        // =================================================================
        t["tr"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("tr", 3, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString() || !args[2].isString())
                throw TypeError("tr() expects three strings (from, to, input)", line);
            std::string from = args[0].asString();
            std::string to = args[1].asString();
            std::string input = args[2].asString();

            // Expand ranges in UTF-8 codepoint space: a-z → abcde...z, α-γ → αβγ
            auto expand = [&](const std::string &s) -> std::vector<std::string>
            {
                auto cps = utf8Split(s);
                std::vector<std::string> result;
                for (size_t i = 0; i < cps.size(); i++)
                {
                    if (i + 2 < cps.size() && cps[i + 1] == "-")
                    {
                        int64_t start = static_cast<int64_t>(utf8DecodeCp(cps[i]));
                        int64_t end = static_cast<int64_t>(utf8DecodeCp(cps[i + 2]));
                        if (start <= end)
                        {
                            for (int64_t c = start; c <= end; c++)
                                result.push_back(utf8EncodeCp(c));
                        }
                        else
                        {
                            for (int64_t c = start; c >= end; c--)
                                result.push_back(utf8EncodeCp(c));
                        }
                        i += 2;
                    }
                    else
                    {
                        result.push_back(cps[i]);
                    }
                }
                return result;
            };

            auto fromCps = expand(from);
            auto toCps = expand(to);
            auto inCps = utf8Split(input);

            std::string output;
            output.reserve(input.size());
            for (const auto &cp : inCps)
            {
                auto it = std::find(fromCps.begin(), fromCps.end(), cp);
                if (it != fromCps.end())
                {
                    size_t idx = static_cast<size_t>(std::distance(fromCps.begin(), it));
                    if (idx < toCps.size())
                        output += toCps[idx];
                    else
                        output += cp;
                }
                else
                {
                    output += cp;
                }
            }
            return XObject::makeString(std::move(output));
        };

        // =================================================================
        // patch(file, patchfile) — apply a simple unified diff patch
        // Supports lines starting with + (add), - (remove), ~ (change)
        // from file_diff() output format
        // =================================================================
        t["patch"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("patch", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("patch() expects two string paths (file, patchfile)", line);

            // Read original file
            std::ifstream ifs(args[0].asString(), std::ios::binary);
            if (!ifs)
                throw FileNotFoundError(args[0].asString(), line);
            std::ostringstream origBuf;
            origBuf << ifs.rdbuf();
            std::string origContent = origBuf.str();
            ifs.close();
            bool hadTrailingNewline = !origContent.empty() && origContent.back() == '\n';

            std::istringstream origIss(origContent);
            std::vector<std::string> lines;
            std::string l;
            while (std::getline(origIss, l))
                lines.push_back(l);

            // Read patch file (file_diff format: +N: line, -N: line, ~N: -old +new)
            std::ifstream pfs(args[1].asString());
            if (!pfs)
                throw FileNotFoundError(args[1].asString(), line);

            // Collect patch operations
            struct PatchOp
            {
                char type;       // '+', '-', '~'
                int lineNum;     // 1-based
                std::string add; // for + and ~
            };
            std::vector<PatchOp> ops;
            std::string pl;
            while (std::getline(pfs, pl))
            {
                if (pl.empty())
                    continue;
                char type = pl[0];
                if (type != '+' && type != '-' && type != '~')
                    continue;
                // Extract line number
                size_t colonPos = pl.find(": ", 1);
                if (colonPos == std::string::npos)
                    continue;
                int lnum;
                try
                {
                    lnum = std::stoi(pl.substr(1, colonPos - 1));
                }
                catch (...)
                {
                    continue;
                }
                std::string content = pl.substr(colonPos + 2);
                PatchOp op;
                op.type = type;
                op.lineNum = lnum;
                if (type == '~')
                {
                    // Format: ~N: -old +new
                    size_t plusPos = content.find(" +");
                    if (plusPos == std::string::npos)
                        continue;
                    op.add = content.substr(plusPos + 2);
                }
                else if (type == '+')
                {
                    op.add = content;
                }
                ops.push_back(op);
            }

            // Apply operations (process in reverse line order for stability)
            std::stable_sort(ops.begin(), ops.end(), [](const PatchOp &a, const PatchOp &b)
                             { return a.lineNum > b.lineNum; });

            int64_t applied = 0;
            for (auto &op : ops)
            {
                int64_t idx = static_cast<int64_t>(op.lineNum) - 1;
                if (op.type == '-' && idx >= 0 && idx < static_cast<int64_t>(lines.size()))
                {
                    lines.erase(lines.begin() + idx);
                    applied++;
                }
                else if (op.type == '+')
                {
                    if (idx >= 0 && idx <= static_cast<int64_t>(lines.size()))
                    {
                        lines.insert(lines.begin() + idx, op.add);
                        applied++;
                    }
                }
                else if (op.type == '~' && idx >= 0 && idx < static_cast<int64_t>(lines.size()))
                {
                    lines[static_cast<size_t>(idx)] = op.add;
                    applied++;
                }
            }

            // Write back
            std::ofstream ofs(args[0].asString(), std::ios::binary);
            if (!ofs)
                throw IOError("patch(): cannot write to " + args[0].asString(), line);
            for (size_t i = 0; i < lines.size(); i++)
            {
                if (i > 0)
                    ofs << "\n";
                ofs << lines[i];
            }
            if (hadTrailingNewline && !lines.empty())
                ofs << "\n";

            return XObject::makeInt(applied);
        };

        // =================================================================
        // less(path, page_size=20) — paginated file view
        // Returns list of pages (each page is a list of lines)
        // =================================================================
        t["less"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("less", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("less() expects a string path", line);
            int64_t pageSize = 20;
            if (args.size() == 2)
            {
                if (!args[1].isInt())
                    throw TypeError("less() page_size must be an integer", line);
                pageSize = args[1].asInt();
            }
            if (pageSize < 1)
                pageSize = 1;

            std::ifstream ifs(args[0].asString());
            if (!ifs)
                throw FileNotFoundError(args[0].asString(), line);

            std::vector<XObject> pages;
            std::vector<XObject> currentPage;
            std::string l;
            while (std::getline(ifs, l))
            {
                currentPage.push_back(XObject::makeString(l));
                if (static_cast<int64_t>(currentPage.size()) >= pageSize)
                {
                    pages.push_back(XObject::makeList(std::move(currentPage)));
                    currentPage.clear();
                }
            }
            if (!currentPage.empty())
                pages.push_back(XObject::makeList(std::move(currentPage)));
            return XObject::makeList(std::move(pages));
        };

        // =================================================================
        // more(path, page_size=20) — simpler paginated view (alias for less)
        // Returns same structure as less
        // =================================================================
        t["more"] = t["less"];

        // =================================================================
        // xargs(cmd_template, input_list) — build commands from list items
        // cmd_template is a string with {} placeholder for each item
        // Returns list of {command, exit_code, stdout} maps
        // =================================================================
        t["xargs"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("xargs", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("xargs() expects a string command template", line);
            if (!args[1].isList())
                throw TypeError("xargs() expects a list of items", line);
            std::string tmpl = args[0].asString();
            XList items;
            {
                auto lk = args[1].lock();
                items = args[1].asList();
            }
            auto quoteShellArg = [](const std::string &s) -> std::string
            {
                std::string q = "'";
                for (char c : s)
                {
                    if (c == '\'')
                        q += "'\\''";
                    else
                        q += c;
                }
                q += "'";
                return q;
            };
            std::vector<XObject> results;
            for (const auto &item : items)
            {
                std::string val = item.isString() ? item.asString() : item.toString();
                std::string quotedVal = quoteShellArg(val);
                // Replace all {} with the safely quoted item value
                std::string cmd = tmpl;
                size_t pos = 0;
                bool replaced = false;
                while ((pos = cmd.find("{}", pos)) != std::string::npos)
                {
                    cmd.replace(pos, 2, quotedVal);
                    pos += quotedVal.size();
                    replaced = true;
                }
                if (!replaced)
                    cmd += " " + quotedVal;

                ProcessOptions popts;
                popts.captureStdout = true;
                popts.captureStderr = false;
                popts.stdinMode = "closed";
                auto res = ShellRunner::run({"/bin/sh", "-c", cmd}, popts, line);
                XMap m;
                m.set("command", XObject::makeString(cmd));
                m.set("exit_code", XObject::makeInt((int64_t)res.exitCode));
                m.set("stdout", XObject::makeString(res.stdoutStr));
                results.push_back(XObject::makeMap(std::move(m)));
            }
            return XObject::makeList(std::move(results));
        };
    }

} // namespace xell
