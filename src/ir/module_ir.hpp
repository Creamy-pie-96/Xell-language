#pragma once

// =============================================================================
// ModuleIR & Central Hash-Based .xelir Disk Cache (Phase 3)
// =============================================================================
// Wraps a compiled canonical Program + SourceMap metadata + Exports/Imports +
// SHA-256 contentHash(source + resolved_xesy + compiler_version).
//
// Hardening:
//   - Bounds-checked binary reader (prevents OOM on corrupt/truncated .xelir)
//   - Exact EOF check (pos == buf.size()) + corrupt file auto-removal
//   - Atomic writes via unique temp file + std::filesystem::rename()
//   - Complete canonical AST serialization (all Stmt + Expr node types)
// =============================================================================

#include "../common/source_span.hpp"
#include "../hash/hash_algorithm.hpp"
#include "../os/os.hpp"
#include "../parser/ast.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#else
#include <process.h>
#endif

namespace xell
{
    namespace ir
    {

        static constexpr const char *XELIR_MAGIC = "XELIR001";
        static constexpr uint32_t XELIR_SCHEMA_VERSION = 4; // v4: LambdaExpr defaults
        static constexpr const char *XELL_IR_COMPILER_VERSION = "xell-peg-0.2.0";
        static constexpr uint32_t MAX_IR_ITEMS = 4000000;

        struct ModuleIR
        {
            std::string moduleId;    // canonical path or module name
            std::string filePath;    // original source file path
            std::string grammarId;   // "default" or resolved .xesy path
            std::string contentHash; // sha256(source + grammarHash + compilerVersion)
            std::shared_ptr<Program> program;
            std::vector<std::string> exports;
            std::vector<std::string> imports;
            bool loadedFromCache = false;
        };

        class ModuleIRCache
        {
        public:
            static std::string resolveCacheDir(const std::string &overrideDir = "")
            {
                if (!overrideDir.empty())
                    return overrideDir;
                if (const char *envDir = std::getenv("XELL_CACHE_DIR"))
                {
                    if (*envDir)
                        return std::string(envDir);
                }
#ifdef _WIN32
                if (const char *localApp = std::getenv("LOCALAPPDATA"))
                {
                    if (*localApp)
                        return std::string(localApp) + "\\xell\\cache";
                }
                return ".xell_cache";
#else
                if (const char *xdg = std::getenv("XDG_CACHE_HOME"))
                {
                    if (*xdg)
                        return std::string(xdg) + "/xell";
                }
                if (const char *home = std::getenv("HOME"))
                {
                    if (*home)
                        return std::string(home) + "/.cache/xell";
                }
                return "/tmp/xell_cache";
#endif
            }

            /// Identity of the running xell build (path, size, mtime of the
            /// executable): a rebuilt or reinstalled compiler never reuses IR
            /// cached by an older one, without anyone bumping a version.
            static const std::string &buildFingerprint()
            {
                static const std::string fp = []
                {
                    namespace fs = std::filesystem;
                    std::string exe = os::executable_path();
                    std::error_code ec;
                    if (exe.empty() || !fs::exists(exe, ec))
                        return std::string("unknown-build");
                    auto size = fs::file_size(exe, ec);
                    // (libc++ counts in __int128: narrow it for to_string)
                    auto mtime = static_cast<long long>(fs::last_write_time(exe, ec).time_since_epoch().count());
                    return exe + "|" + std::to_string(size) + "|" + std::to_string(mtime);
                }();
                return fp;
            }

            static std::string computeContentHash(const std::string &source,
                                                    const std::string &grammarHash)
            {
                std::string material = source + "|" + grammarHash + "|" + XELL_IR_COMPILER_VERSION + "|" +
                                       buildFingerprint();
                return hash::sha256_string(material);
            }

            static std::string cacheFilePath(const std::string &cacheDir,
                                             const std::string &contentHash)
            {
                namespace fs = std::filesystem;
                return (fs::path(cacheDir) / (contentHash + ".xelir")).string();
            }

            /// Collect top-level exported names & bring dependencies from a Program.
            static void extractMetadata(const Program &prog,
                                        std::vector<std::string> &outExports,
                                        std::vector<std::string> &outImports)
            {
                outExports.clear();
                outImports.clear();
                for (const auto &stmt : prog.statements)
                {
                    if (!stmt)
                        continue;
                    if (auto *exp = dynamic_cast<const ExportDecl *>(stmt.get()))
                    {
                        if (auto *fn = dynamic_cast<const FnDef *>(exp->declaration.get()))
                            outExports.push_back(fn->name);
                        else if (auto *asgn = dynamic_cast<const Assignment *>(exp->declaration.get()))
                            outExports.push_back(asgn->name);
                        else if (auto *imm = dynamic_cast<const ImmutableBinding *>(exp->declaration.get()))
                            outExports.push_back(imm->name);
                        else if (auto *md = dynamic_cast<const ModuleDef *>(exp->declaration.get()))
                            outExports.push_back(md->name);
                        else if (auto *cd = dynamic_cast<const ClassDef *>(exp->declaration.get()))
                            outExports.push_back(cd->name);
                        else if (auto *sd = dynamic_cast<const StructDef *>(exp->declaration.get()))
                            outExports.push_back(sd->name);
                    }
                    else if (auto *fn = dynamic_cast<const FnDef *>(stmt.get()))
                    {
                        outExports.push_back(fn->name);
                    }
                    else if (auto *md = dynamic_cast<const ModuleDef *>(stmt.get()))
                    {
                        outExports.push_back(md->name);
                    }
                    else if (auto *br = dynamic_cast<const BringStmt *>(stmt.get()))
                    {
                        for (const auto &part : br->parts)
                        {
                            if (!part.filePath.empty())
                                outImports.push_back(part.filePath);
                            else if (!part.modulePath.empty())
                                outImports.push_back(part.modulePath[0]);
                        }
                    }
                }
            }

            /// Save ModuleIR atomically to `<cacheDir>/<contentHash>.xelir`.
            static bool save(const ModuleIR &ir, const std::string &cacheDir)
            {
                if (!ir.program || ir.contentHash.empty() || cacheDir.empty())
                    return false;

                std::ostringstream bin(std::ios::binary);
                bin.write(XELIR_MAGIC, 8);
                writeU32(bin, XELIR_SCHEMA_VERSION);
                writeStr(bin, ir.contentHash);
                writeStr(bin, ir.moduleId);
                writeStr(bin, ir.filePath);
                writeStr(bin, ir.grammarId);
                writeStrVec(bin, ir.exports);
                writeStrVec(bin, ir.imports);

                writeU32(bin, static_cast<uint32_t>(ir.program->statements.size()));
                for (const auto &s : ir.program->statements)
                {
                    if (!writeStmt(bin, s.get()))
                        return false;
                }

                namespace fs = std::filesystem;
                std::error_code ec;
                fs::create_directories(cacheDir, ec);
                if (ec)
                    return false;

                std::string finalPath = cacheFilePath(cacheDir, ir.contentHash);
                auto tidHash = std::hash<std::thread::id>{}(std::this_thread::get_id());
#ifndef _WIN32
                long pidVal = static_cast<long>(::getpid());
#else
                long pidVal = static_cast<long>(::_getpid());
#endif
                std::string tmpPath = finalPath + "." + std::to_string(pidVal) +
                                      "." + std::to_string(tidHash) + ".tmp";

                {
                    std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
                    if (!out.is_open())
                        return false;
                    std::string data = bin.str();
                    out.write(data.data(), static_cast<std::streamsize>(data.size()));
                    out.flush();
                    if (!out.good())
                    {
                        out.close();
                        fs::remove(tmpPath, ec);
                        return false;
                    }
                }

                fs::rename(tmpPath, finalPath, ec);
                if (ec)
                {
                    fs::remove(tmpPath, ec);
                    return false;
                }
                return true;
            }

            /// Load ModuleIR from disk if magic, schema version, contentHash, and EOF match.
            /// On any corruption or mismatch, deletes the corrupt cache file and returns nullptr.
            static std::shared_ptr<ModuleIR> load(const std::string &cacheDir,
                                                  const std::string &expectedHash,
                                                  uint32_t fileId)
            {
                if (cacheDir.empty() || expectedHash.empty())
                    return nullptr;

                std::string path = cacheFilePath(cacheDir, expectedHash);
                std::ifstream in(path, std::ios::binary);
                if (!in.is_open())
                    return nullptr;

                std::string buf((std::istreambuf_iterator<char>(in)),
                                std::istreambuf_iterator<char>());
                in.close();

                auto failCorrupt = [&]() -> std::shared_ptr<ModuleIR> {
                    std::error_code ec;
                    std::filesystem::remove(path, ec);
                    return nullptr;
                };

                size_t pos = 0;
                if (buf.size() < 12 || std::memcmp(buf.data(), XELIR_MAGIC, 8) != 0)
                    return failCorrupt();
                pos += 8;

                uint32_t ver = 0;
                if (!readU32(buf, pos, ver) || ver != XELIR_SCHEMA_VERSION)
                    return failCorrupt();

                auto ir = std::make_shared<ModuleIR>();
                if (!readStr(buf, pos, ir->contentHash) || ir->contentHash != expectedHash)
                    return failCorrupt();
                if (!readStr(buf, pos, ir->moduleId) ||
                    !readStr(buf, pos, ir->filePath) ||
                    !readStr(buf, pos, ir->grammarId) ||
                    !readStrVec(buf, pos, ir->exports) ||
                    !readStrVec(buf, pos, ir->imports))
                    return failCorrupt();

                uint32_t stmtCount = 0;
                if (!readU32(buf, pos, stmtCount) || !canAllocCount(buf, pos, stmtCount))
                    return failCorrupt();

                auto prog = std::make_shared<Program>();
                prog->fileId = fileId;
                prog->statements.reserve(stmtCount);
                for (uint32_t i = 0; i < stmtCount; ++i)
                {
                    StmtPtr s = readStmt(buf, pos, fileId);
                    if (!s)
                        return failCorrupt();
                    prog->statements.push_back(std::move(s));
                }

                // Verify exact EOF (no trailing garbage)
                if (pos != buf.size())
                    return failCorrupt();

                ir->program = std::move(prog);
                ir->loadedFromCache = true;
                return ir;
            }

        private:
            enum StmtTag : uint8_t
            {
                ST_EXPR = 1,
                ST_ASSIGN = 2,
                ST_IMMUTABLE = 3,
                ST_IF = 4,
                ST_WHILE = 5,
                ST_FN = 6,
                ST_GIVE = 7,
                ST_BREAK = 8,
                ST_CONTINUE = 9,
                ST_MODULE = 10,
                ST_EXPORT = 11,
                ST_BRING = 12,
                ST_FOR = 13,
                ST_LOOP = 14,
                ST_DOWHILE = 15,
                ST_TRYCATCH = 16,
                ST_THROW = 17,
                ST_INCASE = 18,
                ST_DESTRUCT = 19,
                ST_ENUM = 20,
                ST_STRUCT = 21,
                ST_INTERFACE = 22,
                ST_CLASS = 23,
                ST_MEM_ASSIGN = 24,
                ST_IDX_ASSIGN = 25,
                ST_DEC_FN = 26,
                ST_DEC_CLASS = 27,
                ST_LET = 28,
                ST_DBG_TOGGLE = 29,
                ST_DBG_SAMPLE = 30,
                ST_BREAKPOINT = 31,
                ST_WATCH = 32,
                ST_CHECKPOINT = 33,
                ST_TRACK = 34,
                ST_PROFILE = 35,
                ST_LOG = 36,
            };

            enum ExprTag : uint8_t
            {
                EX_INT = 1,
                EX_FLOAT = 2,
                EX_IMAG = 3,
                EX_STR = 4,
                EX_BOOL = 5,
                EX_NONE = 6,
                EX_IDENT = 7,
                EX_BIN = 8,
                EX_UNARY = 9,
                EX_POSTFIX = 10,
                EX_CALL = 11,
                EX_INDEX = 12,
                EX_MEMBER = 13,
                EX_LIST = 14,
                EX_TUPLE = 15,
                EX_SET = 16,
                EX_MAP = 17,
                EX_TERNARY = 18,
                EX_NAMED_ARG = 19,
                EX_SPREAD = 20,
                EX_FROZEN_SET = 21,
                EX_FSTRING = 22,
                EX_BYTES = 23,
                EX_SLICE = 24,
                EX_CHAINED_CMP = 25,
                EX_IF_EXPR = 26,
                EX_LAMBDA = 27,
                EX_SHELL_CMD = 28,
                EX_SHELL_BLOCK = 29,
                EX_YIELD = 30,
                EX_AWAIT = 31,
                EX_FOR_EXPR = 32,
                EX_WHILE_EXPR = 33,
                EX_LOOP_EXPR = 34,
                EX_INCASE_EXPR = 35,
                EX_LIST_COMP = 36,
                EX_SET_COMP = 37,
                EX_MAP_COMP = 38,
                EX_NUM = 39,
            };

            static bool canAllocCount(const std::string &b, size_t p, uint32_t cnt, size_t minElemBytes = 1)
            {
                if (minElemBytes == 0) minElemBytes = 1;
                return cnt <= MAX_IR_ITEMS && cnt <= (b.size() - p) / minElemBytes;
            }

            static void writeU8(std::ostream &o, uint8_t v) { o.write(reinterpret_cast<const char *>(&v), 1); }
            static void writeU32(std::ostream &o, uint32_t v) { o.write(reinterpret_cast<const char *>(&v), 4); }
            static void writeI32(std::ostream &o, int32_t v) { o.write(reinterpret_cast<const char *>(&v), 4); }
            static void writeI64(std::ostream &o, int64_t v) { o.write(reinterpret_cast<const char *>(&v), 8); }
            static void writeF64(std::ostream &o, double v) { o.write(reinterpret_cast<const char *>(&v), 8); }
            static void writeStr(std::ostream &o, const std::string &s)
            {
                writeU32(o, static_cast<uint32_t>(s.size()));
                o.write(s.data(), static_cast<std::streamsize>(s.size()));
            }
            static void writeStrVec(std::ostream &o, const std::vector<std::string> &v)
            {
                writeU32(o, static_cast<uint32_t>(v.size()));
                for (const auto &s : v)
                    writeStr(o, s);
            }
            static void writeSpan(std::ostream &o, const SourceSpan &sp, int line)
            {
                writeI64(o, sp.line > 0 ? sp.line : line);
                writeI64(o, sp.col);
                writeI64(o, sp.endLine);
                writeI64(o, sp.endCol);
            }

            static bool readU8(const std::string &b, size_t &p, uint8_t &v)
            {
                if (p + 1 > b.size()) return false;
                v = static_cast<uint8_t>(b[p++]);
                return true;
            }
            static bool readU32(const std::string &b, size_t &p, uint32_t &v)
            {
                if (p + 4 > b.size()) return false;
                std::memcpy(&v, b.data() + p, 4);
                p += 4;
                return true;
            }
            static bool readI32(const std::string &b, size_t &p, int32_t &v)
            {
                if (p + 4 > b.size()) return false;
                std::memcpy(&v, b.data() + p, 4);
                p += 4;
                return true;
            }
            static bool readI64(const std::string &b, size_t &p, int64_t &v)
            {
                if (p + 8 > b.size()) return false;
                std::memcpy(&v, b.data() + p, 8);
                p += 8;
                return true;
            }
            static bool readF64(const std::string &b, size_t &p, double &v)
            {
                if (p + 8 > b.size()) return false;
                std::memcpy(&v, b.data() + p, 8);
                p += 8;
                return true;
            }
            static bool readStr(const std::string &b, size_t &p, std::string &s)
            {
                uint32_t len = 0;
                if (!readU32(b, p, len) || len > (b.size() - p)) return false;
                s.assign(b.data() + p, len);
                p += len;
                return true;
            }
            static bool readStrVec(const std::string &b, size_t &p, std::vector<std::string> &v)
            {
                uint32_t cnt = 0;
                if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt, 4)) return false;
                v.clear();
                v.reserve(std::min<uint32_t>(cnt, 4096));
                for (uint32_t i = 0; i < cnt; ++i)
                {
                    std::string s;
                    if (!readStr(b, p, s)) return false;
                    v.push_back(std::move(s));
                }
                return true;
            }
            static bool readSpan(const std::string &b, size_t &p, uint32_t fileId, SourceSpan &sp)
            {
                int64_t ln = 0, c = 0, el = 0, ec = 0;
                if (!readI64(b, p, ln) || !readI64(b, p, c) || !readI64(b, p, el) || !readI64(b, p, ec))
                    return false;
                sp = SourceSpan{fileId, static_cast<int>(ln), static_cast<int>(c), static_cast<int>(el), static_cast<int>(ec)};
                return true;
            }

            static bool writeExprVec(std::ostream &o, const std::vector<ExprPtr> &v)
            {
                writeU32(o, static_cast<uint32_t>(v.size()));
                for (const auto &e : v)
                    if (!writeExpr(o, e.get())) return false;
                return true;
            }
            static bool readExprVec(const std::string &b, size_t &p, uint32_t fileId, std::vector<ExprPtr> &v, bool allowNull = false)
            {
                uint32_t cnt = 0;
                if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) return false;
                v.reserve(cnt);
                for (uint32_t i = 0; i < cnt; ++i)
                {
                    bool ok = false;
                    auto e = readExpr(b, p, fileId, &ok);
                    if (!ok || (!allowNull && !e)) return false;
                    v.push_back(std::move(e));
                }
                return true;
            }

            static bool writeCompClauses(std::ostream &o, const std::vector<CompClause> &cls)
            {
                writeU32(o, static_cast<uint32_t>(cls.size()));
                for (const auto &c : cls)
                {
                    writeU8(o, c.isFor ? 1 : 0);
                    writeStrVec(o, c.vars);
                    if (!writeExpr(o, c.iterable.get()) || !writeExpr(o, c.condition.get()))
                        return false;
                }
                return true;
            }
            static bool readCompClauses(const std::string &b, size_t &p, uint32_t fileId, std::vector<CompClause> &cls)
            {
                uint32_t cnt = 0;
                if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) return false;
                cls.reserve(cnt);
                for (uint32_t i = 0; i < cnt; ++i)
                {
                    CompClause c;
                    uint8_t isf = 0; bool ok1 = false, ok2 = false;
                    if (!readU8(b, p, isf) || !readStrVec(b, p, c.vars)) return false;
                    c.isFor = (isf != 0);
                    c.iterable = readExpr(b, p, fileId, &ok1);
                    c.condition = readExpr(b, p, fileId, &ok2);
                    if (!ok1 || !ok2) return false;
                    cls.push_back(std::move(c));
                }
                return true;
            }

            static bool writeDestructPattern(std::ostream &o, const DestructuringPattern *pat)
            {
                if (!pat) { writeU8(o, 255); return true; }
                writeU8(o, static_cast<uint8_t>(pat->kind));
                writeStr(o, pat->name);
                writeU32(o, static_cast<uint32_t>(pat->elements.size()));
                for (const auto &el : pat->elements)
                    if (!writeDestructPattern(o, el.get())) return false;
                writeU32(o, static_cast<uint32_t>(pat->entries.size()));
                for (const auto &en : pat->entries)
                {
                    writeStr(o, en.key);
                    if (!writeExpr(o, en.keyExpr.get())) return false;
                    if (!writeDestructPattern(o, en.pattern.get())) return false;
                }
                return true;
            }
            static std::unique_ptr<DestructuringPattern> readDestructPattern(const std::string &b, size_t &p, uint32_t fileId, bool *ok)
            {
                *ok = true;
                uint8_t k = 0;
                if (!readU8(b, p, k)) { *ok = false; return nullptr; }
                if (k == 255) return nullptr;
                std::string name; uint32_t ecnt = 0, mcnt = 0;
                if (!readStr(b, p, name) || !readU32(b, p, ecnt) || !canAllocCount(b, p, ecnt)) { *ok = false; return nullptr; }
                auto pat = std::make_unique<DestructuringPattern>(static_cast<DestructuringPattern::Kind>(k), std::move(name));
                pat->elements.reserve(ecnt);
                for (uint32_t i = 0; i < ecnt; ++i)
                {
                    bool okSub = false;
                    auto sub = readDestructPattern(b, p, fileId, &okSub);
                    if (!okSub) { *ok = false; return nullptr; }
                    pat->elements.push_back(std::move(sub));
                }
                if (!readU32(b, p, mcnt) || !canAllocCount(b, p, mcnt)) { *ok = false; return nullptr; }
                pat->entries.reserve(mcnt);
                for (uint32_t i = 0; i < mcnt; ++i)
                {
                    std::string key; bool okSub = false, okKey = false;
                    if (!readStr(b, p, key)) { *ok = false; return nullptr; }
                    auto keyExpr = readExpr(b, p, fileId, &okKey);
                    if (!okKey) { *ok = false; return nullptr; }
                    auto sub = readDestructPattern(b, p, fileId, &okSub);
                    if (!okSub) { *ok = false; return nullptr; }
                    pat->entries.emplace_back(std::move(key), std::move(sub), std::move(keyExpr));
                }
                return pat;
            }

            static bool writeExpr(std::ostream &o, const Expr *e)
            {
                if (!e) { writeU8(o, 0); return true; }
                if (auto *p = dynamic_cast<const IntLiteral *>(e)) { writeU8(o, EX_INT); writeSpan(o, p->span, p->line); writeI64(o, p->value); return true; }
                if (auto *p = dynamic_cast<const FloatLiteral *>(e)) { writeU8(o, EX_FLOAT); writeSpan(o, p->span, p->line); writeF64(o, p->value); return true; }
                if (auto *p = dynamic_cast<const NumberLiteral *>(e)) { writeU8(o, EX_NUM); writeSpan(o, p->span, p->line); writeF64(o, p->value); return true; }
                if (auto *p = dynamic_cast<const ImaginaryLiteral *>(e)) { writeU8(o, EX_IMAG); writeSpan(o, p->span, p->line); writeF64(o, p->value); return true; }
                if (auto *p = dynamic_cast<const StringLiteral *>(e)) { writeU8(o, EX_STR); writeSpan(o, p->span, p->line); writeStr(o, p->value); writeU8(o, p->isRaw ? 1 : 0); writeU8(o, p->isFString ? 1 : 0); return true; }
                if (auto *p = dynamic_cast<const BytesLiteral *>(e)) { writeU8(o, EX_BYTES); writeSpan(o, p->span, p->line); writeStr(o, p->bytes); return true; }
                if (auto *p = dynamic_cast<const FStringExpr *>(e))
                {
                    writeU8(o, EX_FSTRING); writeSpan(o, p->span, p->line);
                    writeU32(o, static_cast<uint32_t>(p->parts.size()));
                    for (const auto &pt : p->parts)
                    {
                        writeU8(o, pt.isExpr ? 1 : 0);
                        writeStr(o, pt.text);
                        writeStr(o, pt.formatSpec);
                        if (!writeExpr(o, pt.expr.get())) return false;
                    }
                    return true;
                }
                if (auto *p = dynamic_cast<const BoolLiteral *>(e)) { writeU8(o, EX_BOOL); writeSpan(o, p->span, p->line); writeU8(o, p->value ? 1 : 0); return true; }
                if (auto *p = dynamic_cast<const NoneLiteral *>(e)) { writeU8(o, EX_NONE); writeSpan(o, p->span, p->line); return true; }
                if (auto *p = dynamic_cast<const Identifier *>(e)) { writeU8(o, EX_IDENT); writeSpan(o, p->span, p->line); writeStr(o, p->name); return true; }
                if (auto *p = dynamic_cast<const BinaryExpr *>(e)) { writeU8(o, EX_BIN); writeSpan(o, p->span, p->line); writeStr(o, p->op); return writeExpr(o, p->left.get()) && writeExpr(o, p->right.get()); }
                if (auto *p = dynamic_cast<const ChainedComparisonExpr *>(e)) { writeU8(o, EX_CHAINED_CMP); writeSpan(o, p->span, p->line); writeStrVec(o, p->ops); return writeExprVec(o, p->operands); }
                if (auto *p = dynamic_cast<const UnaryExpr *>(e)) { writeU8(o, EX_UNARY); writeSpan(o, p->span, p->line); writeStr(o, p->op); return writeExpr(o, p->operand.get()); }
                if (auto *p = dynamic_cast<const PostfixExpr *>(e)) { writeU8(o, EX_POSTFIX); writeSpan(o, p->span, p->line); writeStr(o, p->op); return writeExpr(o, p->operand.get()); }
                if (auto *p = dynamic_cast<const CallExpr *>(e))
                {
                    writeU8(o, EX_CALL); writeSpan(o, p->span, p->line); writeStr(o, p->callee); writeU8(o, p->isMethodCall ? 1 : 0);
                    return writeExpr(o, p->calleeExpr.get()) && writeExprVec(o, p->args);
                }
                if (auto *p = dynamic_cast<const IndexAccess *>(e)) { writeU8(o, EX_INDEX); writeSpan(o, p->span, p->line); return writeExpr(o, p->object.get()) && writeExpr(o, p->index.get()); }
                if (auto *p = dynamic_cast<const SliceExpr *>(e)) { writeU8(o, EX_SLICE); writeSpan(o, p->span, p->line); return writeExpr(o, p->object.get()) && writeExpr(o, p->start.get()) && writeExpr(o, p->end.get()) && writeExpr(o, p->step.get()); }
                if (auto *p = dynamic_cast<const MemberAccess *>(e)) { writeU8(o, EX_MEMBER); writeSpan(o, p->span, p->line); writeStr(o, p->member); return writeExpr(o, p->object.get()); }
                if (auto *p = dynamic_cast<const ListLiteral *>(e)) { writeU8(o, EX_LIST); writeSpan(o, p->span, p->line); return writeExprVec(o, p->elements); }
                if (auto *p = dynamic_cast<const TupleLiteral *>(e)) { writeU8(o, EX_TUPLE); writeSpan(o, p->span, p->line); return writeExprVec(o, p->elements); }
                if (auto *p = dynamic_cast<const SetLiteral *>(e)) { writeU8(o, EX_SET); writeSpan(o, p->span, p->line); return writeExprVec(o, p->elements); }
                if (auto *p = dynamic_cast<const FrozenSetLiteral *>(e)) { writeU8(o, EX_FROZEN_SET); writeSpan(o, p->span, p->line); return writeExprVec(o, p->elements); }
                if (auto *p = dynamic_cast<const MapLiteral *>(e))
                {
                    writeU8(o, EX_MAP); writeSpan(o, p->span, p->line);
                    writeU32(o, static_cast<uint32_t>(p->entries.size()));
                    for (const auto &kv : p->entries) if (!writeExpr(o, kv.first.get()) || !writeExpr(o, kv.second.get())) return false;
                    return true;
                }
                if (auto *p = dynamic_cast<const ListComprehension *>(e)) { writeU8(o, EX_LIST_COMP); writeSpan(o, p->span, p->line); return writeExpr(o, p->valueExpr.get()) && writeCompClauses(o, p->clauses); }
                if (auto *p = dynamic_cast<const SetComprehension *>(e)) { writeU8(o, EX_SET_COMP); writeSpan(o, p->span, p->line); return writeExpr(o, p->valueExpr.get()) && writeCompClauses(o, p->clauses); }
                if (auto *p = dynamic_cast<const MapComprehension *>(e)) { writeU8(o, EX_MAP_COMP); writeSpan(o, p->span, p->line); return writeExpr(o, p->keyExpr.get()) && writeExpr(o, p->valueExpr.get()) && writeCompClauses(o, p->clauses); }
                if (auto *p = dynamic_cast<const TernaryExpr *>(e)) { writeU8(o, EX_TERNARY); writeSpan(o, p->span, p->line); return writeExpr(o, p->value.get()) && writeExpr(o, p->condition.get()) && writeExpr(o, p->alternative.get()); }
                if (auto *p = dynamic_cast<const IfExpr *>(e))
                {
                    writeU8(o, EX_IF_EXPR); writeSpan(o, p->span, p->line);
                    writeU32(o, static_cast<uint32_t>(p->branches.size()));
                    for (const auto &b : p->branches) { writeI32(o, b.line); if (!writeExpr(o, b.condition.get()) || !writeExpr(o, b.value.get())) return false; }
                    return true;
                }
                if (auto *p = dynamic_cast<const LambdaExpr *>(e))
                {
                    writeU8(o, EX_LAMBDA); writeSpan(o, p->span, p->line); writeStrVec(o, p->params);
                    if (!writeExprVec(o, p->defaults)) return false;
                    return writeStmtVec(o, p->body) && writeExpr(o, p->singleExpr.get());
                }
                if (auto *p = dynamic_cast<const NamedArgExpr *>(e)) { writeU8(o, EX_NAMED_ARG); writeSpan(o, p->span, p->line); writeStr(o, p->name); return writeExpr(o, p->value.get()); }
                if (auto *p = dynamic_cast<const SpreadExpr *>(e)) { writeU8(o, EX_SPREAD); writeSpan(o, p->span, p->line); return writeExpr(o, p->operand.get()); }
                if (auto *p = dynamic_cast<const YieldExpr *>(e)) { writeU8(o, EX_YIELD); writeSpan(o, p->span, p->line); return writeExpr(o, p->value.get()); }
                if (auto *p = dynamic_cast<const AwaitExpr *>(e)) { writeU8(o, EX_AWAIT); writeSpan(o, p->span, p->line); return writeExpr(o, p->operand.get()); }
                if (auto *p = dynamic_cast<const ShellCmdExpr *>(e)) { writeU8(o, EX_SHELL_CMD); writeSpan(o, p->span, p->line); writeStr(o, p->command); return true; }
                if (auto *p = dynamic_cast<const ShellBlock *>(e))
                {
                    writeU8(o, EX_SHELL_BLOCK); writeSpan(o, p->span, p->line);
                    writeU8(o, static_cast<uint8_t>(p->mode));
                    writeU32(o, static_cast<uint32_t>(p->options.size()));
                    for (const auto &opt : p->options) { writeStr(o, opt.name); writeI32(o, opt.line); if (!writeExpr(o, opt.value.get())) return false; }
                    writeU32(o, static_cast<uint32_t>(p->segments.size()));
                    for (const auto &sg : p->segments) { writeU8(o, sg.isExpr ? 1 : 0); writeStr(o, sg.text); writeI32(o, sg.line); writeU8(o, static_cast<uint8_t>(sg.quoteContext)); }
                    return writeExprVec(o, p->interpolatedExprs);
                }
                if (auto *p = dynamic_cast<const ForExpr *>(e))
                {
                    writeU8(o, EX_FOR_EXPR); writeSpan(o, p->span, p->line); writeStrVec(o, p->varNames);
                    writeU8(o, p->hasRest ? 1 : 0); writeStr(o, p->restName);
                    return writeExprVec(o, p->iterables) && writeStmtVec(o, p->body) && writeExpr(o, p->defaultValue.get());
                }
                if (auto *p = dynamic_cast<const WhileExpr *>(e)) { writeU8(o, EX_WHILE_EXPR); writeSpan(o, p->span, p->line); return writeExpr(o, p->condition.get()) && writeStmtVec(o, p->body) && writeExpr(o, p->defaultValue.get()); }
                if (auto *p = dynamic_cast<const LoopExpr *>(e)) { writeU8(o, EX_LOOP_EXPR); writeSpan(o, p->span, p->line); return writeStmtVec(o, p->body) && writeExpr(o, p->defaultValue.get()); }
                if (auto *p = dynamic_cast<const InCaseExpr *>(e))
                {
                    writeU8(o, EX_INCASE_EXPR); writeSpan(o, p->span, p->line);
                    if (!writeExpr(o, p->subject.get())) return false;
                    writeU32(o, static_cast<uint32_t>(p->clauses.size()));
                    for (const auto &cl : p->clauses)
                    {
                        writeU8(o, static_cast<uint8_t>(cl.kind));
                        writeStr(o, cl.typeName); writeStr(o, cl.bindName); writeI32(o, cl.line);
                        if (!writeExprVec(o, cl.values) || !writeExpr(o, cl.guard.get()) || !writeExpr(o, cl.result.get())) return false;
                    }
                    return writeExpr(o, p->elseValue.get());
                }
                return false;
            }

            static ExprPtr readExpr(const std::string &b, size_t &p, uint32_t fileId, bool *ok = nullptr)
            {
                if (ok) *ok = true;
                uint8_t tag = 0;
                if (!readU8(b, p, tag)) { if (ok) *ok = false; return nullptr; }
                if (tag == 0) return nullptr;

                SourceSpan sp;
                if (!readSpan(b, p, fileId, sp)) { if (ok) *ok = false; return nullptr; }
                int ln = sp.line;

                switch (tag)
                {
                case EX_INT: { int64_t v = 0; if (!readI64(b, p, v)) break; auto e = std::make_unique<IntLiteral>(v, ln); e->span = sp; return e; }
                case EX_FLOAT: { double v = 0; if (!readF64(b, p, v)) break; auto e = std::make_unique<FloatLiteral>(v, ln); e->span = sp; return e; }
                case EX_NUM: { double v = 0; if (!readF64(b, p, v)) break; auto e = std::make_unique<NumberLiteral>(v, ln); e->span = sp; return e; }
                case EX_IMAG: { double v = 0; if (!readF64(b, p, v)) break; auto e = std::make_unique<ImaginaryLiteral>(v, ln); e->span = sp; return e; }
                case EX_STR: { std::string s; uint8_t r = 0, f = 0; if (!readStr(b, p, s) || !readU8(b, p, r) || !readU8(b, p, f)) break; auto e = std::make_unique<StringLiteral>(std::move(s), ln, r != 0, f != 0); e->span = sp; return e; }
                case EX_BYTES: { std::string s; if (!readStr(b, p, s)) break; auto e = std::make_unique<BytesLiteral>(std::move(s), ln); e->span = sp; return e; }
                case EX_FSTRING: {
                    uint32_t cnt = 0; if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) break;
                    std::vector<FStringPart> parts; parts.reserve(cnt); bool bad = false;
                    for (uint32_t i = 0; i < cnt; ++i)
                    {
                        FStringPart pt; uint8_t ie = 0; bool oke = false;
                        if (!readU8(b, p, ie) || !readStr(b, p, pt.text) || !readStr(b, p, pt.formatSpec)) { bad = true; break; }
                        pt.isExpr = (ie != 0); pt.expr = readExpr(b, p, fileId, &oke);
                        if (!oke) { bad = true; break; }
                        parts.push_back(std::move(pt));
                    }
                    if (bad) break;
                    auto e = std::make_unique<FStringExpr>(std::move(parts), ln); e->span = sp; return e;
                }
                case EX_BOOL: { uint8_t v = 0; if (!readU8(b, p, v)) break; auto e = std::make_unique<BoolLiteral>(v != 0, ln); e->span = sp; return e; }
                case EX_NONE: { auto e = std::make_unique<NoneLiteral>(ln); e->span = sp; return e; }
                case EX_IDENT: { std::string n; if (!readStr(b, p, n)) break; auto e = std::make_unique<Identifier>(std::move(n), ln); e->span = sp; return e; }
                case EX_BIN: {
                    std::string op; if (!readStr(b, p, op)) break;
                    bool ok1 = false, ok2 = false;
                    auto l = readExpr(b, p, fileId, &ok1); auto r = readExpr(b, p, fileId, &ok2);
                    if (!ok1 || !ok2 || !l || !r) break;
                    auto e = std::make_unique<BinaryExpr>(std::move(l), std::move(op), std::move(r), ln); e->span = sp; return e;
                }
                case EX_CHAINED_CMP: {
                    std::vector<std::string> ops; std::vector<ExprPtr> opds;
                    if (!readStrVec(b, p, ops) || !readExprVec(b, p, fileId, opds)) break;
                    auto e = std::make_unique<ChainedComparisonExpr>(std::move(opds), std::move(ops), ln); e->span = sp; return e;
                }
                case EX_UNARY: {
                    std::string op; if (!readStr(b, p, op)) break;
                    bool ok1 = false; auto o = readExpr(b, p, fileId, &ok1);
                    if (!ok1 || !o) break;
                    auto e = std::make_unique<UnaryExpr>(std::move(op), std::move(o), ln); e->span = sp; return e;
                }
                case EX_POSTFIX: {
                    std::string op; if (!readStr(b, p, op)) break;
                    bool ok1 = false; auto o = readExpr(b, p, fileId, &ok1);
                    if (!ok1 || !o) break;
                    auto e = std::make_unique<PostfixExpr>(std::move(op), std::move(o), ln); e->span = sp; return e;
                }
                case EX_CALL: {
                    std::string callee; uint8_t isM = 0;
                    if (!readStr(b, p, callee) || !readU8(b, p, isM)) break;
                    bool okc = false; auto ce = readExpr(b, p, fileId, &okc);
                    std::vector<ExprPtr> args;
                    if (!okc || !readExprVec(b, p, fileId, args)) break;
                    auto e = ce ? std::make_unique<CallExpr>(std::move(ce), std::move(args), ln)
                                : std::make_unique<CallExpr>(std::move(callee), std::move(args), ln);
                    e->isMethodCall = (isM != 0); e->span = sp; return e;
                }
                case EX_INDEX: {
                    bool ok1 = false, ok2 = false; auto o = readExpr(b, p, fileId, &ok1); auto idx = readExpr(b, p, fileId, &ok2);
                    if (!ok1 || !ok2 || !o || !idx) break;
                    auto e = std::make_unique<IndexAccess>(std::move(o), std::move(idx), ln); e->span = sp; return e;
                }
                case EX_SLICE: {
                    bool ok0 = false, ok1 = false, ok2 = false, ok3 = false;
                    auto o = readExpr(b, p, fileId, &ok0); auto s = readExpr(b, p, fileId, &ok1);
                    auto ed = readExpr(b, p, fileId, &ok2); auto st = readExpr(b, p, fileId, &ok3);
                    if (!ok0 || !ok1 || !ok2 || !ok3 || !o) break;
                    auto e = std::make_unique<SliceExpr>(std::move(o), std::move(s), std::move(ed), std::move(st), ln); e->span = sp; return e;
                }
                case EX_MEMBER: {
                    std::string m; if (!readStr(b, p, m)) break;
                    bool ok1 = false; auto o = readExpr(b, p, fileId, &ok1);
                    if (!ok1 || !o) break;
                    auto e = std::make_unique<MemberAccess>(std::move(o), std::move(m), ln); e->span = sp; return e;
                }
                case EX_LIST: { std::vector<ExprPtr> els; if (!readExprVec(b, p, fileId, els)) break; auto e = std::make_unique<ListLiteral>(std::move(els), ln); e->span = sp; return e; }
                case EX_TUPLE: { std::vector<ExprPtr> els; if (!readExprVec(b, p, fileId, els)) break; auto e = std::make_unique<TupleLiteral>(std::move(els), ln); e->span = sp; return e; }
                case EX_SET: { std::vector<ExprPtr> els; if (!readExprVec(b, p, fileId, els)) break; auto e = std::make_unique<SetLiteral>(std::move(els), ln); e->span = sp; return e; }
                case EX_FROZEN_SET: { std::vector<ExprPtr> els; if (!readExprVec(b, p, fileId, els)) break; auto e = std::make_unique<FrozenSetLiteral>(std::move(els), ln); e->span = sp; return e; }
                case EX_MAP: {
                    uint32_t cnt = 0; if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) break;
                    std::vector<std::pair<ExprPtr, ExprPtr>> entries; entries.reserve(cnt); bool bad = false;
                    for (uint32_t i = 0; i < cnt; ++i)
                    {
                        bool ok1 = false, ok2 = false; auto k = readExpr(b, p, fileId, &ok1); auto v = readExpr(b, p, fileId, &ok2);
                        if (!ok1 || !ok2 || !k || !v) { bad = true; break; }
                        entries.emplace_back(std::move(k), std::move(v));
                    }
                    if (bad) break;
                    auto e = std::make_unique<MapLiteral>(std::move(entries), ln); e->span = sp; return e;
                }
                case EX_LIST_COMP: {
                    bool ok1 = false; auto v = readExpr(b, p, fileId, &ok1); std::vector<CompClause> cls;
                    if (!ok1 || !v || !readCompClauses(b, p, fileId, cls)) break;
                    auto e = std::make_unique<ListComprehension>(std::move(v), std::move(cls), ln); e->span = sp; return e;
                }
                case EX_SET_COMP: {
                    bool ok1 = false; auto v = readExpr(b, p, fileId, &ok1); std::vector<CompClause> cls;
                    if (!ok1 || !v || !readCompClauses(b, p, fileId, cls)) break;
                    auto e = std::make_unique<SetComprehension>(std::move(v), std::move(cls), ln); e->span = sp; return e;
                }
                case EX_MAP_COMP: {
                    bool ok1 = false, ok2 = false; auto k = readExpr(b, p, fileId, &ok1); auto v = readExpr(b, p, fileId, &ok2); std::vector<CompClause> cls;
                    if (!ok1 || !ok2 || !k || !v || !readCompClauses(b, p, fileId, cls)) break;
                    auto e = std::make_unique<MapComprehension>(std::move(k), std::move(v), std::move(cls), ln); e->span = sp; return e;
                }
                case EX_TERNARY: {
                    bool ok1 = false, ok2 = false, ok3 = false;
                    auto v = readExpr(b, p, fileId, &ok1); auto c = readExpr(b, p, fileId, &ok2); auto a = readExpr(b, p, fileId, &ok3);
                    if (!ok1 || !ok2 || !ok3 || !v || !c || !a) break;
                    auto e = std::make_unique<TernaryExpr>(std::move(v), std::move(c), std::move(a), ln); e->span = sp; return e;
                }
                case EX_IF_EXPR: {
                    uint32_t cnt = 0; if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) break;
                    std::vector<IfExprBranch> brs; brs.reserve(cnt); bool bad = false;
                    for (uint32_t i = 0; i < cnt; ++i)
                    {
                        IfExprBranch br; int32_t bln = 0; bool okc = false, okv = false;
                        if (!readI32(b, p, bln)) { bad = true; break; }
                        br.line = bln; br.condition = readExpr(b, p, fileId, &okc); br.value = readExpr(b, p, fileId, &okv);
                        if (!okc || !okv || !br.value) { bad = true; break; }
                        brs.push_back(std::move(br));
                    }
                    if (bad) break;
                    auto e = std::make_unique<IfExpr>(std::move(brs), ln); e->span = sp; return e;
                }
                case EX_LAMBDA: {
                    std::vector<std::string> params; std::vector<ExprPtr> defs; std::vector<StmtPtr> body; bool oks = false;
                    if (!readStrVec(b, p, params) || !readExprVec(b, p, fileId, defs, /*allowNull=*/true) ||
                        !readStmtVec(b, p, fileId, body)) break;
                    auto se = readExpr(b, p, fileId, &oks);
                    if (!oks) break;
                    auto e = std::make_unique<LambdaExpr>(std::move(params), std::move(body), std::move(se), ln);
                    e->defaults = std::move(defs); e->span = sp; return e;
                }
                case EX_NAMED_ARG: { std::string n; if (!readStr(b, p, n)) break; bool ok1 = false; auto v = readExpr(b, p, fileId, &ok1); if (!ok1 || !v) break; auto e = std::make_unique<NamedArgExpr>(std::move(n), std::move(v), ln); e->span = sp; return e; }
                case EX_SPREAD: { bool ok1 = false; auto o = readExpr(b, p, fileId, &ok1); if (!ok1 || !o) break; auto e = std::make_unique<SpreadExpr>(std::move(o), ln); e->span = sp; return e; }
                case EX_YIELD: { bool ok1 = false; auto v = readExpr(b, p, fileId, &ok1); if (!ok1) break; auto e = std::make_unique<YieldExpr>(std::move(v), ln); e->span = sp; return e; }
                case EX_AWAIT: { bool ok1 = false; auto o = readExpr(b, p, fileId, &ok1); if (!ok1 || !o) break; auto e = std::make_unique<AwaitExpr>(std::move(o), ln); e->span = sp; return e; }
                case EX_SHELL_CMD: { std::string cmd; if (!readStr(b, p, cmd)) break; auto e = std::make_unique<ShellCmdExpr>(std::move(cmd), ln); e->span = sp; return e; }
                case EX_SHELL_BLOCK: {
                    uint8_t mode = 0; uint32_t oc = 0, sc = 0;
                    if (!readU8(b, p, mode) || !readU32(b, p, oc) || !canAllocCount(b, p, oc)) break;
                    auto sb = std::make_unique<ShellBlock>(static_cast<ShellBlockMode>(mode), ln); sb->span = sp;
                    bool bad = false; sb->options.reserve(oc);
                    for (uint32_t i = 0; i < oc; ++i)
                    {
                        ShellOption opt; int32_t oln = 0; bool okv = false;
                        if (!readStr(b, p, opt.name) || !readI32(b, p, oln)) { bad = true; break; }
                        opt.line = oln; opt.value = readExpr(b, p, fileId, &okv);
                        if (!okv || !opt.value) { bad = true; break; }
                        sb->options.push_back(std::move(opt));
                    }
                    if (bad || !readU32(b, p, sc) || !canAllocCount(b, p, sc)) break;
                    sb->segments.reserve(sc);
                    for (uint32_t i = 0; i < sc; ++i)
                    {
                        ShellSegment sg; uint8_t ie = 0, qc = 0; int32_t sln = 0;
                        if (!readU8(b, p, ie) || !readStr(b, p, sg.text) || !readI32(b, p, sln) || !readU8(b, p, qc)) { bad = true; break; }
                        sg.isExpr = (ie != 0); sg.line = sln; sg.quoteContext = static_cast<ShellQuoteContext>(qc);
                        sb->segments.push_back(std::move(sg));
                    }
                    if (bad || !readExprVec(b, p, fileId, sb->interpolatedExprs)) break;
                    return sb;
                }
                case EX_FOR_EXPR: {
                    std::vector<std::string> vars; uint8_t hr = 0; std::string rn;
                    std::vector<ExprPtr> iters; std::vector<StmtPtr> body; bool okd = false;
                    if (!readStrVec(b, p, vars) || !readU8(b, p, hr) || !readStr(b, p, rn) ||
                        !readExprVec(b, p, fileId, iters) || !readStmtVec(b, p, fileId, body)) break;
                    auto dv = readExpr(b, p, fileId, &okd); if (!okd) break;
                    auto e = std::make_unique<ForExpr>(std::move(vars), std::move(iters), std::move(body), std::move(dv), hr != 0, std::move(rn), ln);
                    e->span = sp; return e;
                }
                case EX_WHILE_EXPR: {
                    bool okc = false, okd = false; auto c = readExpr(b, p, fileId, &okc); std::vector<StmtPtr> body;
                    if (!okc || !c || !readStmtVec(b, p, fileId, body)) break;
                    auto dv = readExpr(b, p, fileId, &okd); if (!okd) break;
                    auto e = std::make_unique<WhileExpr>(std::move(c), std::move(body), std::move(dv), ln); e->span = sp; return e;
                }
                case EX_LOOP_EXPR: {
                    std::vector<StmtPtr> body; bool okd = false;
                    if (!readStmtVec(b, p, fileId, body)) break;
                    auto dv = readExpr(b, p, fileId, &okd); if (!okd) break;
                    auto e = std::make_unique<LoopExpr>(std::move(body), std::move(dv), ln); e->span = sp; return e;
                }
                case EX_INCASE_EXPR: {
                    bool oks = false, oke = false; auto subj = readExpr(b, p, fileId, &oks);
                    uint32_t cnt = 0; if (!oks || !subj || !readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) break;
                    std::vector<InCaseExprClause> cls; cls.reserve(cnt); bool bad = false;
                    for (uint32_t i = 0; i < cnt; ++i)
                    {
                        InCaseExprClause cl; uint8_t kd = 0; int32_t cln = 0; bool okg = false, okr = false;
                        if (!readU8(b, p, kd) || !readStr(b, p, cl.typeName) || !readStr(b, p, cl.bindName) || !readI32(b, p, cln) ||
                            !readExprVec(b, p, fileId, cl.values)) { bad = true; break; }
                        cl.kind = static_cast<ClauseKind>(kd); cl.line = cln;
                        cl.guard = readExpr(b, p, fileId, &okg); cl.result = readExpr(b, p, fileId, &okr);
                        if (!okg || !okr || !cl.result) { bad = true; break; }
                        cls.push_back(std::move(cl));
                    }
                    if (bad) break;
                    auto ev = readExpr(b, p, fileId, &oke); if (!oke || !ev) break;
                    auto e = std::make_unique<InCaseExpr>(std::move(subj), std::move(cls), std::move(ev), ln); e->span = sp; return e;
                }
                default: break;
                }
                if (ok) *ok = false;
                return nullptr;
            }

            static bool writeStmtVec(std::ostream &o, const std::vector<StmtPtr> &v)
            {
                writeU32(o, static_cast<uint32_t>(v.size()));
                for (const auto &s : v) if (!writeStmt(o, s.get())) return false;
                return true;
            }

            static bool readStmtVec(const std::string &b, size_t &p, uint32_t fileId, std::vector<StmtPtr> &v)
            {
                uint32_t cnt = 0;
                if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) return false;
                v.reserve(cnt);
                for (uint32_t i = 0; i < cnt; ++i)
                {
                    auto s = readStmt(b, p, fileId);
                    if (!s) return false;
                    v.push_back(std::move(s));
                }
                return true;
            }

            static bool writeFnPayload(std::ostream &o, const FnDef *p)
            {
                writeStr(o, p->name);
                writeStrVec(o, p->params);
                writeU32(o, static_cast<uint32_t>(p->defaults.size()));
                for (const auto &d : p->defaults) if (!writeExpr(o, d.get())) return false;
                writeStrVec(o, p->paramTypes);
                writeStr(o, p->returnType);
                writeU8(o, p->isVariadic ? 1 : 0);
                writeStr(o, p->variadicName);
                writeU8(o, p->isAsync ? 1 : 0);
                writeU8(o, p->isStatic ? 1 : 0);
                writeU8(o, p->isAbstract ? 1 : 0);
                writeU8(o, static_cast<uint8_t>(p->access));
                return writeStmtVec(o, p->body);
            }

            static std::unique_ptr<FnDef> readFnPayload(const std::string &b, size_t &p, uint32_t fileId, int ln, const SourceSpan &sp)
            {
                std::string name, retType, vname;
                std::vector<std::string> params, ptypes;
                uint32_t dcnt = 0; uint8_t isVar = 0, isAs = 0, isSt = 0, isAb = 0, acc = 0;
                if (!readStr(b, p, name) || !readStrVec(b, p, params) ||
                    !readU32(b, p, dcnt) || !canAllocCount(b, p, dcnt)) return nullptr;
                std::vector<ExprPtr> defs; defs.reserve(dcnt);
                for (uint32_t i = 0; i < dcnt; ++i) { bool ok = false; auto d = readExpr(b, p, fileId, &ok); if (!ok) return nullptr; defs.push_back(std::move(d)); }
                if (!readStrVec(b, p, ptypes) || !readStr(b, p, retType) || !readU8(b, p, isVar) ||
                    !readStr(b, p, vname) || !readU8(b, p, isAs) || !readU8(b, p, isSt) ||
                    !readU8(b, p, isAb) || !readU8(b, p, acc)) return nullptr;
                std::vector<StmtPtr> body;
                if (!readStmtVec(b, p, fileId, body)) return nullptr;
                auto fn = std::make_unique<FnDef>(std::move(name), std::move(params), std::move(body), ln);
                fn->defaults = std::move(defs); fn->paramTypes = std::move(ptypes); fn->returnType = std::move(retType);
                fn->isVariadic = (isVar != 0); fn->variadicName = std::move(vname); fn->isAsync = (isAs != 0);
                fn->isStatic = (isSt != 0); fn->isAbstract = (isAb != 0); fn->access = static_cast<AccessLevel>(acc);
                fn->span = sp; return fn;
            }

            static bool writeStructFields(std::ostream &o, const std::vector<StructFieldDef> &fields)
            {
                writeU32(o, static_cast<uint32_t>(fields.size()));
                for (const auto &f : fields)
                {
                    writeStr(o, f.name); writeI32(o, f.line);
                    writeU8(o, static_cast<uint8_t>(f.access)); writeU8(o, f.isStatic ? 1 : 0);
                    if (!writeExpr(o, f.defaultValue.get())) return false;
                }
                return true;
            }
            static bool readStructFields(const std::string &b, size_t &p, uint32_t fileId, std::vector<StructFieldDef> &fields)
            {
                uint32_t cnt = 0; if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) return false;
                fields.reserve(cnt);
                for (uint32_t i = 0; i < cnt; ++i)
                {
                    StructFieldDef f; int32_t fln = 0; uint8_t acc = 0, st = 0; bool okv = false;
                    if (!readStr(b, p, f.name) || !readI32(b, p, fln) || !readU8(b, p, acc) || !readU8(b, p, st)) return false;
                    f.line = fln; f.access = static_cast<AccessLevel>(acc); f.isStatic = (st != 0);
                    f.defaultValue = readExpr(b, p, fileId, &okv);
                    if (!okv) return false;
                    fields.push_back(std::move(f));
                }
                return true;
            }

            static bool writeStmt(std::ostream &o, const Stmt *s)
            {
                if (!s) return false;
                if (auto *p = dynamic_cast<const ExprStmt *>(s)) { writeU8(o, ST_EXPR); writeSpan(o, p->span, p->line); return writeExpr(o, p->expr.get()); }
                if (auto *p = dynamic_cast<const Assignment *>(s)) { writeU8(o, ST_ASSIGN); writeSpan(o, p->span, p->line); writeStr(o, p->name); return writeExpr(o, p->value.get()); }
                if (auto *p = dynamic_cast<const ImmutableBinding *>(s)) { writeU8(o, ST_IMMUTABLE); writeSpan(o, p->span, p->line); writeStr(o, p->name); return writeExpr(o, p->value.get()); }
                if (auto *p = dynamic_cast<const IfStmt *>(s))
                {
                    writeU8(o, ST_IF); writeSpan(o, p->span, p->line);
                    if (!writeExpr(o, p->condition.get()) || !writeStmtVec(o, p->body)) return false;
                    writeU32(o, static_cast<uint32_t>(p->elifs.size()));
                    for (const auto &ec : p->elifs) { writeI64(o, ec.line); if (!writeExpr(o, ec.condition.get()) || !writeStmtVec(o, ec.body)) return false; }
                    return writeStmtVec(o, p->elseBody);
                }
                if (auto *p = dynamic_cast<const ForStmt *>(s))
                {
                    writeU8(o, ST_FOR); writeSpan(o, p->span, p->line); writeStrVec(o, p->varNames);
                    writeU8(o, p->hasRest ? 1 : 0); writeStr(o, p->restName);
                    return writeExprVec(o, p->iterables) && writeStmtVec(o, p->body);
                }
                if (auto *p = dynamic_cast<const WhileStmt *>(s)) { writeU8(o, ST_WHILE); writeSpan(o, p->span, p->line); return writeExpr(o, p->condition.get()) && writeStmtVec(o, p->body); }
                if (auto *p = dynamic_cast<const DoWhileStmt *>(s)) { writeU8(o, ST_DOWHILE); writeSpan(o, p->span, p->line); return writeStmtVec(o, p->body) && writeExpr(o, p->condition.get()); }
                if (auto *p = dynamic_cast<const LoopStmt *>(s))
                {
                    writeU8(o, ST_LOOP); writeSpan(o, p->span, p->line);
                    writeU8(o, p->safeLoop ? 1 : 0); writeI64(o, p->maxIterations);
                    return writeStmtVec(o, p->body);
                }
                if (auto *p = dynamic_cast<const FnDef *>(s)) { writeU8(o, ST_FN); writeSpan(o, p->span, p->line); return writeFnPayload(o, p); }
                if (auto *p = dynamic_cast<const GiveStmt *>(s)) { writeU8(o, ST_GIVE); writeSpan(o, p->span, p->line); return writeExpr(o, p->value.get()); }
                if (auto *p = dynamic_cast<const BreakStmt *>(s)) { writeU8(o, ST_BREAK); writeSpan(o, p->span, p->line); return writeExpr(o, p->value.get()); }
                if (auto *p = dynamic_cast<const ContinueStmt *>(s)) { writeU8(o, ST_CONTINUE); writeSpan(o, p->span, p->line); return true; }
                if (auto *p = dynamic_cast<const TryCatchStmt *>(s))
                {
                    writeU8(o, ST_TRYCATCH); writeSpan(o, p->span, p->line);
                    if (!writeStmtVec(o, p->tryBody)) return false;
                    writeU32(o, static_cast<uint32_t>(p->catchClauses.size()));
                    for (const auto &cc : p->catchClauses) { writeStr(o, cc.varName); writeStrVec(o, cc.errorTypes); if (!writeStmtVec(o, cc.body)) return false; }
                    return writeStmtVec(o, p->finallyBody);
                }
                if (auto *p = dynamic_cast<const ThrowStmt *>(s)) { writeU8(o, ST_THROW); writeSpan(o, p->span, p->line); return writeExpr(o, p->value.get()); }
                if (auto *p = dynamic_cast<const InCaseStmt *>(s))
                {
                    writeU8(o, ST_INCASE); writeSpan(o, p->span, p->line);
                    if (!writeExpr(o, p->subject.get())) return false;
                    writeU32(o, static_cast<uint32_t>(p->clauses.size()));
                    for (const auto &cl : p->clauses)
                    {
                        writeU8(o, static_cast<uint8_t>(cl.kind));
                        writeStr(o, cl.typeName); writeStr(o, cl.bindName); writeI32(o, cl.line);
                        if (!writeExprVec(o, cl.values) || !writeExpr(o, cl.guard.get()) || !writeStmtVec(o, cl.body)) return false;
                    }
                    return writeStmtVec(o, p->elseBody);
                }
                if (auto *p = dynamic_cast<const DestructuringAssignment *>(s))
                {
                    writeU8(o, ST_DESTRUCT); writeSpan(o, p->span, p->line);
                    writeStrVec(o, p->names);
                    return writeDestructPattern(o, p->pattern.get()) && writeExpr(o, p->value.get());
                }
                if (auto *p = dynamic_cast<const EnumDef *>(s))
                {
                    writeU8(o, ST_ENUM); writeSpan(o, p->span, p->line);
                    writeStr(o, p->name); writeStrVec(o, p->members);
                    writeU32(o, static_cast<uint32_t>(p->memberValues.size()));
                    for (const auto &mv : p->memberValues) if (!writeExpr(o, mv.get())) return false;
                    return true;
                }
                if (auto *p = dynamic_cast<const StructDef *>(s))
                {
                    writeU8(o, ST_STRUCT); writeSpan(o, p->span, p->line); writeStr(o, p->name);
                    if (!writeStructFields(o, p->fields)) return false;
                    writeU32(o, static_cast<uint32_t>(p->methods.size()));
                    for (const auto &m : p->methods) { writeSpan(o, m->span, m->line); if (!writeFnPayload(o, m.get())) return false; }
                    return true;
                }
                if (auto *p = dynamic_cast<const InterfaceDef *>(s))
                {
                    writeU8(o, ST_INTERFACE); writeSpan(o, p->span, p->line); writeStr(o, p->name);
                    writeU32(o, static_cast<uint32_t>(p->methodSigs.size()));
                    for (const auto &ms : p->methodSigs) { writeStr(o, ms.name); writeI32(o, ms.paramCount); writeI32(o, ms.line); }
                    return true;
                }
                if (auto *p = dynamic_cast<const ClassDef *>(s))
                {
                    writeU8(o, ST_CLASS); writeSpan(o, p->span, p->line); writeStr(o, p->name);
                    writeStrVec(o, p->parents); writeStrVec(o, p->mixins); writeStrVec(o, p->interfaces);
                    writeU8(o, p->isAbstract ? 1 : 0); writeU8(o, p->isMixin ? 1 : 0);
                    if (!writeStructFields(o, p->fields)) return false;
                    writeU32(o, static_cast<uint32_t>(p->methods.size()));
                    for (const auto &m : p->methods) { writeSpan(o, m->span, m->line); if (!writeFnPayload(o, m.get())) return false; }
                    writeU32(o, static_cast<uint32_t>(p->properties.size()));
                    for (const auto &pr : p->properties)
                    {
                        writeStr(o, pr.name); writeI32(o, pr.line); writeU8(o, static_cast<uint8_t>(pr.access));
                        writeU8(o, pr.getter ? 1 : 0);
                        if (pr.getter) { writeSpan(o, pr.getter->span, pr.getter->line); if (!writeFnPayload(o, pr.getter.get())) return false; }
                        writeU8(o, pr.setter ? 1 : 0);
                        if (pr.setter) { writeSpan(o, pr.setter->span, pr.setter->line); if (!writeFnPayload(o, pr.setter.get())) return false; }
                    }
                    return true;
                }
                if (auto *p = dynamic_cast<const MemberAssignment *>(s))
                {
                    writeU8(o, ST_MEM_ASSIGN); writeSpan(o, p->span, p->line);
                    writeStr(o, p->member); writeStr(o, p->augmentedOp);
                    return writeExpr(o, p->object.get()) && writeExpr(o, p->value.get());
                }
                if (auto *p = dynamic_cast<const IndexAssignment *>(s))
                {
                    writeU8(o, ST_IDX_ASSIGN); writeSpan(o, p->span, p->line);
                    writeStr(o, p->augmentedOp);
                    return writeExpr(o, p->object.get()) && writeExpr(o, p->index.get()) && writeExpr(o, p->value.get());
                }
                if (auto *p = dynamic_cast<const DecoratedFnDef *>(s))
                {
                    writeU8(o, ST_DEC_FN); writeSpan(o, p->span, p->line);
                    writeStrVec(o, p->decorators);
                    writeSpan(o, p->fnDef->span, p->fnDef->line);
                    return writeFnPayload(o, p->fnDef.get());
                }
                if (auto *p = dynamic_cast<const DecoratedClassDef *>(s))
                {
                    writeU8(o, ST_DEC_CLASS); writeSpan(o, p->span, p->line);
                    writeStrVec(o, p->decorators);
                    return writeStmt(o, p->classDef.get());
                }
                if (auto *p = dynamic_cast<const LetStmt *>(s))
                {
                    writeU8(o, ST_LET); writeSpan(o, p->span, p->line);
                    writeU32(o, static_cast<uint32_t>(p->bindings.size()));
                    for (const auto &b : p->bindings) { writeStr(o, b.name); writeI32(o, b.line); if (!writeExpr(o, b.expr.get())) return false; }
                    return writeStmtVec(o, p->body);
                }
                if (auto *p = dynamic_cast<const ModuleDef *>(s))
                {
                    writeU8(o, ST_MODULE); writeSpan(o, p->span, p->line); writeStr(o, p->name);
                    writeU8(o, p->isExported ? 1 : 0);
                    writeStrVec(o, p->requires_);
                    writeU32(o, static_cast<uint32_t>(p->requiresItems.size()));
                    for (const auto &ri : p->requiresItems) { writeStrVec(o, ri.first); writeStrVec(o, ri.second); }
                    return writeStmtVec(o, p->body);
                }
                if (auto *p = dynamic_cast<const ExportDecl *>(s)) { writeU8(o, ST_EXPORT); writeSpan(o, p->span, p->line); return writeStmt(o, p->declaration.get()); }
                if (auto *p = dynamic_cast<const BringStmt *>(s))
                {
                    writeU8(o, ST_BRING); writeSpan(o, p->span, p->line);
                    writeStrVec(o, p->aliases); writeStr(o, p->fromDir); writeU8(o, p->isEager ? 1 : 0);
                    writeU32(o, static_cast<uint32_t>(p->parts.size()));
                    for (const auto &bp : p->parts)
                    {
                        writeU8(o, bp.bringAll ? 1 : 0); writeStrVec(o, bp.items); writeStrVec(o, bp.modulePath);
                        writeU8(o, bp.hasModulePath ? 1 : 0); writeStr(o, bp.filePath);
                    }
                    return true;
                }
                if (auto *p = dynamic_cast<const DebugToggleStmt *>(s)) { writeU8(o, ST_DBG_TOGGLE); writeSpan(o, p->span, p->line); writeU8(o, p->enable ? 1 : 0); return true; }
                if (auto *p = dynamic_cast<const DebugSampleStmt *>(s)) { writeU8(o, ST_DBG_SAMPLE); writeSpan(o, p->span, p->line); writeI32(o, p->sampleSize); return true; }
                if (auto *p = dynamic_cast<const BreakpointStmt *>(s))
                {
                    writeU8(o, ST_BREAKPOINT); writeSpan(o, p->span, p->line);
                    writeStr(o, p->name); writeU8(o, p->isPause ? 1 : 0); writeI32(o, p->pauseSeconds);
                    return writeExpr(o, p->condition.get());
                }
                if (auto *p = dynamic_cast<const WatchStmt *>(s)) { writeU8(o, ST_WATCH); writeSpan(o, p->span, p->line); writeStr(o, p->expression); return writeExpr(o, p->parsed.get()); }
                if (auto *p = dynamic_cast<const CheckpointStmt *>(s)) { writeU8(o, ST_CHECKPOINT); writeSpan(o, p->span, p->line); writeStr(o, p->name); return true; }
                if (auto *p = dynamic_cast<const TrackStmt *>(s))
                {
                    writeU8(o, ST_TRACK); writeSpan(o, p->span, p->line);
                    writeStrVec(o, p->vars); writeStrVec(o, p->fns); writeStrVec(o, p->classes);
                    writeStrVec(o, p->objs); writeStrVec(o, p->categories); writeU8(o, p->isNotrack ? 1 : 0);
                    return true;
                }
                if (auto *p = dynamic_cast<const ProfileStmt *>(s)) { writeU8(o, ST_PROFILE); writeSpan(o, p->span, p->line); writeStr(o, p->targetFn); return true; }
                if (auto *p = dynamic_cast<const LogStmt *>(s)) { writeU8(o, ST_LOG); writeSpan(o, p->span, p->line); writeStr(o, p->message); return writeExpr(o, p->condition.get()); }
                return false;
            }

            static StmtPtr readStmt(const std::string &b, size_t &p, uint32_t fileId)
            {
                uint8_t tag = 0;
                if (!readU8(b, p, tag)) return nullptr;
                SourceSpan sp;
                if (!readSpan(b, p, fileId, sp)) return nullptr;
                int ln = sp.line;

                switch (tag)
                {
                case ST_EXPR: { bool ok = false; auto e = readExpr(b, p, fileId, &ok); if (!ok || !e) return nullptr; auto s = std::make_unique<ExprStmt>(std::move(e), ln); s->span = sp; return s; }
                case ST_ASSIGN: { std::string n; if (!readStr(b, p, n)) return nullptr; bool ok = false; auto v = readExpr(b, p, fileId, &ok); if (!ok || !v) return nullptr; auto s = std::make_unique<Assignment>(std::move(n), std::move(v), ln); s->span = sp; return s; }
                case ST_IMMUTABLE: { std::string n; if (!readStr(b, p, n)) return nullptr; bool ok = false; auto v = readExpr(b, p, fileId, &ok); if (!ok || !v) return nullptr; auto s = std::make_unique<ImmutableBinding>(std::move(n), std::move(v), ln); s->span = sp; return s; }
                case ST_IF: {
                    bool ok = false; auto cond = readExpr(b, p, fileId, &ok);
                    std::vector<StmtPtr> body, elseBody;
                    if (!ok || !cond || !readStmtVec(b, p, fileId, body)) return nullptr;
                    uint32_t ecnt = 0; if (!readU32(b, p, ecnt) || !canAllocCount(b, p, ecnt)) return nullptr;
                    std::vector<ElifClause> elifs; elifs.reserve(ecnt);
                    for (uint32_t i = 0; i < ecnt; ++i)
                    {
                        ElifClause ec; int64_t eln = 0; bool okc = false;
                        if (!readI64(b, p, eln)) return nullptr;
                        ec.line = static_cast<int>(eln); ec.condition = readExpr(b, p, fileId, &okc);
                        if (!okc || !ec.condition || !readStmtVec(b, p, fileId, ec.body)) return nullptr;
                        elifs.push_back(std::move(ec));
                    }
                    if (!readStmtVec(b, p, fileId, elseBody)) return nullptr;
                    auto s = std::make_unique<IfStmt>(std::move(cond), std::move(body), std::move(elifs), std::move(elseBody), ln); s->span = sp; return s;
                }
                case ST_FOR: {
                    std::vector<std::string> vars; uint8_t hr = 0; std::string rn;
                    std::vector<ExprPtr> iters; std::vector<StmtPtr> body;
                    if (!readStrVec(b, p, vars) || !readU8(b, p, hr) || !readStr(b, p, rn) ||
                        !readExprVec(b, p, fileId, iters) || !readStmtVec(b, p, fileId, body)) return nullptr;
                    auto s = std::make_unique<ForStmt>(std::move(vars), std::move(iters), std::move(body), hr != 0, std::move(rn), ln); s->span = sp; return s;
                }
                case ST_WHILE: { bool ok = false; auto cond = readExpr(b, p, fileId, &ok); std::vector<StmtPtr> body; if (!ok || !cond || !readStmtVec(b, p, fileId, body)) return nullptr; auto s = std::make_unique<WhileStmt>(std::move(cond), std::move(body), ln); s->span = sp; return s; }
                case ST_DOWHILE: { std::vector<StmtPtr> body; bool ok = false; if (!readStmtVec(b, p, fileId, body)) return nullptr; auto cond = readExpr(b, p, fileId, &ok); if (!ok || !cond) return nullptr; auto s = std::make_unique<DoWhileStmt>(std::move(body), std::move(cond), ln); s->span = sp; return s; }
                case ST_LOOP: {
                    uint8_t sl = 0; int64_t mi = -1; std::vector<StmtPtr> body;
                    if (!readU8(b, p, sl) || !readI64(b, p, mi) || !readStmtVec(b, p, fileId, body)) return nullptr;
                    auto s = std::make_unique<LoopStmt>(std::move(body), sl != 0, ln); s->maxIterations = mi; s->span = sp; return s;
                }
                case ST_FN: return readFnPayload(b, p, fileId, ln, sp);
                case ST_GIVE: { bool ok = false; auto v = readExpr(b, p, fileId, &ok); if (!ok) return nullptr; auto s = std::make_unique<GiveStmt>(std::move(v), ln); s->span = sp; return s; }
                case ST_BREAK: { bool ok = false; auto v = readExpr(b, p, fileId, &ok); if (!ok) return nullptr; auto s = std::make_unique<BreakStmt>(std::move(v), ln); s->span = sp; return s; }
                case ST_CONTINUE: { auto s = std::make_unique<ContinueStmt>(ln); s->span = sp; return s; }
                case ST_TRYCATCH: {
                    std::vector<StmtPtr> tryB, finB; uint32_t ccnt = 0;
                    if (!readStmtVec(b, p, fileId, tryB) || !readU32(b, p, ccnt) || !canAllocCount(b, p, ccnt)) return nullptr;
                    std::vector<CatchClause> catches; catches.reserve(ccnt);
                    for (uint32_t i = 0; i < ccnt; ++i)
                    {
                        CatchClause cc;
                        if (!readStr(b, p, cc.varName) || !readStrVec(b, p, cc.errorTypes) || !readStmtVec(b, p, fileId, cc.body)) return nullptr;
                        catches.push_back(std::move(cc));
                    }
                    if (!readStmtVec(b, p, fileId, finB)) return nullptr;
                    auto s = std::make_unique<TryCatchStmt>(std::move(tryB), std::move(catches), std::move(finB), ln); s->span = sp; return s;
                }
                case ST_THROW: { bool ok = false; auto v = readExpr(b, p, fileId, &ok); if (!ok) return nullptr; auto s = std::make_unique<ThrowStmt>(std::move(v), ln); s->span = sp; return s; }
                case ST_INCASE: {
                    bool oks = false; auto subj = readExpr(b, p, fileId, &oks); uint32_t cnt = 0;
                    if (!oks || !subj || !readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) return nullptr;
                    std::vector<InCaseClause> cls; cls.reserve(cnt);
                    for (uint32_t i = 0; i < cnt; ++i)
                    {
                        InCaseClause cl; uint8_t kd = 0; int32_t cln = 0; bool okg = false;
                        if (!readU8(b, p, kd) || !readStr(b, p, cl.typeName) || !readStr(b, p, cl.bindName) || !readI32(b, p, cln) ||
                            !readExprVec(b, p, fileId, cl.values)) return nullptr;
                        cl.kind = static_cast<ClauseKind>(kd); cl.line = cln;
                        cl.guard = readExpr(b, p, fileId, &okg);
                        if (!okg || !readStmtVec(b, p, fileId, cl.body)) return nullptr;
                        cls.push_back(std::move(cl));
                    }
                    std::vector<StmtPtr> eb; if (!readStmtVec(b, p, fileId, eb)) return nullptr;
                    auto s = std::make_unique<InCaseStmt>(std::move(subj), std::move(cls), std::move(eb), ln); s->span = sp; return s;
                }
                case ST_DESTRUCT: {
                    std::vector<std::string> names; bool okp = false, okv = false;
                    if (!readStrVec(b, p, names)) return nullptr;
                    auto pat = readDestructPattern(b, p, fileId, &okp);
                    auto val = readExpr(b, p, fileId, &okv);
                    if (!okp || !okv || !val) return nullptr;
                    auto s = std::make_unique<DestructuringAssignment>(std::move(pat), std::move(names), std::move(val), ln); s->span = sp; return s;
                }
                case ST_ENUM: {
                    std::string name; std::vector<std::string> mems; std::vector<ExprPtr> vals;
                    if (!readStr(b, p, name) || !readStrVec(b, p, mems) || !readExprVec(b, p, fileId, vals, /*allowNull=*/true)) return nullptr;
                    auto s = std::make_unique<EnumDef>(std::move(name), std::move(mems), std::move(vals), ln); s->span = sp; return s;
                }
                case ST_STRUCT: {
                    std::string name; std::vector<StructFieldDef> fields; uint32_t mcnt = 0;
                    if (!readStr(b, p, name) || !readStructFields(b, p, fileId, fields) || !readU32(b, p, mcnt) || !canAllocCount(b, p, mcnt)) return nullptr;
                    std::vector<std::unique_ptr<FnDef>> methods; methods.reserve(mcnt);
                    for (uint32_t i = 0; i < mcnt; ++i)
                    {
                        SourceSpan msp; if (!readSpan(b, p, fileId, msp)) return nullptr;
                        auto fn = readFnPayload(b, p, fileId, msp.line, msp); if (!fn) return nullptr;
                        methods.push_back(std::move(fn));
                    }
                    auto s = std::make_unique<StructDef>(std::move(name), std::move(fields), std::move(methods), ln); s->span = sp; return s;
                }
                case ST_INTERFACE: {
                    std::string name; uint32_t cnt = 0;
                    if (!readStr(b, p, name) || !readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) return nullptr;
                    std::vector<InterfaceMethodSig> sigs; sigs.reserve(cnt);
                    for (uint32_t i = 0; i < cnt; ++i)
                    {
                        InterfaceMethodSig ms; int32_t pc = 0, mln = 0;
                        if (!readStr(b, p, ms.name) || !readI32(b, p, pc) || !readI32(b, p, mln)) return nullptr;
                        ms.paramCount = pc; ms.line = mln; sigs.push_back(std::move(ms));
                    }
                    auto s = std::make_unique<InterfaceDef>(std::move(name), std::move(sigs), ln); s->span = sp; return s;
                }
                case ST_CLASS: {
                    std::string name; std::vector<std::string> parents, mixins, ifaces; uint8_t isAb = 0, isMix = 0;
                    std::vector<StructFieldDef> fields; uint32_t mcnt = 0, pcnt = 0;
                    if (!readStr(b, p, name) || !readStrVec(b, p, parents) || !readStrVec(b, p, mixins) ||
                        !readStrVec(b, p, ifaces) || !readU8(b, p, isAb) || !readU8(b, p, isMix) ||
                        !readStructFields(b, p, fileId, fields) || !readU32(b, p, mcnt) || !canAllocCount(b, p, mcnt)) return nullptr;
                    std::vector<std::unique_ptr<FnDef>> methods; methods.reserve(mcnt);
                    for (uint32_t i = 0; i < mcnt; ++i)
                    {
                        SourceSpan msp; if (!readSpan(b, p, fileId, msp)) return nullptr;
                        auto fn = readFnPayload(b, p, fileId, msp.line, msp); if (!fn) return nullptr;
                        methods.push_back(std::move(fn));
                    }
                    if (!readU32(b, p, pcnt) || !canAllocCount(b, p, pcnt)) return nullptr;
                    std::vector<PropertyDef> props; props.reserve(pcnt);
                    for (uint32_t i = 0; i < pcnt; ++i)
                    {
                        PropertyDef pr; int32_t pln = 0; uint8_t acc = 0, hg = 0, hs = 0;
                        if (!readStr(b, p, pr.name) || !readI32(b, p, pln) || !readU8(b, p, acc) || !readU8(b, p, hg)) return nullptr;
                        pr.line = pln; pr.access = static_cast<AccessLevel>(acc);
                        if (hg) { SourceSpan gsp; if (!readSpan(b, p, fileId, gsp)) return nullptr; pr.getter = readFnPayload(b, p, fileId, gsp.line, gsp); if (!pr.getter) return nullptr; }
                        if (!readU8(b, p, hs)) return nullptr;
                        if (hs) { SourceSpan ssp; if (!readSpan(b, p, fileId, ssp)) return nullptr; pr.setter = readFnPayload(b, p, fileId, ssp.line, ssp); if (!pr.setter) return nullptr; }
                        props.push_back(std::move(pr));
                    }
                    auto s = std::make_unique<ClassDef>(std::move(name), std::move(parents), std::move(mixins), std::move(ifaces),
                                                        std::move(fields), std::move(methods), std::move(props), ln, isAb != 0, isMix != 0);
                    s->span = sp; return s;
                }
                case ST_MEM_ASSIGN: {
                    std::string mem, aug; bool ok1 = false, ok2 = false;
                    if (!readStr(b, p, mem) || !readStr(b, p, aug)) return nullptr;
                    auto obj = readExpr(b, p, fileId, &ok1); auto val = readExpr(b, p, fileId, &ok2);
                    if (!ok1 || !ok2 || !obj || !val) return nullptr;
                    auto s = std::make_unique<MemberAssignment>(std::move(obj), std::move(mem), std::move(val), ln, std::move(aug)); s->span = sp; return s;
                }
                case ST_IDX_ASSIGN: {
                    std::string aug; bool ok1 = false, ok2 = false, ok3 = false;
                    if (!readStr(b, p, aug)) return nullptr;
                    auto obj = readExpr(b, p, fileId, &ok1); auto idx = readExpr(b, p, fileId, &ok2); auto val = readExpr(b, p, fileId, &ok3);
                    if (!ok1 || !ok2 || !ok3 || !obj || !idx || !val) return nullptr;
                    auto s = std::make_unique<IndexAssignment>(std::move(obj), std::move(idx), std::move(val), ln, std::move(aug)); s->span = sp; return s;
                }
                case ST_DEC_FN: {
                    std::vector<std::string> decs; SourceSpan fsp;
                    if (!readStrVec(b, p, decs) || !readSpan(b, p, fileId, fsp)) return nullptr;
                    auto fn = readFnPayload(b, p, fileId, fsp.line, fsp); if (!fn) return nullptr;
                    auto s = std::make_unique<DecoratedFnDef>(std::move(decs), std::move(fn), ln); s->span = sp; return s;
                }
                case ST_DEC_CLASS: {
                    std::vector<std::string> decs; if (!readStrVec(b, p, decs)) return nullptr;
                    auto cs = readStmt(b, p, fileId);
                    if (!dynamic_cast<ClassDef *>(cs.get())) return nullptr;
                    auto *cr = static_cast<ClassDef *>(cs.release());
                    auto s = std::make_unique<DecoratedClassDef>(std::move(decs), std::unique_ptr<ClassDef>(cr), ln); s->span = sp; return s;
                }
                case ST_LET: {
                    uint32_t cnt = 0; if (!readU32(b, p, cnt) || !canAllocCount(b, p, cnt)) return nullptr;
                    std::vector<LetBinding> bs; bs.reserve(cnt);
                    for (uint32_t i = 0; i < cnt; ++i)
                    {
                        LetBinding lb; int32_t lbln = 0; bool oke = false;
                        if (!readStr(b, p, lb.name) || !readI32(b, p, lbln)) return nullptr;
                        lb.line = lbln; lb.expr = readExpr(b, p, fileId, &oke); if (!oke || !lb.expr) return nullptr;
                        bs.push_back(std::move(lb));
                    }
                    std::vector<StmtPtr> body; if (!readStmtVec(b, p, fileId, body)) return nullptr;
                    auto s = std::make_unique<LetStmt>(std::move(bs), std::move(body), ln); s->span = sp; return s;
                }
                case ST_MODULE: {
                    std::string name; uint8_t exp = 0; std::vector<std::string> reqs; uint32_t ricnt = 0;
                    if (!readStr(b, p, name) || !readU8(b, p, exp) || !readStrVec(b, p, reqs) ||
                        !readU32(b, p, ricnt) || !canAllocCount(b, p, ricnt)) return nullptr;
                    auto s = std::make_unique<ModuleDef>(std::move(name), std::vector<StmtPtr>{}, ln);
                    s->isExported = (exp != 0); s->requires_ = std::move(reqs);
                    s->requiresItems.reserve(ricnt);
                    for (uint32_t i = 0; i < ricnt; ++i)
                    {
                        std::vector<std::string> items, path;
                        if (!readStrVec(b, p, items) || !readStrVec(b, p, path)) return nullptr;
                        s->requiresItems.emplace_back(std::move(items), std::move(path));
                    }
                    if (!readStmtVec(b, p, fileId, s->body)) return nullptr;
                    s->span = sp; return s;
                }
                case ST_EXPORT: { auto d = readStmt(b, p, fileId); if (!d) return nullptr; auto s = std::make_unique<ExportDecl>(std::move(d), ln); s->span = sp; return s; }
                case ST_BRING: {
                    std::vector<std::string> aliases; std::string fromDir; uint8_t eager = 0; uint32_t pc = 0;
                    if (!readStrVec(b, p, aliases) || !readStr(b, p, fromDir) || !readU8(b, p, eager) ||
                        !readU32(b, p, pc) || !canAllocCount(b, p, pc)) return nullptr;
                    std::vector<BringPart> parts; parts.reserve(pc);
                    for (uint32_t i = 0; i < pc; ++i)
                    {
                        BringPart bp; uint8_t ba = 0, hm = 0;
                        if (!readU8(b, p, ba) || !readStrVec(b, p, bp.items) || !readStrVec(b, p, bp.modulePath) ||
                            !readU8(b, p, hm) || !readStr(b, p, bp.filePath)) return nullptr;
                        bp.bringAll = (ba != 0); bp.hasModulePath = (hm != 0);
                        parts.push_back(std::move(bp));
                    }
                    auto s = std::make_unique<BringStmt>(std::move(parts), std::move(aliases), std::move(fromDir), ln);
                    s->isEager = (eager != 0); s->span = sp; return s;
                }
                case ST_DBG_TOGGLE: { uint8_t en = 0; if (!readU8(b, p, en)) return nullptr; auto s = std::make_unique<DebugToggleStmt>(en != 0, ln); s->span = sp; return s; }
                case ST_DBG_SAMPLE: { int32_t n = 0; if (!readI32(b, p, n)) return nullptr; auto s = std::make_unique<DebugSampleStmt>(n, ln); s->span = sp; return s; }
                case ST_BREAKPOINT: {
                    std::string name; uint8_t ip = 0; int32_t ps = 0; bool ok = false;
                    if (!readStr(b, p, name) || !readU8(b, p, ip) || !readI32(b, p, ps)) return nullptr;
                    auto cond = readExpr(b, p, fileId, &ok);
                    if (!ok) return nullptr;
                    auto s = std::make_unique<BreakpointStmt>(ln);
                    s->name = std::move(name); s->isPause = (ip != 0); s->pauseSeconds = ps; s->condition = std::move(cond);
                    s->span = sp; return s;
                }
                case ST_WATCH: {
                    std::string exprText; bool ok = false;
                    if (!readStr(b, p, exprText)) return nullptr;
                    auto parsed = readExpr(b, p, fileId, &ok);
                    if (!ok) return nullptr;
                    auto s = std::make_unique<WatchStmt>(std::move(exprText), std::move(parsed), ln); s->span = sp; return s;
                }
                case ST_CHECKPOINT: { std::string n; if (!readStr(b, p, n)) return nullptr; auto s = std::make_unique<CheckpointStmt>(std::move(n), ln); s->span = sp; return s; }
                case ST_TRACK: {
                    auto s = std::make_unique<TrackStmt>(ln); uint8_t intr = 0;
                    if (!readStrVec(b, p, s->vars) || !readStrVec(b, p, s->fns) || !readStrVec(b, p, s->classes) ||
                        !readStrVec(b, p, s->objs) || !readStrVec(b, p, s->categories) || !readU8(b, p, intr)) return nullptr;
                    s->isNotrack = (intr != 0); s->span = sp; return s;
                }
                case ST_PROFILE: { std::string fn; if (!readStr(b, p, fn)) return nullptr; auto s = std::make_unique<ProfileStmt>(std::move(fn), ln); s->span = sp; return s; }
                case ST_LOG: {
                    std::string msg; bool ok = false;
                    if (!readStr(b, p, msg)) return nullptr;
                    auto cond = readExpr(b, p, fileId, &ok);
                    if (!ok) return nullptr;
                    auto s = std::make_unique<LogStmt>(std::move(msg), std::move(cond), ln); s->span = sp; return s;
                }
                default: return nullptr;
                }
            }
        };

    } // namespace ir
} // namespace xell
