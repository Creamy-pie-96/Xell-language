#include "interpreter.hpp"
#include "../xobject/gc.hpp"
#include "debug_ipc.hpp"
#include "../builtins/register_all.hpp"
#include "../module/xmodule.hpp"
#include "../common/frontend_compiler.hpp"
#include "../os/os.hpp"
#include "../shell/shell_adapter.hpp"
#include "../shell/shell_runner.hpp"
#include <sstream>
#include <cmath>
#include <complex>
#include <algorithm>
#include <cassert>
#include <iostream>
#include <fstream>
#include <limits>
#include <thread>
#include <chrono>

// Portable dirname — returns directory part of a path (no <filesystem> needed)
static std::string parentDir(const std::string &path)
{
    auto pos = path.find_last_of("/\\");
    if (pos == std::string::npos)
        return ".";
    return path.substr(0, pos);
}

// Portable canonical-ish path resolution (no <filesystem> needed)
static std::string resolvePath(const std::string &base, const std::string &relative)
{
    if (!relative.empty() && (relative[0] == '/' || (relative.size() > 1 && relative[1] == ':')))
        return relative; // absolute path
    return parentDir(base) + "/" + relative;
}

template <typename T>
struct ScopedRestore
{
    T &target;
    T saved;
    ScopedRestore(T &t, T next) : target(t), saved(std::move(t))
    {
        target = std::move(next);
    }
    ~ScopedRestore() { target = std::move(saved); }
    ScopedRestore(const ScopedRestore &) = delete;
    ScopedRestore &operator=(const ScopedRestore &) = delete;
};

// Portable realpath (POSIX realpath, Windows _fullpath)
static std::string canonicalPath(const std::string &path)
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
    return path; // fallback if file doesn't exist yet
#endif
}

namespace xell
{
    // Forward declarations
    static bool matchesType(const XObject &obj, const std::string &typeName);

    // ========================================================================
    // AST helper: detect yield expressions in a function body
    // ========================================================================

    static bool containsYieldExpr(const Expr *expr);
    static bool containsYieldStmt(const Stmt *stmt);

    static bool containsYieldExpr(const Expr *expr)
    {
        if (!expr)
            return false;
        if (dynamic_cast<const YieldExpr *>(expr))
            return true;
        if (auto *p = dynamic_cast<const BinaryExpr *>(expr))
            return containsYieldExpr(p->left.get()) || containsYieldExpr(p->right.get());
        if (auto *p = dynamic_cast<const ChainedComparisonExpr *>(expr))
        {
            for (const auto &operand : p->operands)
                if (containsYieldExpr(operand.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const UnaryExpr *>(expr))
            return containsYieldExpr(p->operand.get());
        if (auto *p = dynamic_cast<const CallExpr *>(expr))
        {
            for (const auto &arg : p->args)
                if (containsYieldExpr(arg.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const TernaryExpr *>(expr))
            return containsYieldExpr(p->value.get()) || containsYieldExpr(p->condition.get()) || containsYieldExpr(p->alternative.get());
        if (auto *p = dynamic_cast<const SliceExpr *>(expr))
            return containsYieldExpr(p->object.get()) ||
                   (p->start && containsYieldExpr(p->start.get())) ||
                   (p->end && containsYieldExpr(p->end.get())) ||
                   (p->step && containsYieldExpr(p->step.get()));
        if (auto *p = dynamic_cast<const ShellBlock *>(expr))
        {
            for (const auto &opt : p->options)
                if (containsYieldExpr(opt.value.get()))
                    return true;
            for (const auto &e : p->interpolatedExprs)
                if (containsYieldExpr(e.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const FStringExpr *>(expr))
        {
            for (const auto &part : p->parts)
                if (part.isExpr && containsYieldExpr(part.expr.get()))
                    return true;
            return false;
        }
        return false;
    }

    static bool containsYieldStmt(const Stmt *stmt)
    {
        if (!stmt)
            return false;
        if (auto *p = dynamic_cast<const ExprStmt *>(stmt))
            return containsYieldExpr(p->expr.get());
        if (auto *p = dynamic_cast<const Assignment *>(stmt))
            return containsYieldExpr(p->value.get());
        if (auto *p = dynamic_cast<const IfStmt *>(stmt))
        {
            for (const auto &s : p->body)
                if (containsYieldStmt(s.get()))
                    return true;
            for (const auto &elif : p->elifs)
                for (const auto &s : elif.body)
                    if (containsYieldStmt(s.get()))
                        return true;
            for (const auto &s : p->elseBody)
                if (containsYieldStmt(s.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const ForStmt *>(stmt))
        {
            for (const auto &s : p->body)
                if (containsYieldStmt(s.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const WhileStmt *>(stmt))
        {
            for (const auto &s : p->body)
                if (containsYieldStmt(s.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const LoopStmt *>(stmt))
        {
            for (const auto &s : p->body)
                if (containsYieldStmt(s.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const DoWhileStmt *>(stmt))
        {
            for (const auto &s : p->body)
                if (containsYieldStmt(s.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const InCaseStmt *>(stmt))
        {
            for (const auto &clause : p->clauses)
                for (const auto &s : clause.body)
                    if (containsYieldStmt(s.get()))
                        return true;
            for (const auto &s : p->elseBody)
                if (containsYieldStmt(s.get()))
                    return true;
            return false;
        }
        if (auto *p = dynamic_cast<const GiveStmt *>(stmt))
            return p->value ? containsYieldExpr(p->value.get()) : false;
        if (auto *p = dynamic_cast<const TryCatchStmt *>(stmt))
        {
            for (const auto &s : p->tryBody)
                if (containsYieldStmt(s.get()))
                    return true;
            for (const auto &clause : p->catchClauses)
                for (const auto &s : clause.body)
                    if (containsYieldStmt(s.get()))
                        return true;
            return false;
        }
        return false;
    }

    static bool containsYield(const std::vector<std::unique_ptr<Stmt>> &stmts)
    {
        for (const auto &stmt : stmts)
        {
            if (containsYieldStmt(stmt.get()))
                return true;
        }
        return false;
    }

    // ========================================================================
    // AST helper: extract variable names from a watch expression
    // ========================================================================

    static void collectExprDeps(const Expr *expr, std::unordered_set<std::string> &deps)
    {
        if (!expr)
            return;
        if (auto *p = dynamic_cast<const Identifier *>(expr))
        {
            deps.insert(p->name);
            return;
        }
        if (auto *p = dynamic_cast<const BinaryExpr *>(expr))
        {
            collectExprDeps(p->left.get(), deps);
            collectExprDeps(p->right.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const ChainedComparisonExpr *>(expr))
        {
            for (const auto &operand : p->operands)
                collectExprDeps(operand.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const UnaryExpr *>(expr))
        {
            collectExprDeps(p->operand.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const PostfixExpr *>(expr))
        {
            collectExprDeps(p->operand.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const CallExpr *>(expr))
        {
            for (const auto &arg : p->args)
                collectExprDeps(arg.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const IndexAccess *>(expr))
        {
            collectExprDeps(p->object.get(), deps);
            collectExprDeps(p->index.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const SliceExpr *>(expr))
        {
            collectExprDeps(p->object.get(), deps);
            if (p->start)
                collectExprDeps(p->start.get(), deps);
            if (p->end)
                collectExprDeps(p->end.get(), deps);
            if (p->step)
                collectExprDeps(p->step.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const MemberAccess *>(expr))
        {
            collectExprDeps(p->object.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const TernaryExpr *>(expr))
        {
            collectExprDeps(p->value.get(), deps);
            collectExprDeps(p->condition.get(), deps);
            collectExprDeps(p->alternative.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const ListLiteral *>(expr))
        {
            for (const auto &e : p->elements)
                collectExprDeps(e.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const MapLiteral *>(expr))
        {
            for (const auto &e : p->entries)
            {
                collectExprDeps(e.first.get(), deps);
                collectExprDeps(e.second.get(), deps);
            }
            return;
        }
        if (auto *p = dynamic_cast<const ShellBlock *>(expr))
        {
            for (const auto &opt : p->options)
                collectExprDeps(opt.value.get(), deps);
            for (const auto &e : p->interpolatedExprs)
                collectExprDeps(e.get(), deps);
            return;
        }
        if (auto *p = dynamic_cast<const FStringExpr *>(expr))
        {
            for (const auto &part : p->parts)
                if (part.isExpr)
                    collectExprDeps(part.expr.get(), deps);
            return;
        }
    }

    // ========================================================================
    // Constructor / reset
    // ========================================================================

    Interpreter::Interpreter()
        : stdGlobalsEnv_(std::make_shared<Environment>()),
          globalEnv_(std::make_shared<Environment>(stdGlobalsEnv_)),
          currentEnv_(globalEnv_)
    {
        prevInterpreter_ = currentInterpreter_;
        currentInterpreter_ = this;
        setInstanceHashCallback(&Interpreter::instanceHashCallback);
        registerBuiltins();
        registerErrorClasses();

        // Set up file executor for file-based module resolution
        moduleResolver_.setFileExecutor(
            [this](const std::string &filePath) -> std::unordered_map<std::string, std::shared_ptr<XModule>>
            {
                return executeModuleFile(filePath);
            });
    }

    Interpreter::~Interpreter()
    {
        cleanupThreadTasks();
        if (currentInterpreter_ == this)
            currentInterpreter_ = prevInterpreter_;
    }

    void Interpreter::cleanupThreadTasks()
    {
        std::unordered_map<int, std::shared_ptr<ThreadTask>> tasks;
        {
            std::lock_guard<std::mutex> lock(threadStateMutex_);
            tasks = threadTasks_;
            threadTasks_.clear();
        }

        for (auto &[_, task] : tasks)
        {
            if (task && task->worker.joinable())
                task->worker.join();
        }
    }

    void Interpreter::reset()
    {
        cleanupThreadTasks();
        stdGlobalsEnv_ = std::make_shared<Environment>();
        globalEnv_ = std::make_shared<Environment>(stdGlobalsEnv_);
        currentEnv_ = globalEnv_;
        output_.clear();
        callDepth_ = 0;
        importedFiles_.clear();
        currentProgram_.reset();
        loadedPrograms_.clear();
        importedFileEnvs_.clear();
        moduleLinker_.clear();
        sourceMap_.clear();
        callStack_.clear();
        // Note: trace_ is a non-owning pointer; don't delete it here.
        // The owner (main/IDE) manages TraceCollector lifetime.
        registerBuiltins();
        registerErrorClasses();
    }

    void Interpreter::loadModule(const std::string &moduleName)
    {
        if (!moduleRegistry_.isBuiltinModule(moduleName))
            throw RuntimeError("Unknown module '" + moduleName + "'", 0);
        const auto &functions = moduleRegistry_.moduleFunctions(moduleName);
        for (const auto &fnName : functions)
        {
            auto it = allBuiltins_.find(fnName);
            if (it != allBuiltins_.end())
                builtins_[fnName] = it->second;
        }
    }

    // ========================================================================
    // run — top-level entry point
    // ========================================================================

    void Interpreter::run(const Program &program)
    {
        auto nonOwning = std::shared_ptr<const Program>(&program, [](const Program *) {});
        run(nonOwning);
    }

    void Interpreter::run(std::shared_ptr<const Program> program)
    {
        if (!program)
            return;
        tracebackCaptured_ = false;
        lastTraceback_.clear();
        auto savedProgram = currentProgram_;
        currentProgram_ = program;
        loadedPrograms_.push_back(program);
        struct ProgramGuard
        {
            std::shared_ptr<const Program> &cur;
            std::shared_ptr<const Program> prev;
            ~ProgramGuard() { cur = std::move(prev); }
        } progGuard{currentProgram_, std::move(savedProgram)};

        currentEnv_ = globalEnv_;

        // Inject module dunders into global scope
        if (isMainFile_)
            globalEnv_->define("__name__", XObject::makeString("__main__"));
        else
            globalEnv_->define("__name__", XObject::makeString(sourceFile_));

        if (!cliArgs_.empty())
        {
            XList argList;
            for (const auto &a : cliArgs_)
                argList.push_back(XObject::makeString(a));
            globalEnv_->define("__args__", XObject::makeList(std::move(argList)));
        }
        else
        {
            globalEnv_->define("__args__", XObject::makeNone());
        }

        globalEnv_->define("__file__", XObject::makeString(sourceFile_));

        // Seed entry sourceFile_ into circular-import guards while executing
        std::string canonicalSelf;
        bool insertedFileGuard = false;
        bool insertedModGuard = false;
        if (!sourceFile_.empty())
        {
            canonicalSelf = ModuleResolver::canonicalize(sourceFile_);
            if (importedFiles_.insert(canonicalSelf).second)
                insertedFileGuard = true;
            if (!moduleResolver_.isImporting(canonicalSelf))
            {
                moduleResolver_.markImporting(canonicalSelf);
                insertedModGuard = true;
            }
        }
        struct SourceGuard
        {
            std::unordered_set<std::string> &files;
            ModuleResolver &resolver;
            const std::string &path;
            bool rmFile;
            bool rmMod;
            ~SourceGuard()
            {
                if (rmFile)
                    files.erase(path);
                if (rmMod)
                    resolver.unmarkImporting(path);
            }
        } sourceGuard{importedFiles_, moduleResolver_, canonicalSelf, insertedFileGuard, insertedModGuard};

        try
        {
            for (const auto &stmt : program->statements)
            {
                exec(stmt.get());

                // Evaluate dirty watches after each top-level statement
                if (trace_ && trace_->enabled && trace_->hasDirtyWatches())
                {
                    auto &watches = trace_->watches();
                    for (size_t wi = 0; wi < watches.size(); ++wi)
                    {
                        auto &w = watches[wi];
                        if (!w.dirty)
                            continue;
                        w.dirty = false;
                        if (w.parsed)
                        {
                            try
                            {
                                XObject val = eval(w.parsed);
                                bool nowTrue = val.truthy();
                                if (nowTrue && !w.lastValue)
                                {
                                    trace_->emit(TraceEvent::WATCH_TRIGGERED,
                                                 stmt->line, w.expression,
                                                 "", val.toString(),
                                                 "", "watch", stmt->line);
                                }
                                w.lastValue = nowTrue;
                            }
                            catch (...)
                            {
                                // Watch expression failed — ignore silently
                            }
                        }
                    }
                }
            }
        }
        catch (const GiveSignal &gs)
        {
            throw RuntimeError("give outside of function", gs.line);
        }
        catch (const BreakSignal &bs)
        {
            throw RuntimeError("break outside of loop", bs.line);
        }
        catch (const ContinueSignal &cs)
        {
            throw RuntimeError("continue outside of loop", cs.line);
        }
    }

    // ========================================================================
    // Built-in functions
    // ========================================================================

    void Interpreter::registerBuiltins()
    {
        builtins_.clear();
        allBuiltins_.clear();
        builtinFnCache_.clear();

        // Module-aware registration: Tier 1 → builtins_, everything → allBuiltins_
        registerBuiltinsWithModules(builtins_, allBuiltins_, moduleRegistry_,
                                    output_, shellState_, &streamOutput_);

        // ---- Math constants (injected into shared standard globals environment) ----
        stdGlobalsEnv_->define("PI", XObject::makeFloat(3.14159265358979323846));
        stdGlobalsEnv_->define("E", XObject::makeFloat(2.71828182845904523536));
        stdGlobalsEnv_->define("INF", XObject::makeFloat(std::numeric_limits<double>::infinity()));
        stdGlobalsEnv_->define("NAN", XObject::makeFloat(std::numeric_limits<double>::quiet_NaN()));

        // ---- Higher-order function builtins (need interpreter access) ----

        auto extractIterable = [this](const XObject &rawObj, const char *fnName, int line) -> XList
        {
            XObject obj = normalizeIterableSource(rawObj, line);
            if (obj.isList())
            {
                auto lk = obj.lock();
                return obj.asList();
            }
            if (obj.isTuple())
                return XList(obj.asTuple().begin(), obj.asTuple().end());
            if (obj.isSet())
            {
                auto lk = obj.lock();
                return obj.asSet().elements();
            }
            if (obj.isFrozenSet())
                return obj.asFrozenSet().elements();
            if (obj.isString())
            {
                XList out;
                for (const auto &cp : utf8Split(obj.asString()))
                    out.push_back(XObject::makeString(cp));
                return out;
            }
            if (obj.isMap())
            {
                auto lk = obj.lock();
                XList out;
                for (auto it = obj.asMap().begin(); it.valid(); it.next())
                    out.push_back(it.key());
                return out;
            }
            if (isLazyIterableSource(obj))
            {
                XList out;
                while (true)
                {
                    auto [done, val] = nextLazyIterableValue(obj, line);
                    if (done)
                        break;
                    out.push_back(std::move(val));
                }
                return out;
            }
            throw TypeError(std::string(fnName) + "() expects an iterable (list, tuple, set, frozen_set, string, map, generator, or iterable instance) as first argument", line);
        };

        // map(iterable, fn) → apply fn to each element
        builtins_["map"] = [this, extractIterable](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("map", 2, (int)args.size(), line);
            XList list = extractIterable(args[0], "map", line);
            if (!args[1].isFunction())
                throw TypeError("map() expects a function as second argument", line);
            const auto &fn = args[1].asFunction();
            XList result;
            for (const auto &item : list)
            {
                std::vector<XObject> callArgs = {item};
                result.push_back(callUserFn(fn, callArgs, line));
            }
            return XObject::makeList(std::move(result));
        };

        // filter(iterable, fn) → keep elements where fn returns true
        builtins_["filter"] = [this, extractIterable](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("filter", 2, (int)args.size(), line);
            XList list = extractIterable(args[0], "filter", line);
            if (!args[1].isFunction())
                throw TypeError("filter() expects a function as second argument", line);
            const auto &fn = args[1].asFunction();
            XList result;
            for (const auto &item : list)
            {
                std::vector<XObject> callArgs = {item};
                XObject res = callUserFn(fn, callArgs, line);
                if (res.truthy())
                    result.push_back(item);
            }
            return XObject::makeList(std::move(result));
        };

        // reduce(iterable, fn[, init]) → reduce to single value
        builtins_["reduce"] = [this, extractIterable](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("reduce", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            XList list = extractIterable(args[0], "reduce", line);
            if (!args[1].isFunction())
                throw TypeError("reduce() expects a function as second argument", line);
            const auto &fn = args[1].asFunction();
            XObject acc = XObject::makeNone();
            size_t startIdx = 0;
            if (args.size() == 3)
            {
                acc = args[2];
            }
            else
            {
                if (list.empty())
                    throw ValueError("reduce() of empty iterable with no initial value", line);
                acc = list[0];
                startIdx = 1;
            }
            for (size_t i = startIdx; i < list.size(); ++i)
            {
                std::vector<XObject> callArgs = {acc, list[i]};
                acc = callUserFn(fn, callArgs, line);
            }
            return acc;
        };

        // any(iterable, fn) → true if at least one element matches
        builtins_["any"] = [this, extractIterable](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("any", 2, (int)args.size(), line);
            XList list = extractIterable(args[0], "any", line);
            if (!args[1].isFunction())
                throw TypeError("any() expects a function as second argument", line);
            const auto &fn = args[1].asFunction();
            for (const auto &item : list)
            {
                std::vector<XObject> callArgs = {item};
                if (callUserFn(fn, callArgs, line).truthy())
                    return XObject::makeBool(true);
            }
            return XObject::makeBool(false);
        };

        // all(iterable, fn) → true if all elements match
        builtins_["all"] = [this, extractIterable](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("all", 2, (int)args.size(), line);
            XList list = extractIterable(args[0], "all", line);
            if (!args[1].isFunction())
                throw TypeError("all() expects a function as second argument", line);
            const auto &fn = args[1].asFunction();
            for (const auto &item : list)
            {
                std::vector<XObject> callArgs = {item};
                if (!callUserFn(fn, callArgs, line).truthy())
                    return XObject::makeBool(false);
            }
            return XObject::makeBool(true);
        };

        // Mirror the 5 HOF builtins into allBuiltins_ so they're discoverable
        for (const auto &name : {"map", "filter", "reduce", "any", "all"})
            allBuiltins_[name] = builtins_[name];

        // ---- Threading / concurrency module (Tier 2) ---------------------

        std::vector<std::string> threadingNames;
        auto registerThreadingBuiltin = [&](const std::string &name, BuiltinFn fn)
        {
            allBuiltins_[name] = std::move(fn);
            threadingNames.push_back(name);
        };

        registerThreadingBuiltin("thread_spawn", [this](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (args.empty())
                throw ArityError("thread_spawn", 1, 0, line);
            if (!args[0].isFunction())
                throw TypeError("thread_spawn() expects a function as its first argument", line);

            const XFunction &fn = args[0].asFunction();
            auto snapshotEnv = std::make_shared<Environment>();
            std::shared_ptr<Environment> sourceEnv = fn.closureEnv ? fn.closureEnv : currentEnv_;

            // Snapshot the visible lexical chain so the worker thread has an isolated copy
            std::vector<Environment *> chain;
            for (Environment *e = sourceEnv.get(); e; e = e->parent())
                chain.push_back(e);
            for (auto it = chain.rbegin(); it != chain.rend(); ++it)
            {
                auto varsSnap = (*it)->snapshotVars();
                for (const auto &kv : varsSnap)
                    snapshotEnv->define(kv.first, kv.second);
            }

            XObject fnCopyObj = XObject::makeFunction(fn.name, fn.params, fn.body, snapshotEnv);
            XFunction &fnCopy = const_cast<XFunction &>(fnCopyObj.asFunction());
            fnCopy.owningProgram = fn.owningProgram;
            fnCopy.defaults = fn.defaults;
            fnCopy.isVariadic = fn.isVariadic;
            fnCopy.variadicName = fn.variadicName;
            fnCopy.lambdaSingleExpr = fn.lambdaSingleExpr;
            fnCopy.isGenerator = fn.isGenerator;
            fnCopy.isAsync = fn.isAsync;
            fnCopy.typeAnnotations = fn.typeAnnotations;
            fnCopy.nativeImpl = fn.nativeImpl;
            fnCopy.overloads = fn.overloads;

            std::vector<XObject> fnArgs;
            for (size_t i = 1; i < args.size(); i++)
                fnArgs.push_back(args[i]);

            auto task = std::make_shared<ThreadTask>();
            int taskId;
            {
                std::lock_guard<std::mutex> lock(threadStateMutex_);
                taskId = nextThreadTaskId_++;
                threadTasks_[taskId] = task;
            }

            std::vector<std::string> activeTier2Modules;
            for (const auto &modName : moduleRegistry_.tier2ModuleNames())
            {
                const auto &funcs = moduleRegistry_.moduleFunctions(modName);
                bool active = false;
                for (const auto &funcName : funcs)
                {
                    if (builtins_.count(funcName))
                    {
                        active = true;
                        break;
                    }
                }
                if (active)
                    activeTier2Modules.push_back(modName);
            }

            GCHeap::instance().beginBackgroundThread();
            task->worker = std::thread([this, task, fnCopyObj, fnArgs, line, activeTier2Modules]() mutable
            {
                struct BgGuard { ~BgGuard() { GCHeap::instance().endBackgroundThread(); } } bgGuard;
                try
                {
                    Interpreter worker;
                    worker.mutexRegistry_ = mutexRegistry_;
                    worker.setStreamOutput(streamOutput_);
                    for (const auto &modName : activeTier2Modules)
                        worker.loadModule(modName);

                    XObject result = worker.callUserFn(fnCopyObj.asFunction(), fnArgs, line);

                    std::lock_guard<std::mutex> lock(task->mtx);
                    task->result = result;
                    task->output = worker.output();
                }
                catch (...)
                {
                    std::lock_guard<std::mutex> lock(task->mtx);
                    task->error = std::current_exception();
                }

                {
                    std::lock_guard<std::mutex> lock(task->mtx);
                    task->done = true;
                }
                task->cv.notify_all();
            });

            return XObject::makeInt(taskId); });

        registerThreadingBuiltin("thread_join", [this](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (args.size() != 1)
                throw ArityError("thread_join", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("thread_join() expects a thread handle integer", line);

            std::shared_ptr<ThreadTask> task;
            {
                std::lock_guard<std::mutex> lock(threadStateMutex_);
                auto it = threadTasks_.find((int)args[0].asInt());
                if (it == threadTasks_.end())
                    throw ValueError("unknown thread handle", line);
                task = it->second;
            }

            {
                std::unique_lock<std::mutex> lock(task->mtx);
                task->cv.wait(lock, [&]() { return task->done; });
            }

            if (task->worker.joinable() && !task->joined)
            {
                task->worker.join();
                task->joined = true;
            }

            // Trigger any GC collection that was deferred while background threads were active
            if (GCHeap::instance().trackedCount() > 0)
                GCHeap::instance().collect();

            for (const auto &out : task->output)
                output_.push_back(out);
            task->output.clear();

            if (task->error)
                std::rethrow_exception(task->error);
            return task->result; });

        registerThreadingBuiltin("thread_done", [this](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (args.size() != 1)
                throw ArityError("thread_done", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("thread_done() expects a thread handle integer", line);

            std::shared_ptr<ThreadTask> task;
            {
                std::lock_guard<std::mutex> lock(threadStateMutex_);
                auto it = threadTasks_.find((int)args[0].asInt());
                if (it == threadTasks_.end())
                    throw ValueError("unknown thread handle", line);
                task = it->second;
            }

            std::lock_guard<std::mutex> lock(task->mtx);
            return XObject::makeBool(task->done); });

        registerThreadingBuiltin("thread_count", [](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (!args.empty())
                throw ArityError("thread_count", 0, (int)args.size(), line);
            auto count = std::thread::hardware_concurrency();
            return XObject::makeInt((int64_t)(count == 0 ? 1 : count)); });

        registerThreadingBuiltin("mutex_create", [this](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (!args.empty())
                throw ArityError("mutex_create", 0, (int)args.size(), line);
            return XObject::makeInt(mutexRegistry_->create()); });

        registerThreadingBuiltin("mutex_lock", [this](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (args.size() != 1)
                throw ArityError("mutex_lock", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("mutex_lock() expects a mutex handle integer", line);

            auto state = mutexRegistry_->get((int)args[0].asInt(), line);
            state->lock(line);
            return XObject::makeNone(); });

        registerThreadingBuiltin("mutex_unlock", [this](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (args.size() != 1)
                throw ArityError("mutex_unlock", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("mutex_unlock() expects a mutex handle integer", line);

            auto state = mutexRegistry_->get((int)args[0].asInt(), line);
            state->unlock(line);
            return XObject::makeNone(); });

        registerThreadingBuiltin("mutex_try_lock", [this](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (args.size() != 1)
                throw ArityError("mutex_try_lock", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("mutex_try_lock() expects a mutex handle integer", line);

            auto state = mutexRegistry_->get((int)args[0].asInt(), line);
            return XObject::makeBool(state->tryLock()); });

        // Mutex() -> RAII-capable Mutex instance (works with `let Mutex() be m:` or m->lock()/m->unlock())
        {
            auto def = std::make_shared<XStructDef>();
            def->name = "Mutex";
            def->isClass = true;
            def->fields.push_back({"_handle", XObject::makeInt(0), AccessLevel::PRIVATE});

            std::shared_ptr<MutexRegistry> reg = mutexRegistry_;
            auto makeMethod = [&](const std::string &mname,
                                  std::function<XObject(const std::shared_ptr<MutexState> &, const XObject &, int)> fn)
            {
                XObject fnObj = XObject::makeFunction(mname, {"self"}, nullptr, nullptr);
                const_cast<XFunction &>(fnObj.asFunction()).nativeImpl =
                    [reg, fn, mname](std::vector<XObject> &margs, int mline) -> XObject
                {
                    if (margs.size() != 1 || !margs[0].isInstance())
                        throw ArityError(mname, 0, (int)margs.size() - 1, mline);
                    int handleId = 0;
                    {
                        auto lk = margs[0].lock();
                        auto it = margs[0].asInstance().fields.find("_handle");
                        if (it == margs[0].asInstance().fields.end() || !it->second.isInt())
                            throw RuntimeError("invalid Mutex instance", mline);
                        handleId = (int)it->second.asInt();
                    }
                    auto state = reg->get(handleId, mline);
                    return fn(state, margs[0], mline);
                };
                XStructMethodInfo mi;
                mi.name = mname;
                mi.access = AccessLevel::PUBLIC;
                mi.fnObject = fnObj;
                def->methods.push_back(std::move(mi));
            };

            makeMethod("lock", [](const std::shared_ptr<MutexState> &s, const XObject &, int ln)
                       { s->lock(ln); return XObject::makeNone(); });
            makeMethod("unlock", [](const std::shared_ptr<MutexState> &s, const XObject &, int ln)
                       { s->unlock(ln); return XObject::makeNone(); });
            makeMethod("try_lock", [](const std::shared_ptr<MutexState> &s, const XObject &, int)
                       { return XObject::makeBool(s->tryLock()); });
            makeMethod("is_locked", [](const std::shared_ptr<MutexState> &s, const XObject &, int)
                       { return XObject::makeBool(s->isLocked()); });
            makeMethod("__enter__", [](const std::shared_ptr<MutexState> &s, const XObject &self, int ln)
                       { s->lock(ln); return self; });
            makeMethod("__exit__", [](const std::shared_ptr<MutexState> &s, const XObject &, int ln)
                       { s->unlock(ln); return XObject::makeNone(); });

            mutexStructDef_ = def;
        }

        registerThreadingBuiltin("Mutex", [this](std::vector<XObject> &args, int line) -> XObject
                                 {
            if (!args.empty())
                throw ArityError("Mutex", 0, (int)args.size(), line);
            XInstance inst;
            inst.typeName = "Mutex";
            inst.structDef = mutexStructDef_;
            inst.fields["_handle"] = XObject::makeInt(mutexRegistry_->create());
            return XObject::makeInstance(std::move(inst)); });

        moduleRegistry_.registerModule("threading", threadingNames, true);

        // ---- Override str/String to support __str__ magic method ----------
        auto makeStrBuiltin = [this](const char *fnName) -> BuiltinFn
        {
            return [this, fnName](std::vector<XObject> &args, int line) -> XObject
            {
                if (args.size() != 1)
                    throw ArityError(fnName, 1, (int)args.size(), line);
                if (args[0].isInstance())
                {
                    XObject result;
                    std::vector<XObject> noArgs;
                    if (callMagicMethod(args[0], "__str__", noArgs, line, result))
                        return XObject::makeString(result.toString());
                }
                return XObject::makeString(args[0].toString());
            };
        };
        builtins_["str"] = makeStrBuiltin("str");
        allBuiltins_["str"] = builtins_["str"];
        builtins_["String"] = makeStrBuiltin("String");
        allBuiltins_["String"] = builtins_["String"];

        // ---- Override print to support __print__/__str__ magic methods ----
        builtins_["print"] = [this](std::vector<XObject> &args, int line) -> XObject
        {
            std::string lineStr;
            for (size_t i = 0; i < args.size(); i++)
            {
                if (i > 0)
                    lineStr += " ";
                // Check for __print__ or __str__ magic method on instances
                if (args[i].isInstance())
                {
                    XObject result;
                    std::vector<XObject> noArgs;
                    if (callMagicMethod(args[i], "__print__", noArgs, line, result))
                    {
                        lineStr += result.toString();
                        continue;
                    }
                    if (callMagicMethod(args[i], "__str__", noArgs, line, result))
                    {
                        lineStr += result.toString();
                        continue;
                    }
                }
                lineStr += args[i].toString();
            }
            output_.push_back(lineStr);
            if (streamOutput_)
            {
                std::cout << lineStr << "\n"
                          << std::flush;
            }
            return XObject::makeInt(0);
        };
        allBuiltins_["print"] = builtins_["print"];

        // ---- Override input to support inputHook (REPL raw-mode workaround) ----
        builtins_["input"] = [this](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() > 1)
                throw ArityError("input", 1, (int)args.size(), line);

            std::string prompt;
            if (args.size() == 1)
            {
                if (!args[0].isString())
                    throw TypeError("input() prompt must be a string", line);
                prompt = args[0].asString();
            }

            // If an inputHook is set (e.g. REPL disabling raw mode around read),
            // delegate to it.  Otherwise fall back to plain std::getline.
            if (inputHook_)
            {
                return XObject::makeString(inputHook_(prompt));
            }

            if (!prompt.empty())
                std::cout << prompt << std::flush;

            std::string input_line;
            if (std::getline(std::cin, input_line))
                return XObject::makeString(input_line);
            return XObject::makeString("");
        };
        allBuiltins_["input"] = builtins_["input"];

        // ---- Override len to support __len__ magic method ----
        builtins_["len"] = [this](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("len", 1, (int)args.size(), line);
            auto &obj = args[0];
            // Check for __len__ magic method on instances
            if (obj.isInstance())
            {
                XObject result;
                std::vector<XObject> noArgs;
                if (callMagicMethod(obj, "__len__", noArgs, line, result))
                    return result;
            }
            if (obj.isString())
                return XObject::makeInt(utf8Length(obj.asString()));
            if (obj.isList())
            {
                auto lk = obj.lock();
                return XObject::makeInt((int64_t)obj.asList().size());
            }
            if (obj.isTuple())
                return XObject::makeInt((int64_t)obj.asTuple().size());
            if (obj.isSet())
            {
                auto lk = obj.lock();
                return XObject::makeInt((int64_t)obj.asSet().size());
            }
            if (obj.isFrozenSet())
                return XObject::makeInt((int64_t)obj.asFrozenSet().size());
            if (obj.isMap())
            {
                auto lk = obj.lock();
                return XObject::makeInt((int64_t)obj.asMap().size());
            }
            if (obj.isBytes())
                return XObject::makeInt((int64_t)obj.asBytes().data.size());
            throw TypeError("len() expects a string, list, tuple, set, frozen_set, map, or bytes", line);
        };
        allBuiltins_["len"] = builtins_["len"];

        // ---- Override contains to support __contains__ magic method ----
        builtins_["contains"] = [this](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("contains", 2, (int)args.size(), line);
            auto &collection = args[0];
            auto &element = args[1];
            // Check for __contains__ magic method on instances
            if (collection.isInstance())
            {
                XObject result;
                std::vector<XObject> containsArgs = {element};
                if (callMagicMethod(collection, "__contains__", containsArgs, line, result))
                    return result;
            }
            if (collection.isString() && element.isString())
                return XObject::makeBool(collection.asString().find(element.asString()) != std::string::npos);
            if (collection.isList())
            {
                XList snap;
                {
                    auto lk = collection.lock();
                    snap = collection.asList();
                }
                for (const auto &item : snap)
                    if (item.equals(element))
                        return XObject::makeBool(true);
                return XObject::makeBool(false);
            }
            if (collection.isTuple())
            {
                for (const auto &item : collection.asTuple())
                    if (item.equals(element))
                        return XObject::makeBool(true);
                return XObject::makeBool(false);
            }
            if (collection.isSet())
            {
                auto lk = collection.lock();
                return XObject::makeBool(collection.asSet().has(element));
            }
            if (collection.isFrozenSet())
                return XObject::makeBool(collection.asFrozenSet().has(element));
            if (collection.isMap())
            {
                auto lk = collection.lock();
                return XObject::makeBool(collection.asMap().has(element));
            }
            throw TypeError("contains() expects a string, list, tuple, set, frozen_set, or map as first argument", line);
        };
        allBuiltins_["contains"] = builtins_["contains"];
    }

    // ========================================================================
    // Error class hierarchy — built-in Error types as proper XStructDefs
    // ========================================================================

    void Interpreter::registerErrorClasses()
    {
        // Build a class hierarchy that mirrors the C++ error hierarchy:
        //   Error (base)
        //     ├── TypeError
        //     ├── IndexError
        //     ├── KeyError
        //     ├── ValueError
        //     ├── RuntimeError
        //     ├── DivisionByZero
        //     ├── OverflowError
        //     ├── ArityError
        //     ├── IOError
        //     ├── FileNotFound
        //     ├── ConversionError
        //     ├── AttributeError
        //     ├── ImmutabilityError
        //     ├── IterationError
        //     ├── HashError
        //     ├── ParseError
        //     ├── LexerError
        //     ├── RecursionError
        //     ├── AccessError
        //     └── NotImplementedError

        // Helper: create a simple error class with message, type, line, traceback fields
        auto makeErrorClass = [](const std::string &name,
                                 std::shared_ptr<XStructDef> parent = nullptr) -> std::shared_ptr<XStructDef>
        {
            auto def = std::make_shared<XStructDef>(name);
            def->isClass = true;

            // Fields: message (string), type (string), line (int), traceback (list)
            def->fields.push_back({"message", XObject::makeString(""), AccessLevel::PUBLIC});
            def->fields.push_back({"type", XObject::makeString(name), AccessLevel::PUBLIC});
            def->fields.push_back({"line", XObject::makeInt(0), AccessLevel::PUBLIC});
            def->fields.push_back({"traceback", XObject::makeList(), AccessLevel::PUBLIC});

            if (parent)
                def->parents.push_back(parent);

            return def;
        };

        // Base Error class
        auto errorBase = makeErrorClass("Error");
        errorClasses_["Error"] = errorBase;

        // Register all known error categories as subclasses of Error
        const std::vector<std::string> errorTypes = {
            "TypeError", "IndexError", "KeyError", "ValueError",
            "RuntimeError", "DivisionByZero", "OverflowError", "ArityError",
            "IOError", "FileNotFound", "ConversionError", "AttributeError",
            "ImmutabilityError", "IterationError", "HashError", "ParseError",
            "LexerError", "RecursionError", "AccessError", "NotImplementedError",
            "AssertionError", "BringError", "ModuleError", "RequireError",
            "EnvError", "ProcessError", "CommandFailed"};

        for (const auto &typeName : errorTypes)
        {
            errorClasses_[typeName] = makeErrorClass(typeName, errorBase);
        }

        // Expose Error and subclasses in shared standard globals for isinstance/type checks
        for (const auto &[name, def] : errorClasses_)
        {
            stdGlobalsEnv_->define(name, XObject::makeStructDef(def));
        }
    }

    void Interpreter::seedStandardGlobals(Environment &env)
    {
        env.define("PI", XObject::makeFloat(3.14159265358979323846));
        env.define("E", XObject::makeFloat(2.71828182845904523536));
        env.define("INF", XObject::makeFloat(std::numeric_limits<double>::infinity()));
        for (const auto &[name, def] : errorClasses_)
        {
            env.define(name, XObject::makeStructDef(def));
        }
    }

    // ========================================================================
    // Statement execution
    // ========================================================================

    void Interpreter::exec(const Stmt *stmt)
    {
        // ── Step-through debug check (Phase 9) ──────────────────
        if (trace_ && trace_->debugIPC && trace_->enabled)
        {
            bool shouldPause = false;
            int stmtLine = stmt->line;
            int currentDepth = (int)trace_->callStack().size();

            // Check IDE-set breakpoints
            if (trace_->hasBreakpoint(stmtLine))
            {
                shouldPause = true;
                std::string bpType = trace_->breakpointType(stmtLine);
                if (bpType == "snapshot")
                {
                    trace_->takeSnapshot("ide_bp_" + std::to_string(stmtLine),
                                         stmtLine, currentEnv_.get(), trace_->callStack());
                }
            }

            // Check stepping state
            if (trace_->stepping)
            {
                if (trace_->stepOutDepth >= 0)
                {
                    // Step out: only pause when call depth <= target
                    if (currentDepth <= trace_->stepOutDepth)
                    {
                        shouldPause = true;
                        trace_->stepOutDepth = -1;
                        trace_->stepOverDepth = -1;
                    }
                }
                else if (trace_->stepOverDepth >= 0)
                {
                    // Step over: only pause when call depth <= the depth at step-over time
                    if (currentDepth <= trace_->stepOverDepth)
                    {
                        shouldPause = true;
                        trace_->stepOverDepth = -1;
                    }
                }
                else
                {
                    // Step into (or initial pause): always pause
                    shouldPause = true;
                }
            }

            if (shouldPause)
            {
                trace_->stepping = true;

                // Build state JSON and send to IDE
                std::string varsJSON = serializeVisibleVars();
                std::string stackJSON = serializeCallStack();
                std::string stateMsg = DebugIPC::buildStateJSON(
                    "paused", stmtLine, trace_->currentSequence(),
                    currentDepth, varsJSON, stackJSON);
                trace_->debugIPC->send(stateMsg);

                // Block until IDE sends an execution command (continue/step/stop).
                // Non-execution commands (add/remove breakpoint, watch) are handled
                // in a loop so the interpreter stays paused.
                bool gotExecCmd = false;
                while (!gotExecCmd)
                {
                    std::string response = trace_->debugIPC->recv();
                    if (response.empty())
                        break; // connection lost
                    auto msg = DebugIPC::parseCommand(response);
                    switch (msg.cmd)
                    {
                    case DebugCmd::Continue:
                        trace_->stepping = false;
                        trace_->stepInto = false;
                        trace_->stepOverDepth = -1;
                        trace_->stepOutDepth = -1;
                        gotExecCmd = true;
                        break;
                    case DebugCmd::StepOver:
                        trace_->stepping = true;
                        trace_->stepInto = false;
                        trace_->stepOverDepth = currentDepth; // pause at same or shallower depth
                        trace_->stepOutDepth = -1;
                        gotExecCmd = true;
                        break;
                    case DebugCmd::StepInto:
                        trace_->stepping = true;
                        trace_->stepInto = true;
                        trace_->stepOverDepth = -1; // no depth restriction
                        trace_->stepOutDepth = -1;
                        gotExecCmd = true;
                        break;
                    case DebugCmd::StepOut:
                        trace_->stepping = true;
                        trace_->stepInto = false;
                        trace_->stepOverDepth = -1;
                        trace_->stepOutDepth = currentDepth - 1; // pause when we return to caller
                        gotExecCmd = true;
                        break;
                    case DebugCmd::Stop:
                        throw RuntimeError("Debug session stopped by user", stmtLine);
                    case DebugCmd::AddBreakpoint:
                        trace_->ideBreakpoints[msg.line] = msg.type.empty() ? "pause" : msg.type;
                        // Stay paused — loop for the next command
                        break;
                    case DebugCmd::RemoveBreakpoint:
                        trace_->ideBreakpoints.erase(msg.line);
                        // Stay paused — loop for the next command
                        break;
                    case DebugCmd::AddWatch:
                    case DebugCmd::RemoveWatch:
                        // TODO: handle watch add/remove
                        break;
                    default:
                        break;
                    }
                }
            }

            // Process any pending non-blocking IPC commands (breakpoint add/remove while running)
            if (!trace_->stepping && trace_->debugIPC->isConnected())
            {
                while (trace_->debugIPC->poll(0))
                {
                    std::string cmd = trace_->debugIPC->recv();
                    if (cmd.empty())
                        break;
                    auto msg = DebugIPC::parseCommand(cmd);
                    if (msg.cmd == DebugCmd::AddBreakpoint)
                        trace_->ideBreakpoints[msg.line] = msg.type.empty() ? "pause" : msg.type;
                    else if (msg.cmd == DebugCmd::RemoveBreakpoint)
                        trace_->ideBreakpoints.erase(msg.line);
                    else if (msg.cmd == DebugCmd::Stop)
                        throw RuntimeError("Debug session stopped by user", stmt->line);
                }
            }
        }

        if (auto *p = dynamic_cast<const Assignment *>(stmt))
            return execAssignment(p);
        if (auto *p = dynamic_cast<const IfStmt *>(stmt))
            return execIf(p);
        if (auto *p = dynamic_cast<const ForStmt *>(stmt))
            return execFor(p);
        if (auto *p = dynamic_cast<const WhileStmt *>(stmt))
            return execWhile(p);
        if (auto *p = dynamic_cast<const FnDef *>(stmt))
            return execFnDef(p);
        if (auto *p = dynamic_cast<const GiveStmt *>(stmt))
            return execGive(p);
        if (auto *p = dynamic_cast<const BreakStmt *>(stmt))
        {
            if (p->value)
            {
                XObject val = eval(p->value.get());
                throw BreakSignal{std::move(val), true, p->line};
            }
            throw BreakSignal{{}, false, p->line};
        }
        if (auto *p = dynamic_cast<const ContinueStmt *>(stmt))
            throw ContinueSignal{p->line};
        if (auto *p = dynamic_cast<const ExprStmt *>(stmt))
            return execExprStmt(p);
        if (auto *p = dynamic_cast<const BringStmt *>(stmt))
            return execBring(p);
        if (auto *p = dynamic_cast<const ModuleDef *>(stmt))
            return execModuleDef(p);
        if (auto *p = dynamic_cast<const ExportDecl *>(stmt))
            return execExportDecl(p);
        if (auto *p = dynamic_cast<const TryCatchStmt *>(stmt))
            return execTryCatch(p);
        if (auto *p = dynamic_cast<const ThrowStmt *>(stmt))
            return execThrow(p);
        if (auto *p = dynamic_cast<const InCaseStmt *>(stmt))
            return execInCase(p);
        if (auto *p = dynamic_cast<const LetStmt *>(stmt))
            return execLet(p);
        if (auto *p = dynamic_cast<const LoopStmt *>(stmt))
            return execLoop(p);
        if (auto *p = dynamic_cast<const DoWhileStmt *>(stmt))
            return execDoWhile(p);
        if (auto *p = dynamic_cast<const DestructuringAssignment *>(stmt))
            return execDestructuring(p);
        if (auto *p = dynamic_cast<const EnumDef *>(stmt))
            return execEnumDef(p);
        if (auto *p = dynamic_cast<const DecoratedFnDef *>(stmt))
            return execDecoratedFnDef(p);
        if (auto *p = dynamic_cast<const DecoratedClassDef *>(stmt))
            return execDecoratedClassDef(p);

        // ── Debug/trace decorator statements (Phase 5) ──────
        if (auto *p = dynamic_cast<const DebugToggleStmt *>(stmt))
        {
            if (trace_)
                trace_->enabled = p->enable;
            return;
        }
        if (auto *p = dynamic_cast<const DebugSampleStmt *>(stmt))
        {
            if (trace_)
                trace_->setSampling(p->sampleSize);
            return;
        }
        if (auto *p = dynamic_cast<const BreakpointStmt *>(stmt))
        {
            if (trace_ && trace_->enabled)
            {
                // Conditional breakpoint: check condition first
                if (p->condition)
                {
                    XObject condVal = eval(p->condition.get());
                    if (!condVal.truthy())
                        return; // condition not met, skip
                }
                // Take a snapshot of all visible variables
                trace_->takeSnapshot(
                    p->name.empty() ? ("bp_line_" + std::to_string(p->line)) : p->name,
                    p->line, currentEnv_.get(), trace_->callStack());
                // Pause mode: block execution
                if (p->isPause)
                {
                    trace_->emit(TraceEvent::BREAKPOINT_HIT, p->line,
                                 p->name.empty() ? "pause" : p->name,
                                 "", "", "", "pause", p->line);
                    if (p->pauseSeconds > 0)
                    {
                        // Timed pause: sleep for N seconds
                        std::this_thread::sleep_for(std::chrono::seconds(p->pauseSeconds));
                    }
                    else if (trace_->debugIPC && trace_->debugIPC->isConnected())
                    {
                        // IPC pause: activate stepping, exec() loop handles resume
                        trace_->stepping = true;
                    }
                    else
                    {
                        // Fallback: wait for input on stdin
                        std::string dummy;
                        std::getline(std::cin, dummy);
                    }
                }
            }
            return;
        }
        if (auto *p = dynamic_cast<const WatchStmt *>(stmt))
        {
            if (trace_)
            {
                // Extract variable dependencies from the parsed expression
                std::unordered_set<std::string> deps;
                if (p->parsed)
                    collectExprDeps(p->parsed.get(), deps);
                trace_->addWatch(p->expression, p->parsed.get(), deps);
            }
            return;
        }
        if (auto *p = dynamic_cast<const CheckpointStmt *>(stmt))
        {
            if (trace_ && trace_->enabled)
            {
                trace_->takeSnapshot(p->name, p->line, currentEnv_.get(), trace_->callStack());
                trace_->emit(TraceEvent::CHECKPOINT_SAVED, p->line, p->name);
            }
            return;
        }
        if (auto *p = dynamic_cast<const TrackStmt *>(stmt))
        {
            if (trace_)
            {
                auto &filter = trace_->filter();
                if (p->isNotrack)
                {
                    for (auto &v : p->vars)
                        filter.notrackVars.insert(v);
                    for (auto &f : p->fns)
                        filter.notrackFns.insert(f);
                    for (auto &c : p->classes)
                        filter.notrackClasses.insert(c);
                    for (auto &o : p->objs)
                        filter.notrackObjs.insert(o);
                }
                else
                {
                    for (auto &v : p->vars)
                        filter.trackVars.insert(v);
                    for (auto &f : p->fns)
                        filter.trackFns.insert(f);
                    for (auto &c : p->classes)
                        filter.trackClasses.insert(c);
                    for (auto &o : p->objs)
                        filter.trackObjs.insert(o);
                    for (auto &cat : p->categories)
                    {
                        if (cat == "loop")
                        {
                            filter.trackLoopFor = true;
                            filter.trackLoopWhile = true;
                        }
                        else if (cat == "for")
                            filter.trackLoopFor = true;
                        else if (cat == "while")
                            filter.trackLoopWhile = true;
                        else if (cat == "conditions")
                            filter.trackConditions = true;
                        else if (cat == "scope")
                            filter.trackScope = true;
                        else if (cat == "imports")
                            filter.trackImports = true;
                        else if (cat == "returns")
                            filter.trackReturns = true;
                        else if (cat == "calls")
                            filter.trackCalls = true;
                        else if (cat == "mutations")
                            filter.trackMutations = true;
                        else if (cat == "types")
                            filter.trackTypes = true;
                        else if (cat == "perf")
                            filter.trackPerf = true;
                        else if (cat == "recursion")
                            filter.trackRecursion = true;
                    }
                }
            }
            return;
        }
        // @profile fn myFunc — register function for profiling
        if (auto *p = dynamic_cast<const ProfileStmt *>(stmt))
        {
            if (trace_)
            {
                if (!p->targetFn.empty())
                {
                    trace_->enableProfiling(p->targetFn);
                }
                // else: profile next statement (handled inline below)
            }
            return;
        }
        // @log "message" / @log when EXPR "message" — conditional logging
        if (auto *p = dynamic_cast<const LogStmt *>(stmt))
        {
            // Check condition (if any)
            if (p->condition)
            {
                XObject condVal = eval(p->condition.get());
                if (!condVal.truthy())
                    return; // condition not met, skip log
            }
            // Interpolate {varName} placeholders in message
            std::string msg = p->message;
            size_t pos = 0;
            while ((pos = msg.find('{', pos)) != std::string::npos)
            {
                size_t end = msg.find('}', pos);
                if (end == std::string::npos)
                    break;
                std::string varName = msg.substr(pos + 1, end - pos - 1);
                std::string replacement;
                try
                {
                    XObject val = currentEnv_->get(varName, p->line);
                    replacement = val.toString();
                }
                catch (...)
                {
                    replacement = "<undefined>";
                }
                msg.replace(pos, end - pos + 1, replacement);
                pos += replacement.size();
            }
            // Print the log message
            std::cout << "[LOG] " << msg << std::endl;
            // Also emit trace event if tracing is on
            if (trace_ && trace_->enabled)
            {
                trace_->emit(TraceEvent::LOG_MESSAGE, p->line, "log", "", msg);
            }
            return;
        }
        // ── End debug/trace statements ──────────────────────
        if (auto *p = dynamic_cast<const StructDef *>(stmt))
            return execStructDef(p);
        if (auto *p = dynamic_cast<const ClassDef *>(stmt))
            return execClassDef(p);
        if (auto *p = dynamic_cast<const InterfaceDef *>(stmt))
            return execInterfaceDef(p);
        if (auto *p = dynamic_cast<const ImmutableBinding *>(stmt))
        {
            XObject value = eval(p->value.get());
            if (trace_ && trace_->enabled)
                trace_->emitVar(TraceEvent::VAR_BORN, p->line, p->name,
                                std::string(xtype_name(value.type())), value.toString(),
                                "be", p->line);
            currentEnv_->defineImmutable(p->name, std::move(value));
            return;
        }
        if (auto *p = dynamic_cast<const MemberAssignment *>(stmt))
            return execMemberAssignment(p);
        if (auto *p = dynamic_cast<const IndexAssignment *>(stmt))
            return execIndexAssignment(p);
    }

    void Interpreter::execBlock(const std::vector<StmtPtr> &stmts, std::shared_ptr<Environment> env)
    {
        auto savedEnv = currentEnv_;
        currentEnv_ = std::move(env);
        try
        {
            for (const auto &stmt : stmts)
            {
                exec(stmt.get());

                // Evaluate dirty watches after each statement
                if (trace_ && trace_->enabled && trace_->hasDirtyWatches())
                {
                    auto &watches = trace_->watches();
                    for (size_t wi = 0; wi < watches.size(); ++wi)
                    {
                        auto &w = watches[wi];
                        if (!w.dirty)
                            continue;
                        w.dirty = false;
                        if (w.parsed)
                        {
                            try
                            {
                                XObject val = eval(w.parsed);
                                bool nowTrue = val.truthy();
                                if (nowTrue && !w.lastValue)
                                {
                                    // false → true transition: emit WATCH_TRIGGERED
                                    trace_->emit(TraceEvent::WATCH_TRIGGERED,
                                                 stmt->line, w.expression,
                                                 "", val.toString(),
                                                 "", "watch", stmt->line);
                                }
                                w.lastValue = nowTrue;
                            }
                            catch (...)
                            {
                                // Watch expression failed — ignore silently
                            }
                        }
                    }
                }
            }
        }
        catch (...)
        {
            currentEnv_ = savedEnv;
            throw;
        }
        currentEnv_ = savedEnv;
    }

    void Interpreter::execAssignment(const Assignment *node)
    {
        XObject value = eval(node->value.get());

        // Trace: variable birth or change
        if (trace_ && trace_->enabled)
        {
            bool exists = currentEnv_->has(node->name);
            TraceEvent ev = exists ? TraceEvent::VAR_CHANGED : TraceEvent::VAR_BORN;
            trace_->emitVar(ev, node->line, node->name,
                            std::string(xtype_name(value.type())), value.toString(),
                            "assignment", node->line);
        }

        currentEnv_->set(node->name, std::move(value), node->line);
    }

    void Interpreter::execIf(const IfStmt *node)
    {
        // Check main if condition
        bool mainCond = eval(node->condition.get()).truthy();
        if (trace_ && trace_->enabled)
            trace_->emit(mainCond ? TraceEvent::BRANCH_IF : TraceEvent::BRANCH_SKIPPED,
                         node->line, "if", "", "", mainCond ? "taken" : "skipped",
                         "if", node->line);
        if (mainCond)
        {
            auto blockEnv = std::make_shared<Environment>(currentEnv_);
            execBlock(node->body, blockEnv);
            return;
        }

        // Check elif clauses
        for (const auto &elif : node->elifs)
        {
            bool elifCond = eval(elif.condition.get()).truthy();
            if (trace_ && trace_->enabled)
                trace_->emit(elifCond ? TraceEvent::BRANCH_ELIF : TraceEvent::BRANCH_SKIPPED,
                             elif.line, "elif", "", "", elifCond ? "taken" : "skipped",
                             "elif", elif.line);
            if (elifCond)
            {
                auto blockEnv = std::make_shared<Environment>(currentEnv_);
                execBlock(elif.body, blockEnv);
                return;
            }
        }

        // Else clause
        if (!node->elseBody.empty())
        {
            if (trace_ && trace_->enabled)
                trace_->emit(TraceEvent::BRANCH_ELSE, node->line, "else",
                             "", "", "taken", "else", node->line);
            auto blockEnv = std::make_shared<Environment>(currentEnv_);
            execBlock(node->elseBody, blockEnv);
        }
    }

    // ---- Shared helpers for for-loop iteration ----------------------------

    std::vector<XObject> Interpreter::materializeIterable(XObject &src, int line)
    {
        src = normalizeIterableSource(src, line);

        if (src.isList())
        {
            auto lk = src.lock();
            return src.asList();
        }
        if (src.isTuple())
        {
            auto &tup = src.asTuple();
            return std::vector<XObject>(tup.begin(), tup.end());
        }
        if (src.isMap())
        {
            std::vector<std::pair<XObject, XObject>> entries;
            {
                auto lk = src.lock();
                entries.reserve(src.asMap().size());
                for (auto it = src.asMap().begin(); it.valid(); it.next())
                    entries.emplace_back(it.key(), it.value());
            }
            std::vector<XObject> items;
            items.reserve(entries.size());
            for (auto &kv : entries)
            {
                std::vector<XObject> pair;
                pair.push_back(kv.first.clone());
                pair.push_back(kv.second.clone());
                items.push_back(XObject::makeList(std::move(pair)));
            }
            return items;
        }
        if (src.isSet())
        {
            auto lk = src.lock();
            return src.asSet().elements();
        }
        if (src.isFrozenSet())
            return src.asFrozenSet().elements();
        if (src.isString())
        {
            std::vector<XObject> chars;
            for (char c : src.asString())
                chars.push_back(XObject::makeString(std::string(1, c)));
            return chars;
        }
        if (isLazyIterableSource(src))
        {
            std::vector<XObject> items;
            while (true)
            {
                auto [done, val] = nextLazyIterableValue(src, line);
                if (done)
                    break;
                items.push_back(std::move(val));
            }
            return items;
        }
        if (src.isInstance())
        {
            throw IterationError("'" + src.asInstance().typeName +
                                     "' is not iterable (no __iter__ or __next__ method defined)",
                                 line);
        }

        throw TypeError("for..in requires a list, tuple, map, set, string, generator, or iterable instance, got " +
                            std::string(xtype_name(src.type())),
                        line);
    }

    std::pair<bool, XObject> Interpreter::nextGeneratorValue(XObject &src, int /*line*/)
    {
        auto &gen = src.asGeneratorMut();
        XObject val = XObject::makeNone();
        bool done = gen.state->advance(output_, val, streamOutput_);
        return {done, std::move(val)};
    }

    XObject Interpreter::normalizeIterableSource(XObject src, int line)
    {
        auto hasNext = [&](const XObject &obj)
        {
            if (!obj.isInstance() || !obj.asInstance().structDef)
                return false;
            auto [mi, _] = obj.asInstance().structDef->findMethodWithOwner("__next__");
            return mi != nullptr;
        };

        if (src.isInstance())
        {
            XObject iterResult;
            std::vector<XObject> iterArgs;
            if (callMagicMethod(src, "__iter__", iterArgs, line, iterResult))
            {
                if (iterResult.isList() || iterResult.isTuple() || iterResult.isGenerator())
                    return iterResult;
                if (hasNext(iterResult))
                    return iterResult;
                throw TypeError("__iter__ must return a list, tuple, generator, or iterator object, got " +
                                    std::string(xtype_name(iterResult.type())),
                                line);
            }
            if (hasNext(src))
                return src;
        }

        return src;
    }

    bool Interpreter::isLazyIterableSource(const XObject &src) const
    {
        if (src.isGenerator())
            return true;
        if (!src.isInstance() || !src.asInstance().structDef)
            return false;
        auto [mi, _] = src.asInstance().structDef->findMethodWithOwner("__next__");
        return mi != nullptr;
    }

    std::pair<bool, XObject> Interpreter::nextLazyIterableValue(XObject &src, int line)
    {
        if (src.isGenerator())
            return nextGeneratorValue(src, line);

        if (src.isInstance())
        {
            XObject result;
            std::vector<XObject> args;
            try
            {
                if (!callMagicMethod(src, "__next__", args, line, result))
                    throw IterationError("iterator object has no __next__ method", line);
                return {false, std::move(result)};
            }
            catch (const IterationError &)
            {
                return {true, XObject::makeNone()};
            }
        }

        throw TypeError("value is not a lazy iterable source", line);
    }

    void Interpreter::execFor(const ForStmt *node)
    {
        // ---- Evaluate all source iterables ----
        std::vector<XObject> sources;
        for (const auto &iterExpr : node->iterables)
            sources.push_back(normalizeIterableSource(eval(iterExpr.get()), node->line));

        const size_t numTargets = node->varNames.size();
        const size_t numSources = sources.size();

        auto loopEnv = std::make_shared<Environment>(currentEnv_);
        auto savedEnv = currentEnv_;
        currentEnv_ = loopEnv;

        int forIterIndex = 0;

        // ================================================================
        // FAST PATH: single generator source → lazy iteration
        // Generators are consumed one value at a time, enabling infinite
        // sequences, memory-efficient streaming, and proper break semantics.
        // ================================================================
        bool singleLazy = (numSources == 1 && isLazyIterableSource(sources[0]));

        // Also check for parallel lazy iterables (all sources are lazy)
        bool allLazy = true;
        for (auto &s : sources)
            if (!isLazyIterableSource(s))
            {
                allLazy = false;
                break;
            }

        if (singleLazy || (numSources > 1 && allLazy))
        {
            // Trace: for-loop start (unknown length)
            if (trace_ && trace_->enabled && trace_->filter().trackLoopFor)
            {
                std::string varList;
                for (size_t v = 0; v < node->varNames.size(); ++v)
                {
                    if (v > 0)
                        varList += ",";
                    varList += node->varNames[v];
                }
                trace_->emit(TraceEvent::LOOP_STARTED, node->line, "for:" + varList,
                             "", "?", "generator iteration", "for", node->line);
            }

            try
            {
                while (true)
                {
                    if (singleLazy && numTargets == 1 && !node->hasRest)
                    {
                        // Simple: for x in gen
                        auto [done, val] = nextLazyIterableValue(sources[0], node->line);
                        if (done)
                            break;
                        loopEnv->define(node->varNames[0], std::move(val));
                    }
                    else if (singleLazy)
                    {
                        // Destructuring: for a, b in gen (each yield is a list/tuple)
                        auto [done, elem] = nextLazyIterableValue(sources[0], node->line);
                        if (done)
                            break;
                        std::vector<XObject> inner;
                        if (elem.isList())
                            inner = elem.asList();
                        else if (elem.isTuple())
                        {
                            auto &tup = elem.asTuple();
                            inner = std::vector<XObject>(tup.begin(), tup.end());
                        }
                        else
                        {
                            throw TypeError("Cannot destructure " + std::string(xtype_name(elem.type())) +
                                                " in for loop; expected list or tuple",
                                            node->line);
                        }
                        for (size_t t = 0; t < numTargets && t < inner.size(); t++)
                            loopEnv->define(node->varNames[t], inner[t]);
                        for (size_t t = inner.size(); t < numTargets; t++)
                            loopEnv->define(node->varNames[t], XObject::makeNone());
                        if (node->hasRest)
                        {
                            std::vector<XObject> rest;
                            for (size_t t = numTargets; t < inner.size(); t++)
                                rest.push_back(inner[t]);
                            loopEnv->define(node->restName, XObject::makeList(std::move(rest)));
                        }
                    }
                    else
                    {
                        // Parallel generators: for a, b in gen1, gen2
                        bool anyDone = false;
                        std::vector<XObject> vals;
                        for (size_t s = 0; s < numSources; s++)
                        {
                            auto [done, val] = nextLazyIterableValue(sources[s], node->line);
                            if (done)
                            {
                                anyDone = true;
                                break;
                            }
                            vals.push_back(std::move(val));
                        }
                        if (anyDone)
                            break;
                        for (size_t t = 0; t < numTargets && t < vals.size(); t++)
                            loopEnv->define(node->varNames[t], vals[t]);
                        if (node->hasRest && vals.size() > numTargets)
                        {
                            std::vector<XObject> rest;
                            for (size_t t = numTargets; t < vals.size(); t++)
                                rest.push_back(vals[t]);
                            loopEnv->define(node->restName, XObject::makeList(std::move(rest)));
                        }
                        else if (node->hasRest)
                            loopEnv->define(node->restName, XObject::makeList({}));
                    }

                    // Trace: each iteration
                    if (trace_ && trace_->enabled && trace_->filter().trackLoopFor)
                        trace_->emit(TraceEvent::LOOP_ITERATION, node->line,
                                     "for", "int", std::to_string(forIterIndex),
                                     "iteration " + std::to_string(forIterIndex),
                                     "for", node->line);
                    forIterIndex++;

                    try
                    {
                        for (const auto &stmt : node->body)
                            exec(stmt.get());
                    }
        catch (const BreakSignal &bs)
                    {
                        if (bs.hasValue)
                            throw RuntimeError("Cannot use 'break VALUE' in a statement-mode for loop; "
                                               "use expression-mode (x = for ...) to capture values",
                                               node->line);
                        if (trace_ && trace_->enabled && trace_->filter().trackLoopFor)
                            trace_->emit(TraceEvent::LOOP_BROKE, node->line, "for",
                                         "", std::to_string(forIterIndex),
                                         "break at iteration " + std::to_string(forIterIndex),
                                         "break", node->line);
                        break;
                    }
                    catch (const ContinueSignal &)
                    {
                        continue;
                    }
                }
            }
            catch (...)
            {
                currentEnv_ = savedEnv;
                throw;
            }

            if (trace_ && trace_->enabled && trace_->filter().trackLoopFor)
                trace_->emit(TraceEvent::LOOP_COMPLETED, node->line, "for",
                             "", std::to_string(forIterIndex),
                             std::to_string(forIterIndex) + " iterations completed",
                             "for", node->line);

            currentEnv_ = savedEnv;
            return;
        }

        // ================================================================
        // MATERIALIZED PATH: non-generator sources (lists, tuples, etc.)
        // Sources are converted to vectors; generators in mixed sources are
        // drained via materializeIterable() which calls nextGeneratorValue().
        // ================================================================
        std::vector<std::vector<XObject>> allItems;
        for (size_t i = 0; i < sources.size(); i++)
            allItems.push_back(materializeIterable(sources[i], node->line));

        // Determine iteration count (zip semantics: shortest)
        size_t iterCount = 0;
        if (!allItems.empty())
        {
            iterCount = allItems[0].size();
            for (size_t i = 1; i < allItems.size(); i++)
                iterCount = std::min(iterCount, allItems[i].size());
        }

        // Trace: for-loop start
        if (trace_ && trace_->enabled && trace_->filter().trackLoopFor)
        {
            std::string varList;
            for (size_t v = 0; v < node->varNames.size(); ++v)
            {
                if (v > 0)
                    varList += ",";
                varList += node->varNames[v];
            }
            trace_->emit(TraceEvent::LOOP_STARTED, node->line, "for:" + varList,
                         "", std::to_string(iterCount),
                         std::to_string(iterCount) + " iterations",
                         "for", node->line);
        }

        try
        {
            for (size_t i = 0; i < iterCount; i++)
            {
                // Trace: each iteration
                if (trace_ && trace_->enabled && trace_->filter().trackLoopFor)
                    trace_->emit(TraceEvent::LOOP_ITERATION, node->line,
                                 "for", "int", std::to_string(i),
                                 "iteration " + std::to_string(i) + "/" + std::to_string(iterCount),
                                 "for", node->line);
                forIterIndex++;

                if (numSources == 1 && numTargets == 1 && !node->hasRest)
                {
                    // Simple case: for x in list
                    loopEnv->define(node->varNames[0], allItems[0][i]);
                }
                else if (numSources > 1)
                {
                    // Parallel iteration: for a, b in list1, list2
                    for (size_t t = 0; t < numTargets && t < numSources; t++)
                        loopEnv->define(node->varNames[t], allItems[t][i]);
                    if (node->hasRest && numSources > numTargets)
                    {
                        std::vector<XObject> rest;
                        for (size_t t = numTargets; t < numSources; t++)
                            rest.push_back(allItems[t][i]);
                        loopEnv->define(node->restName, XObject::makeList(std::move(rest)));
                    }
                    else if (node->hasRest)
                    {
                        loopEnv->define(node->restName, XObject::makeList({}));
                    }
                }
                else
                {
                    // Single source, multiple targets: destructuring
                    const XObject &elem = allItems[0][i];
                    std::vector<XObject> inner;
                    if (elem.isList())
                        inner = elem.asList();
                    else if (elem.isTuple())
                    {
                        auto &tup = elem.asTuple();
                        inner = std::vector<XObject>(tup.begin(), tup.end());
                    }
                    else
                    {
                        throw TypeError("Cannot destructure " + std::string(xtype_name(elem.type())) +
                                            " in for loop; expected list or tuple",
                                        node->line);
                    }

                    for (size_t t = 0; t < numTargets && t < inner.size(); t++)
                        loopEnv->define(node->varNames[t], inner[t]);
                    for (size_t t = inner.size(); t < numTargets; t++)
                        loopEnv->define(node->varNames[t], XObject::makeNone());

                    if (node->hasRest)
                    {
                        std::vector<XObject> rest;
                        for (size_t t = numTargets; t < inner.size(); t++)
                            rest.push_back(inner[t]);
                        loopEnv->define(node->restName, XObject::makeList(std::move(rest)));
                    }
                }

                try
                {
                    for (const auto &stmt : node->body)
                    {
                        exec(stmt.get());
                    }
                }
        catch (const BreakSignal &bs)
                {
                    if (bs.hasValue)
                        throw RuntimeError("Cannot use 'break VALUE' in a statement-mode for loop; "
                                           "use expression-mode (x = for ...) to capture values",
                                           node->line);
                    if (trace_ && trace_->enabled && trace_->filter().trackLoopFor)
                        trace_->emit(TraceEvent::LOOP_BROKE, node->line, "for",
                                     "", std::to_string(forIterIndex),
                                     "break at iteration " + std::to_string(forIterIndex),
                                     "break", node->line);
                    break;
                }
                catch (const ContinueSignal &)
                {
                    continue;
                }
            }
        }
        catch (...)
        {
            currentEnv_ = savedEnv;
            throw;
        }

        // Trace: for-loop completed
        if (trace_ && trace_->enabled && trace_->filter().trackLoopFor)
            trace_->emit(TraceEvent::LOOP_COMPLETED, node->line, "for",
                         "", std::to_string(forIterIndex),
                         std::to_string(forIterIndex) + " iterations completed",
                         "for", node->line);

        currentEnv_ = savedEnv;
    }

    void Interpreter::execWhile(const WhileStmt *node)
    {
        auto loopEnv = std::make_shared<Environment>(currentEnv_);
        auto savedEnv = currentEnv_;
        currentEnv_ = loopEnv;

        // Trace: while-loop start
        if (trace_ && trace_->enabled && trace_->filter().trackLoopWhile)
            trace_->emit(TraceEvent::LOOP_STARTED, node->line, "while",
                         "", "", "while loop", "while", node->line);

        int whileIterIndex = 0;
        try
        {
            while (eval(node->condition.get()).truthy())
            {
                // Trace: each iteration
                if (trace_ && trace_->enabled && trace_->filter().trackLoopWhile)
                    trace_->emit(TraceEvent::LOOP_ITERATION, node->line,
                                 "while", "int", std::to_string(whileIterIndex),
                                 "iteration " + std::to_string(whileIterIndex),
                                 "while", node->line);
                whileIterIndex++;

                try
                {
                    for (const auto &stmt : node->body)
                    {
                        exec(stmt.get());
                    }
                }
        catch (const BreakSignal &bs)
                {
                    if (bs.hasValue)
                        throw RuntimeError("Cannot use 'break VALUE' in a statement-mode while loop; "
                                           "use expression-mode (x = while ...) to capture values",
                                           node->line);
                    // Trace: loop broke
                    if (trace_ && trace_->enabled && trace_->filter().trackLoopWhile)
                        trace_->emit(TraceEvent::LOOP_BROKE, node->line, "while",
                                     "", std::to_string(whileIterIndex),
                                     "break at iteration " + std::to_string(whileIterIndex),
                                     "break", node->line);
                    break;
                }
                catch (const ContinueSignal &)
                {
                    continue;
                }
            }
        }
        catch (...)
        {
            currentEnv_ = savedEnv;
            throw;
        }

        // Trace: while-loop completed
        if (trace_ && trace_->enabled && trace_->filter().trackLoopWhile)
            trace_->emit(TraceEvent::LOOP_COMPLETED, node->line, "while",
                         "", std::to_string(whileIterIndex),
                         std::to_string(whileIterIndex) + " iterations completed",
                         "while", node->line);

        currentEnv_ = savedEnv;
    }

    // ============================================================
    // Infinite loop statement:  loop : BLOCK ;
    // ============================================================

    // ============================================================
    // @safe_loop analysis
    // ============================================================
    // Heuristic static check: verifies whether the loop body contains a reachable
    // break, return (give), or throw statement belonging to this loop.
    // Note: this is a heuristic, not a termination proof.

    enum class ConstBool
    {
        Unknown,
        True,
        False
    };

    static ConstBool evalConstCondition(const Expr *expr)
    {
        if (!expr)
            return ConstBool::Unknown;

        if (auto *b = dynamic_cast<const BoolLiteral *>(expr))
            return b->value ? ConstBool::True : ConstBool::False;

        if (auto *i = dynamic_cast<const IntLiteral *>(expr))
            return i->value != 0 ? ConstBool::True : ConstBool::False;

        if (auto *f = dynamic_cast<const FloatLiteral *>(expr))
            return f->value != 0.0 ? ConstBool::True : ConstBool::False;

        if (auto *s = dynamic_cast<const StringLiteral *>(expr))
            return !s->value.empty() ? ConstBool::True : ConstBool::False;

        if (dynamic_cast<const NoneLiteral *>(expr))
            return ConstBool::False;

        if (auto *u = dynamic_cast<const UnaryExpr *>(expr))
        {
            if (u->op == "!" || u->op == "not")
            {
                ConstBool inner = evalConstCondition(u->operand.get());
                if (inner == ConstBool::True)
                    return ConstBool::False;
                if (inner == ConstBool::False)
                    return ConstBool::True;
            }
            return ConstBool::Unknown;
        }

        if (auto *bin = dynamic_cast<const BinaryExpr *>(expr))
        {
            if (bin->op == "&&" || bin->op == "and")
            {
                ConstBool l = evalConstCondition(bin->left.get());
                ConstBool r = evalConstCondition(bin->right.get());
                if (l == ConstBool::False || r == ConstBool::False)
                    return ConstBool::False;
                if (l == ConstBool::True && r == ConstBool::True)
                    return ConstBool::True;
                return ConstBool::Unknown;
            }
            if (bin->op == "||" || bin->op == "or")
            {
                ConstBool l = evalConstCondition(bin->left.get());
                ConstBool r = evalConstCondition(bin->right.get());
                if (l == ConstBool::True || r == ConstBool::True)
                    return ConstBool::True;
                if (l == ConstBool::False && r == ConstBool::False)
                    return ConstBool::False;
                return ConstBool::Unknown;
            }

            auto *li = dynamic_cast<const IntLiteral *>(bin->left.get());
            auto *ri = dynamic_cast<const IntLiteral *>(bin->right.get());
            if (li && ri)
            {
                int64_t lv = li->value;
                int64_t rv = ri->value;
                if (bin->op == "==") return lv == rv ? ConstBool::True : ConstBool::False;
                if (bin->op == "!=") return lv != rv ? ConstBool::True : ConstBool::False;
                if (bin->op == "<")  return lv < rv  ? ConstBool::True : ConstBool::False;
                if (bin->op == "<=") return lv <= rv ? ConstBool::True : ConstBool::False;
                if (bin->op == ">")  return lv > rv  ? ConstBool::True : ConstBool::False;
                if (bin->op == ">=") return lv >= rv ? ConstBool::True : ConstBool::False;
            }

            auto *lb = dynamic_cast<const BoolLiteral *>(bin->left.get());
            auto *rb = dynamic_cast<const BoolLiteral *>(bin->right.get());
            if (lb && rb)
            {
                if (bin->op == "==") return lb->value == rb->value ? ConstBool::True : ConstBool::False;
                if (bin->op == "!=") return lb->value != rb->value ? ConstBool::True : ConstBool::False;
            }

            auto *ls = dynamic_cast<const StringLiteral *>(bin->left.get());
            auto *rs = dynamic_cast<const StringLiteral *>(bin->right.get());
            if (ls && rs)
            {
                if (bin->op == "==") return ls->value == rs->value ? ConstBool::True : ConstBool::False;
                if (bin->op == "!=") return ls->value != rs->value ? ConstBool::True : ConstBool::False;
            }
        }

        if (auto *cc = dynamic_cast<const ChainedComparisonExpr *>(expr))
        {
            if (cc->operands.size() == 2 && cc->ops.size() == 1)
            {
                auto *li = dynamic_cast<const IntLiteral *>(cc->operands[0].get());
                auto *ri = dynamic_cast<const IntLiteral *>(cc->operands[1].get());
                if (li && ri)
                {
                    int64_t lv = li->value;
                    int64_t rv = ri->value;
                    const auto &op = cc->ops[0];
                    if (op == "==") return lv == rv ? ConstBool::True : ConstBool::False;
                    if (op == "!=") return lv != rv ? ConstBool::True : ConstBool::False;
                    if (op == "<")  return lv < rv  ? ConstBool::True : ConstBool::False;
                    if (op == "<=") return lv <= rv ? ConstBool::True : ConstBool::False;
                    if (op == ">")  return lv > rv  ? ConstBool::True : ConstBool::False;
                    if (op == ">=") return lv >= rv ? ConstBool::True : ConstBool::False;
                }
            }
        }

        return ConstBool::Unknown;
    }

    struct SafeLoopAnalysisResult
    {
        bool hasReachableExit = false;
        bool unconditionalExit = false;
    };

    static SafeLoopAnalysisResult analyzeSafeLoopStmts(const std::vector<StmtPtr> &stmts)
    {
        SafeLoopAnalysisResult result;
        for (const auto &s : stmts)
        {
            if (result.unconditionalExit)
            {
                // Code after an unconditional break/return/throw is unreachable.
                break;
            }

            if (dynamic_cast<const BreakStmt *>(s.get()))
            {
                result.hasReachableExit = true;
                result.unconditionalExit = true;
            }
            else if (dynamic_cast<const GiveStmt *>(s.get()))
            {
                result.hasReachableExit = true;
                result.unconditionalExit = true;
            }
            else if (dynamic_cast<const ThrowStmt *>(s.get()))
            {
                result.hasReachableExit = true;
                result.unconditionalExit = true;
            }
            else if (auto *p = dynamic_cast<const IfStmt *>(s.get()))
            {
                ConstBool ifCond = evalConstCondition(p->condition.get());
                bool anyBranchReachable = false;
                bool allReachableBranchesExit = true;
                bool definitelyExhaustive = false;

                if (ifCond != ConstBool::False)
                {
                    anyBranchReachable = true;
                    auto ifRes = analyzeSafeLoopStmts(p->body);
                    if (ifRes.hasReachableExit)
                        result.hasReachableExit = true;
                    if (!ifRes.unconditionalExit)
                        allReachableBranchesExit = false;
                    if (ifCond == ConstBool::True)
                        definitelyExhaustive = true;
                }

                if (ifCond != ConstBool::True)
                {
                    for (const auto &elif : p->elifs)
                    {
                        ConstBool elifCond = evalConstCondition(elif.condition.get());
                        if (elifCond != ConstBool::False)
                        {
                            anyBranchReachable = true;
                            auto elifRes = analyzeSafeLoopStmts(elif.body);
                            if (elifRes.hasReachableExit)
                                result.hasReachableExit = true;
                            if (!elifRes.unconditionalExit)
                                allReachableBranchesExit = false;
                            if (elifCond == ConstBool::True)
                            {
                                definitelyExhaustive = true;
                                break;
                            }
                        }
                    }

                    if (!definitelyExhaustive)
                    {
                        if (!p->elseBody.empty())
                        {
                            anyBranchReachable = true;
                            auto elseRes = analyzeSafeLoopStmts(p->elseBody);
                            if (elseRes.hasReachableExit)
                                result.hasReachableExit = true;
                            if (!elseRes.unconditionalExit)
                                allReachableBranchesExit = false;
                            definitelyExhaustive = true;
                        }
                        else
                        {
                            allReachableBranchesExit = false;
                        }
                    }
                }

                if (anyBranchReachable && definitelyExhaustive && allReachableBranchesExit)
                {
                    result.unconditionalExit = true;
                }
            }
            else if (auto *p = dynamic_cast<const TryCatchStmt *>(s.get()))
            {
                auto tryRes = analyzeSafeLoopStmts(p->tryBody);
                if (tryRes.hasReachableExit)
                    result.hasReachableExit = true;
                if (!p->finallyBody.empty())
                {
                    auto finRes = analyzeSafeLoopStmts(p->finallyBody);
                    if (finRes.hasReachableExit)
                        result.hasReachableExit = true;
                    if (finRes.unconditionalExit)
                        result.unconditionalExit = true;
                }
            }
            else if (auto *p = dynamic_cast<const InCaseStmt *>(s.get()))
            {
                for (const auto &clause : p->clauses)
                {
                    auto cRes = analyzeSafeLoopStmts(clause.body);
                    if (cRes.hasReachableExit)
                        result.hasReachableExit = true;
                }
                if (!p->elseBody.empty())
                {
                    auto elseRes = analyzeSafeLoopStmts(p->elseBody);
                    if (elseRes.hasReachableExit)
                        result.hasReachableExit = true;
                }
            }
            else if (auto *p = dynamic_cast<const LetStmt *>(s.get()))
            {
                auto letRes = analyzeSafeLoopStmts(p->body);
                if (letRes.hasReachableExit)
                    result.hasReachableExit = true;
                if (letRes.unconditionalExit)
                    result.unconditionalExit = true;
            }
            // Nested loops (ForStmt, WhileStmt, LoopStmt, DoWhileStmt) and
            // function/class definitions are intentionally not descended into.
        }
        return result;
    }

    void Interpreter::execLoop(const LoopStmt *node)
    {
        // (a) Static check: the loop body must contain a reachable break, return or throw
        // belonging to THIS loop. Comment: this is a heuristic, not a termination proof.
        if (node->safeLoop)
        {
            auto analysis = analyzeSafeLoopStmts(node->body);
            if (!analysis.hasReachableExit)
            {
                throw RuntimeError("@safe_loop: loop body does not contain a reachable 'break', 'return', or 'throw' statement belonging to this loop; "
                                   "this would cause an infinite loop",
                                   node->line);
            }
        }

        auto loopEnv = std::make_shared<Environment>(currentEnv_);
        auto savedEnv = currentEnv_;
        currentEnv_ = loopEnv;

        int64_t iterCount = 0;
        try
        {
            while (true)
            {
                // (b) Runtime guard: check max_iterations if specified
                if (node->safeLoop && node->maxIterations >= 0 && iterCount >= node->maxIterations)
                {
                    std::string loc = sourceFile_.empty() ? ("line " + std::to_string(node->line))
                                                          : (sourceFile_ + ":" + std::to_string(node->line));
                    throw RuntimeError("@safe_loop: exceeded maximum iterations (" +
                                           std::to_string(node->maxIterations) + ") in " + loc,
                                       node->line);
                }
                iterCount++;

                try
                {
                    for (const auto &stmt : node->body)
                    {
                        exec(stmt.get());
                    }
                }
        catch (const BreakSignal &bs)
                {
                    if (bs.hasValue)
                        throw RuntimeError("Cannot use 'break VALUE' in a statement-mode loop; "
                                           "use expression-mode (x = loop: ...) to capture values",
                                           node->line);
                    break;
                }
                catch (const ContinueSignal &)
                {
                    continue;
                }
            }
        }
        catch (...)
        {
            currentEnv_ = savedEnv;
            throw;
        }

        currentEnv_ = savedEnv;
    }

    // ============================================================
    // Do-while statement: do : BLOCK ; while CONDITION
    // ============================================================

    void Interpreter::execDoWhile(const DoWhileStmt *node)
    {
        auto loopEnv = std::make_shared<Environment>(currentEnv_);
        auto savedEnv = currentEnv_;
        currentEnv_ = loopEnv;

        try
        {
            do
            {
                try
                {
                    for (const auto &stmt : node->body)
                        exec(stmt.get());
                }
        catch (const BreakSignal &bs)
                {
                    if (bs.hasValue)
                        throw RuntimeError("Cannot use 'break VALUE' in a do-while loop",
                                           node->line);
                    goto done;
                }
                catch (const ContinueSignal &)
                {
                    continue;
                }
            } while (eval(node->condition.get()).truthy());
        done:;
        }
        catch (...)
        {
            currentEnv_ = savedEnv;
            throw;
        }

        currentEnv_ = savedEnv;
    }

    // ============================================================
    // Expression-mode if: if cond: val elif cond: val else: val
    // ============================================================

    XObject Interpreter::evalIfExpr(const IfExpr *node)
    {
        for (const auto &branch : node->branches)
        {
            if (!branch.condition)
            {
                // else branch — always taken
                return eval(branch.value.get());
            }
            if (eval(branch.condition.get()).truthy())
            {
                return eval(branch.value.get());
            }
        }
        // Should not reach here if parser enforced else branch
        return XObject::makeNone();
    }

    // ============================================================
    // Expression-mode for: x = for i in list: BLOCK give DEFAULT ;
    // ============================================================

    XObject Interpreter::evalForExpr(const ForExpr *node)
    {
        std::vector<XObject> sources;
        for (const auto &iterExpr : node->iterables)
            sources.push_back(normalizeIterableSource(eval(iterExpr.get()), node->line));

        const size_t numTargets = node->varNames.size();
        const size_t numSources = sources.size();

        auto loopEnv = std::make_shared<Environment>(currentEnv_);
        auto savedEnv = currentEnv_;
        currentEnv_ = loopEnv;

        XObject result = XObject::makeNone();
        bool gotValue = false;

        // Helper lambda to bind loop variables from a single value (for destructuring)
        auto bindDestructured = [&](XObject elem)
        {
            std::vector<XObject> inner;
            if (elem.isList())
                inner = elem.asList();
            else if (elem.isTuple())
            {
                auto &tup = elem.asTuple();
                inner = std::vector<XObject>(tup.begin(), tup.end());
            }
            else
                throw TypeError("Cannot destructure in for expression", node->line);

            for (size_t t = 0; t < numTargets && t < inner.size(); t++)
                loopEnv->define(node->varNames[t], inner[t]);
            for (size_t t = inner.size(); t < numTargets; t++)
                loopEnv->define(node->varNames[t], XObject::makeNone());
            if (node->hasRest)
            {
                std::vector<XObject> rest;
                for (size_t t = numTargets; t < inner.size(); t++)
                    rest.push_back(inner[t]);
                loopEnv->define(node->restName, XObject::makeList(std::move(rest)));
            }
        };

        // Helper lambda to execute the loop body, returns true if break was hit
        auto runBody = [&]() -> bool
        {
            try
            {
                for (const auto &stmt : node->body)
                    exec(stmt.get());
            }
        catch (const BreakSignal &bs)
            {
                if (bs.hasValue)
                {
                    result = std::move(const_cast<BreakSignal &>(bs).value);
                    gotValue = true;
                }
                return true; // break
            }
            catch (const ContinueSignal &)
            {
                // continue
            }
            return false;
        };

        // Check for generator sources
        bool singleLazy = (numSources == 1 && isLazyIterableSource(sources[0]));
        bool allLazy = true;
        for (auto &s : sources)
            if (!isLazyIterableSource(s))
            {
                allLazy = false;
                break;
            }

        try
        {
            if (singleLazy || (numSources > 1 && allLazy))
            {
                // Lazy generator iteration
                while (true)
                {
                    if (singleLazy && numTargets == 1 && !node->hasRest)
                    {
                        auto [done, val] = nextLazyIterableValue(sources[0], node->line);
                        if (done)
                            break;
                        loopEnv->define(node->varNames[0], std::move(val));
                    }
                    else if (singleLazy)
                    {
                        auto [done, elem] = nextLazyIterableValue(sources[0], node->line);
                        if (done)
                            break;
                        bindDestructured(std::move(elem));
                    }
                    else
                    {
                        // Parallel generators
                        bool anyDone = false;
                        std::vector<XObject> vals;
                        for (size_t s = 0; s < numSources; s++)
                        {
                            auto [done, val] = nextLazyIterableValue(sources[s], node->line);
                            if (done)
                            {
                                anyDone = true;
                                break;
                            }
                            vals.push_back(std::move(val));
                        }
                        if (anyDone)
                            break;
                        for (size_t t = 0; t < numTargets && t < vals.size(); t++)
                            loopEnv->define(node->varNames[t], vals[t]);
                        if (node->hasRest && vals.size() > numTargets)
                        {
                            std::vector<XObject> rest;
                            for (size_t t = numTargets; t < vals.size(); t++)
                                rest.push_back(vals[t]);
                            loopEnv->define(node->restName, XObject::makeList(std::move(rest)));
                        }
                        else if (node->hasRest)
                            loopEnv->define(node->restName, XObject::makeList({}));
                    }
                    if (runBody())
                        break;
                }
            }
            else
            {
                // Materialized iteration
                std::vector<std::vector<XObject>> allItems;
                for (size_t i = 0; i < sources.size(); i++)
                    allItems.push_back(materializeIterable(sources[i], node->line));

                size_t iterCount = 0;
                if (!allItems.empty())
                {
                    iterCount = allItems[0].size();
                    for (size_t i = 1; i < allItems.size(); i++)
                        iterCount = std::min(iterCount, allItems[i].size());
                }

                for (size_t i = 0; i < iterCount; i++)
                {
                    if (numSources == 1 && numTargets == 1 && !node->hasRest)
                    {
                        loopEnv->define(node->varNames[0], allItems[0][i]);
                    }
                    else if (numSources > 1)
                    {
                        for (size_t t = 0; t < numTargets && t < numSources; t++)
                            loopEnv->define(node->varNames[t], allItems[t][i]);
                        if (node->hasRest && numSources > numTargets)
                        {
                            std::vector<XObject> rest;
                            for (size_t t = numTargets; t < numSources; t++)
                                rest.push_back(allItems[t][i]);
                            loopEnv->define(node->restName, XObject::makeList(std::move(rest)));
                        }
                        else if (node->hasRest)
                            loopEnv->define(node->restName, XObject::makeList({}));
                    }
                    else
                    {
                        bindDestructured(allItems[0][i]);
                    }
                    if (runBody())
                        break;
                }
            }
        }
        catch (...)
        {
            currentEnv_ = savedEnv;
            throw;
        }

        currentEnv_ = savedEnv;

        if (gotValue)
            return result;
        if (node->defaultValue)
            return eval(node->defaultValue.get());
        return XObject::makeNone();
    }

    // ============================================================
    // Expression-mode while: x = while cond: BLOCK give DEFAULT ;
    // ============================================================

    XObject Interpreter::evalWhileExpr(const WhileExpr *node)
    {
        auto loopEnv = std::make_shared<Environment>(currentEnv_);
        auto savedEnv = currentEnv_;
        currentEnv_ = loopEnv;

        XObject result = XObject::makeNone();
        bool gotValue = false;

        try
        {
            while (eval(node->condition.get()).truthy())
            {
                try
                {
                    for (const auto &stmt : node->body)
                        exec(stmt.get());
                }
        catch (const BreakSignal &bs)
                {
                    if (bs.hasValue)
                    {
                        result = std::move(const_cast<BreakSignal &>(bs).value);
                        gotValue = true;
                    }
                    break;
                }
                catch (const ContinueSignal &)
                {
                    continue;
                }
            }
        }
        catch (...)
        {
            currentEnv_ = savedEnv;
            throw;
        }

        currentEnv_ = savedEnv;

        if (gotValue)
            return result;
        if (node->defaultValue)
            return eval(node->defaultValue.get());
        return XObject::makeNone();
    }

    // ============================================================
    // Expression-mode loop: x = loop: BLOCK give DEFAULT ;
    // ============================================================

    XObject Interpreter::evalLoopExpr(const LoopExpr *node)
    {
        auto loopEnv = std::make_shared<Environment>(currentEnv_);
        auto savedEnv = currentEnv_;
        currentEnv_ = loopEnv;

        XObject result = XObject::makeNone();
        bool gotValue = false;

        try
        {
            while (true)
            {
                try
                {
                    for (const auto &stmt : node->body)
                        exec(stmt.get());
                }
        catch (const BreakSignal &bs)
                {
                    if (bs.hasValue)
                    {
                        result = std::move(const_cast<BreakSignal &>(bs).value);
                        gotValue = true;
                    }
                    break;
                }
                catch (const ContinueSignal &)
                {
                    continue;
                }
            }
        }
        catch (...)
        {
            currentEnv_ = savedEnv;
            throw;
        }

        currentEnv_ = savedEnv;

        if (gotValue)
            return result;
        if (node->defaultValue)
            return eval(node->defaultValue.get());
        return XObject::makeNone();
    }

    // ============================================================
    // Expression-mode incase (switch expression)
    // ============================================================

    XObject Interpreter::evalInCaseExpr(const InCaseExpr *node)
    {
        XObject subject = eval(node->subject.get());

        for (const auto &clause : node->clauses)
        {
            bool matched = false;
            auto clauseEnv = std::make_shared<Environment>(currentEnv_);

            if (clause.kind == ClauseKind::BELONG_TYPE)
            {
                matched = matchesType(subject, clause.typeName);
            }
            else if (clause.kind == ClauseKind::BIND_CAPTURE)
            {
                matched = true;
                clauseEnv->define(clause.bindName, subject);
            }
            else // IS_VALUE
            {
                for (const auto &val : clause.values)
                {
                    XObject matchVal = eval(val.get());
                    if (subject.equals(matchVal))
                    {
                        matched = true;
                        break;
                    }
                }
            }

            if (matched)
            {
                if (clause.guard)
                {
                    ScopedRestore<std::shared_ptr<Environment>> guardEnv(currentEnv_, clauseEnv);
                    XObject guardResult = eval(clause.guard.get());
                    if (!guardResult.truthy())
                        continue;
                }

                ScopedRestore<std::shared_ptr<Environment>> resEnv(currentEnv_, clauseEnv);
                return eval(clause.result.get());
            }
        }

        // No match — evaluate else value
        if (node->elseValue)
            return eval(node->elseValue.get());
        return XObject::makeNone();
    }

    void Interpreter::execFnDef(const FnDef *node)
    {
        // Capture the current lexical environment directly via shared_ptr.
        auto fn = XObject::makeFunction(node->name, node->params, &node->body, currentEnv_);

        // Store default parameter AST pointers (non-owning) and variadic info
        XFunction &fnRef = const_cast<XFunction &>(fn.asFunction());
        fnRef.owningProgram = currentProgram_;
        fnRef.defaults.clear();
        for (const auto &d : node->defaults)
        {
            fnRef.defaults.push_back(d.get()); // raw non-owning pointer
        }
        fnRef.isVariadic = node->isVariadic;
        fnRef.variadicName = node->variadicName;

        // Check if this function is a generator (contains yield statements)
        fnRef.isGenerator = containsYield(node->body);

        // Async flag
        fnRef.isAsync = node->isAsync;

        // Store type annotations for overload resolution
        fnRef.typeAnnotations = node->paramTypes;

        // ---- Overload detection ----
        // Check if a function with this name already exists — if so, build overload set
        if (currentEnv_->has(node->name))
        {
            try
            {
                XObject existing = currentEnv_->get(node->name, node->line);
                if (existing.isFunction())
                {
                    const XFunction &existingFn = existing.asFunction();

                    // Check if the new function has type annotations
                    bool newHasTypes = false;
                    for (const auto &t : fnRef.typeAnnotations)
                        if (!t.empty())
                        {
                            newHasTypes = true;
                            break;
                        }

                    bool existingHasTypes = false;
                    for (const auto &t : existingFn.typeAnnotations)
                        if (!t.empty())
                        {
                            existingHasTypes = true;
                            break;
                        }

                    size_t newArity = fnRef.params.size();
                    size_t existingArity = existingFn.params.size();

                    // Same arity, both dynamic (no types) → just overwrite (redefine)
                    if (newArity == existingArity && !newHasTypes && !existingHasTypes)
                    {
                        // Normal redefinition — no overloading
                    }
                    else
                    {
                        // Validation: can't add typed overload if dynamic exists at same arity
                        auto checkConflict = [&](const XFunction &dynFn, const XFunction &typedFn)
                        {
                            bool dynHasT = false;
                            for (const auto &t : dynFn.typeAnnotations)
                                if (!t.empty())
                                {
                                    dynHasT = true;
                                    break;
                                }
                            bool typedHasT = false;
                            for (const auto &t : typedFn.typeAnnotations)
                                if (!t.empty())
                                {
                                    typedHasT = true;
                                    break;
                                }

                            if (dynFn.params.size() == typedFn.params.size() &&
                                !dynHasT && typedHasT)
                            {
                                throw ParseError("Cannot add type-specific overload for '" + node->name +
                                                     "' — a dynamic overload with " + std::to_string(dynFn.params.size()) +
                                                     " param(s) already exists",
                                                 node->line);
                            }
                        };

                        // Check existing function against new
                        checkConflict(existingFn, fnRef);
                        checkConflict(fnRef, existingFn);

                        // Also check existing overloads
                        for (const auto &ovl : existingFn.overloads)
                        {
                            if (ovl.isFunction())
                            {
                                checkConflict(ovl.asFunction(), fnRef);
                                checkConflict(fnRef, ovl.asFunction());
                            }
                        }

                        // Build overload set: collect existing overloads + existing fn
                        for (const auto &ovl : existingFn.overloads)
                            fnRef.overloads.push_back(ovl);
                        fnRef.overloads.push_back(existing);
                    }
                }
            }
            catch (const UndefinedVariableError &)
            {
                // Variable exists but not accessible — proceed normally
            }
        }

        // Trace: function defined
        if (trace_ && trace_->enabled)
            trace_->emitVar(TraceEvent::VAR_BORN, node->line, node->name,
                            "fn", "fn:" + node->name, "fn_def", node->line);

        currentEnv_->set(node->name, std::move(fn), node->line);
    }

    void Interpreter::execGive(const GiveStmt *node)
    {
        XObject value = node->value ? eval(node->value.get()) : XObject::makeNone();
        throw GiveSignal{std::move(value), node->line};
    }

    void Interpreter::execExprStmt(const ExprStmt *node)
    {
        // Shell command as statement: print output directly
        if (auto *sh = dynamic_cast<const ShellCmdExpr *>(node->expr.get()))
        {
            XObject result = evalShellCmd(sh);
            if (result.isList())
            {
                for (const auto &lineObj : result.asList())
                {
                    output_.push_back(lineObj.toString());
                    if (streamOutput_)
                        std::cout << lineObj.toString() << "\n"
                                  << std::flush;
                }
            }
            return;
        }
        eval(node->expr.get());
    }

    // ========================================================================
    // Bring (import)
    // ========================================================================

    void Interpreter::execBring(const BringStmt *node)
    {
        // Trace: module import start
        if (trace_ && trace_->enabled && trace_->filter().trackImports)
        {
            std::string modName = node->fromDir.empty() ? "" : node->fromDir;
            for (const auto &part : node->parts)
            {
                for (const auto &seg : part.modulePath)
                {
                    if (!modName.empty())
                        modName += ".";
                    modName += seg;
                }
            }
            trace_->emit(TraceEvent::MODULE_LOADED, node->line, modName,
                         "module", "", "bring", "bring", node->line);
        }

        // Helper: resolve a module path to an XModule (user-defined only)
        auto resolveModulePath = [&](const std::vector<std::string> &path, int line) -> std::shared_ptr<XModule>
        {
            if (path.empty())
                throw BringError("Empty module path in bring statement", line);

            const std::string &root = path[0];
            XObject rootObj;

            if (currentEnv_->has(root))
            {
                rootObj = currentEnv_->get(root, line);
            }
            else if (moduleResolver_.isSessionCached(root))
            {
                rootObj = XObject::makeModule(moduleResolver_.getSessionCached(root));
            }
            else
            {
                std::vector<std::string> warnings;
                auto resolved = moduleResolver_.resolveFromFileSystem(root, node->fromDir, &warnings);
                for (const auto &w : warnings)
                    std::cerr << w << "\n";
                if (resolved)
                    rootObj = XObject::makeModule(resolved);
                else
                    throw BringError("Module '" + root + "' not found", line);
            }

            if (!rootObj.isModule())
                throw BringError("'" + root + "' is not a module", line);

            auto current = rootObj.asModuleShared();

            for (size_t i = 1; i < path.size(); ++i)
            {
                if (!current->hasSubmodule(path[i]))
                    throw BringError("Module '" + current->name + "' has no submodule '" + path[i] + "'", line);
                current = current->submodules.at(path[i]);
            }

            return current;
        };

        // Helper: file-based bring (read .xel file, execute, extract names)
        auto bringFromFile = [&](const BringPart &part, size_t &aliasIdx)
        {
            std::string rawPath = part.filePath;

            // Resolve the file path relative to the current source file
            std::string resolvedPath;
            if (!node->fromDir.empty())
                resolvedPath = canonicalPath(node->fromDir + "/" + rawPath);
            else if (sourceFile_.empty())
                resolvedPath = canonicalPath(rawPath);
            else
                resolvedPath = canonicalPath(resolvePath(sourceFile_, rawPath));

            if (importedFiles_.count(resolvedPath) || moduleResolver_.isImporting(resolvedPath))
                throw BringError("Circular import detected: '" + rawPath + "'", node->line);

            std::string callerModId = !sourceFile_.empty() ? ModuleResolver::canonicalize(sourceFile_) : "<main>";

            std::shared_ptr<Environment> modEnv;
            auto cachedEnvIt = importedFileEnvs_.find(resolvedPath);
            if (cachedEnvIt != importedFileEnvs_.end())
            {
                moduleLinker_.addDependency(callerModId, resolvedPath, node->line);
                modEnv = cachedEnvIt->second;
            }
            else
            {
                std::ifstream f(resolvedPath);
                if (!f.is_open())
                    throw BringError("Cannot open file '" + rawPath + "' (resolved to '" + resolvedPath + "')", node->line);
                std::ostringstream ss;
                ss << f.rdbuf();
                std::string source = ss.str();

                moduleLinker_.addDependency(callerModId, resolvedPath, node->line);

                // Execute module in the shared runtime with an isolated module Environment
                // inheriting shared standard globals (PI, E, INF, Error classes).
                modEnv = std::make_shared<Environment>(stdGlobalsEnv_);
                modEnv->define("__name__", XObject::makeString(resolvedPath));
                modEnv->define("__file__", XObject::makeString(resolvedPath));
                modEnv->define("__args__", XObject::makeNone());

                // Cross-module debug: update module context on shared trace collector
                std::string prevModule;
                if (trace_)
                {
                    prevModule = trace_->currentModule();
                    std::string modName = resolvedPath;
                    auto slashPos = modName.rfind('/');
                    if (slashPos != std::string::npos)
                        modName = modName.substr(slashPos + 1);
                    auto dotPos = modName.rfind('.');
                    if (dotPos != std::string::npos)
                        modName = modName.substr(0, dotPos);
                    trace_->setCurrentModule(modName);
                }

                bool insertedImport = importedFiles_.insert(resolvedPath).second;
                bool markedResolving = false;
                if (!moduleResolver_.isImporting(resolvedPath))
                {
                    moduleResolver_.markImporting(resolvedPath);
                    markedResolving = true;
                }

                {
                    auto savedGlobal = globalEnv_;
                    auto savedCurrent = currentEnv_;
                    auto savedSource = sourceFile_;
                    auto savedResolverSource = moduleResolver_.sourceFile();
                    bool savedMain = isMainFile_;
                    auto savedExports = std::move(exportedNames_);
                    auto savedProg = currentProgram_;
                    const XStructDef *savedExecClass = executingMethodClass_;

                    struct SharedModuleGuard
                    {
                        Interpreter &self;
                        std::shared_ptr<Environment> prevGlobal;
                        std::shared_ptr<Environment> prevCurrent;
                        std::string prevSource;
                        std::string prevResolverSource;
                        bool prevMain;
                        std::unordered_set<std::string> prevExports;
                        std::shared_ptr<const Program> prevProg;
                        const XStructDef *prevExecClass;
                        std::string modPath;
                        bool rmImport;
                        bool rmResolve;
                        std::string prevTraceMod;
                        ~SharedModuleGuard()
                        {
                            self.globalEnv_ = std::move(prevGlobal);
                            self.currentEnv_ = std::move(prevCurrent);
                            self.sourceFile_ = std::move(prevSource);
                            self.moduleResolver_.setSourceFile(prevResolverSource);
                            self.isMainFile_ = prevMain;
                            self.exportedNames_ = std::move(prevExports);
                            self.currentProgram_ = std::move(prevProg);
                            self.executingMethodClass_ = prevExecClass;
                            if (rmImport)
                                self.importedFiles_.erase(modPath);
                            if (rmResolve)
                                self.moduleResolver_.unmarkImporting(modPath);
                            if (self.trace_)
                                self.trace_->setCurrentModule(prevTraceMod);
                        }
                    } modGuard{*this, std::move(savedGlobal), std::move(savedCurrent),
                               std::move(savedSource), std::move(savedResolverSource),
                               savedMain, std::move(savedExports),
                               std::move(savedProg), savedExecClass, resolvedPath,
                               insertedImport, markedResolving, prevModule};

                    exportedNames_.clear();
                    globalEnv_ = modEnv;
                    currentEnv_ = modEnv;
                    sourceFile_ = resolvedPath;
                    moduleResolver_.setSourceFile(resolvedPath);
                    isMainFile_ = false;
                    executingMethodClass_ = nullptr;

                    try
                    {
                        auto modIR = FrontendCompiler::compileIR(
                            source, CompileOptions{resolvedPath, "", false, 1, &sourceMap_});
                        moduleLinker_.registerModule(modIR);
                        auto modProgram = modIR->program;
                        loadedPrograms_.push_back(modProgram);
                        currentProgram_ = modProgram;
                        for (const auto &stmt : modProgram->statements)
                        {
                            exec(stmt.get());
                        }
                    }
                    catch (const XellError &e)
                    {
                        moduleLinker_.removeDependency(callerModId, resolvedPath);
                        throw BringError("Error in '" + rawPath + "': " + e.what(), node->line);
                    }
                    catch (...)
                    {
                        moduleLinker_.removeDependency(callerModId, resolvedPath);
                        throw;
                    }
                }

                importedFileEnvs_[resolvedPath] = modEnv;
            }
            Environment &childEnv = *modEnv;

            if (part.bringAll)
            {
                auto names = childEnv.allLocalNames();
                for (const auto &name : names)
                {
                    if (name == "__name__" || name == "__file__" || name == "__args__")
                        continue;
                    try
                    {
                        XObject val = childEnv.get(name, node->line);
                        currentEnv_->define(name, std::move(val));
                    }
                    catch (...)
                    {
                    }
                }
            }
            else
            {
                for (size_t i = 0; i < part.items.size(); ++i)
                {
                    const std::string &name = part.items[i];
                    std::string alias = name;
                    if (aliasIdx < node->aliases.size())
                        alias = node->aliases[aliasIdx++];

                    try
                    {
                        XObject val = childEnv.get(name, node->line);
                        currentEnv_->define(alias, std::move(val));
                    }
                    catch (const UndefinedVariableError &)
                    {
                        throw BringError("Name '" + name + "' not found in '" + rawPath + "'", node->line);
                    }
                }
            }
        };

        // Helper: bring from builtin module (injects functions directly)
        auto bringFromBuiltin = [&](const std::string &moduleName, const BringPart &part, size_t &aliasIdx)
        {
            const auto &functions = moduleRegistry_.moduleFunctions(moduleName);

            if (part.bringAll)
            {
                for (const auto &fnName : functions)
                {
                    auto it = allBuiltins_.find(fnName);
                    if (it != allBuiltins_.end())
                        builtins_[fnName] = it->second;
                }
            }
            else
            {
                for (const auto &item : part.items)
                {
                    std::string alias = item;
                    if (aliasIdx < node->aliases.size())
                        alias = node->aliases[aliasIdx++];

                    auto it = allBuiltins_.find(item);
                    if (it == allBuiltins_.end() || !moduleRegistry_.moduleHasFunction(moduleName, item))
                        throw BringError("Name '" + item + "' not found in module '" + moduleName + "'", node->line);
                    builtins_[alias] = it->second;
                }
            }
        };

        size_t aliasIdx = 0;

        for (const auto &part : node->parts)
        {
            // ── File-based bring: bring X from "file.xel" ──
            if (!part.filePath.empty())
            {
                bringFromFile(part, aliasIdx);
                continue;
            }

            // ── Module-path bring: bring X of module->path ──
            if (part.hasModulePath)
            {
                const std::string &root = part.modulePath[0];

                // Try user-defined modules first (env / session cache / filesystem),
                // fall back to builtins only if no user module is found.
                bool resolvedAsUserModule = false;
                std::shared_ptr<XModule> mod;

                if (currentEnv_->has(root) || moduleResolver_.isSessionCached(root))
                {
                    // User-defined module found — always prefer it
                    mod = resolveModulePath(part.modulePath, node->line);
                    resolvedAsUserModule = true;
                }
                else if (part.modulePath.size() == 1 && moduleRegistry_.isBuiltinModule(root))
                {
                    // No user module by that name — use builtin
                    bringFromBuiltin(root, part, aliasIdx);
                    continue;
                }
                else
                {
                    // Try filesystem resolution (may also find user modules)
                    mod = resolveModulePath(part.modulePath, node->line);
                    resolvedAsUserModule = true;
                }

                (void)resolvedAsUserModule; // used for clarity, no runtime check needed

                if (part.bringAll)
                {
                    std::string alias;
                    if (aliasIdx < node->aliases.size())
                    {
                        alias = node->aliases[aliasIdx++];
                        currentEnv_->define(alias, XObject::makeModule(mod));
                    }
                    else
                    {
                        for (const auto &[name, val] : mod->exports)
                        {
                            if (currentEnv_->hasLocal(name))
                            {
                                throw BringError("Name '" + name + "' already in scope — "
                                                                   "collision from 'bring * of " +
                                                     mod->qualifiedName() + "'. "
                                                                            "Use 'bring * of " +
                                                     mod->qualifiedName() + " as alias' to avoid",
                                                 node->line);
                            }
                            currentEnv_->define(name, val);
                        }
                    }
                }
                else
                {
                    for (const auto &item : part.items)
                    {
                        const XObject *val = mod->getExport(item);
                        if (!val)
                            throw BringError("Name '" + item + "' not found in module '" +
                                                 mod->qualifiedName() + "'",
                                             node->line);
                        std::string bindName = item;
                        if (aliasIdx < node->aliases.size())
                            bindName = node->aliases[aliasIdx++];
                        currentEnv_->define(bindName, *val);
                    }
                }
                continue;
            }

            // ── Bare bring: bring X → bring the module itself into scope ──
            for (const auto &item : part.items)
            {
                // First, handle built-in modules as first-class objects
                if (moduleRegistry_.isBuiltinModule(item))
                {
                    std::string bindName = item;
                    if (aliasIdx < node->aliases.size())
                        bindName = node->aliases[aliasIdx++];
                    auto mod = std::make_shared<XModule>();
                    mod->name = item;
                    mod->isBuiltin = true;
                    XObject modObj = XObject::makeModule(mod);
                    currentEnv_->define(bindName, std::move(modObj));
                    continue;
                }

                // Otherwise, resolve user-defined module
                XObject obj;
                if (currentEnv_->has(item))
                {
                    obj = currentEnv_->get(item, node->line);
                }
                else if (moduleResolver_.isSessionCached(item))
                {
                    obj = XObject::makeModule(moduleResolver_.getSessionCached(item));
                }
                else
                {
                    std::vector<std::string> warnings;
                    auto resolved = moduleResolver_.resolveFromFileSystem(item, node->fromDir, &warnings);
                    for (const auto &w : warnings)
                        std::cerr << w << "\n";
                    if (resolved)
                        obj = XObject::makeModule(resolved);
                    else
                        throw BringError("Module '" + item + "' not found", node->line);
                }

                std::string bindName = item;
                if (aliasIdx < node->aliases.size())
                    bindName = node->aliases[aliasIdx++];
                currentEnv_->define(bindName, std::move(obj));
            }
        }
    }

    // ========================================================================
    // Module definition: module name : body ;
    // ========================================================================

    void Interpreter::execModuleDef(const ModuleDef *node)
    {
        auto xmod = std::make_shared<XModule>();
        xmod->name = node->name;
        xmod->isMainModule = false;
        xmod->filePath = sourceFile_;

        // Module body executes in its own environment.
        // IMPORTANT: the environment must be heap-allocated and owned by the
        // XModule so that closures captured by exported functions remain valid
        // after execModuleDef returns.
        auto modEnvPtr = std::make_shared<Environment>(currentEnv_);
        Environment &modEnv = *modEnvPtr;
        auto savedEnv = currentEnv_;
        auto savedExports = std::move(exportedNames_);
        exportedNames_.clear();
        currentEnv_ = modEnvPtr;

        try
        {
            // ---- Phase: requires auto-bring ----
            // Simple requires: requires json → bring the whole module
            for (const auto &reqName : node->requires_)
            {
                if (modEnv.has(reqName))
                    continue; // Already available
                if (moduleResolver_.isSessionCached(reqName))
                {
                    modEnv.define(reqName, XObject::makeModule(moduleResolver_.getSessionCached(reqName)));
                }
                else if (moduleRegistry_.isBuiltinModule(reqName))
                {
                    const auto &fns = moduleRegistry_.moduleFunctions(reqName);
                    for (const auto &fnName : fns)
                    {
                        auto it = allBuiltins_.find(fnName);
                        if (it != allBuiltins_.end())
                            builtins_[fnName] = it->second;
                    }
                }
                else
                {
                    throw RequireError("Required module '" + reqName + "' not found for module '" +
                                           node->name + "'",
                                       node->line);
                }
            }

            // Complex requires: requires X, Y of mod->path → bring items from module path
            for (const auto &[items, path] : node->requiresItems)
            {
                if (path.empty())
                    throw RequireError("Empty module path in requires", node->line);

                // Resolve the module path
                const std::string &root = path[0];
                std::shared_ptr<XModule> current;

                if (modEnv.has(root))
                {
                    XObject obj = modEnv.get(root, node->line);
                    if (!obj.isModule())
                        throw RequireError("'" + root + "' is not a module", node->line);
                    current = obj.asModuleShared();
                }
                else if (moduleResolver_.isSessionCached(root))
                {
                    current = moduleResolver_.getSessionCached(root);
                }
                else
                {
                    throw RequireError("Required module '" + root + "' not found for module '" +
                                           node->name + "'",
                                       node->line);
                }

                for (size_t i = 1; i < path.size(); ++i)
                {
                    if (!current->hasSubmodule(path[i]))
                        throw RequireError("Module '" + current->name + "' has no submodule '" +
                                               path[i] + "'",
                                           node->line);
                    current = current->submodules.at(path[i]);
                }

                // Bring the requested items into the module environment
                for (const auto &item : items)
                {
                    const XObject *val = current->getExport(item);
                    if (!val)
                        throw RequireError("Name '" + item + "' not found in module '" +
                                               current->qualifiedName() + "' (required by '" +
                                               node->name + "')",
                                           node->line);
                    modEnv.define(item, *val);
                }
            }

            // ---- Phase: execute module body ----
            for (const auto &stmt : node->body)
                exec(stmt.get());
        }
        catch (...)
        {
            exportedNames_ = std::move(savedExports);
            currentEnv_ = savedEnv;
            throw;
        }

        // Capture user-defined __version__ if set inside module body
        if (modEnv.hasLocal("__version__"))
        {
            XObject ver = modEnv.get("__version__", node->line);
            if (ver.isString())
                xmod->version = ver.asString();
        }

        // Collect exported names from the module environment.
        // Also collect nested modules as submodules.
        for (const auto &name : exportedNames_)
        {
            if (modEnv.hasLocal(name))
            {
                XObject val = modEnv.get(name, node->line);
                if (val.isModule())
                {
                    // Nested module → register as submodule with parent tracking
                    auto sub = val.asModuleShared();
                    sub->parentName = xmod->name;
                    xmod->submodules[name] = sub;
                    xmod->exports[name] = std::move(val);
                }
                else
                {
                    xmod->exports[name] = std::move(val);
                }
            }
        }

        // If no explicit exports, export everything from module scope
        if (exportedNames_.empty())
        {
            auto names = modEnv.allNames();
            for (const auto &name : names)
            {
                // Only export module-level names (not inherited from parent)
                if (modEnv.hasLocal(name))
                {
                    XObject val = modEnv.get(name, node->line);
                    if (val.isModule())
                    {
                        auto sub = val.asModuleShared();
                        sub->parentName = xmod->name;
                        xmod->submodules[name] = sub;
                        xmod->exports[name] = std::move(val);
                    }
                    else
                    {
                        xmod->exports[name] = std::move(val);
                    }
                }
            }
        }

        // Cache in session resolver for bring-by-name
        moduleResolver_.cacheModule(xmod->name, xmod);

        // Keep module environment alive — closures in exported functions
        // hold raw pointers to this environment
        xmod->ownedEnv = modEnvPtr;

        exportedNames_ = std::move(savedExports);
        currentEnv_ = savedEnv;

        // Bind the module object in the enclosing scope
        XObject modObj = XObject::makeModule(xmod);

        // If this module definition was itself exported, the ExportDecl
        // handler already marked its name — we just need to define it.
        currentEnv_->define(node->name, std::move(modObj));
    }

    // ========================================================================
    // Export declaration: export <decl>
    // ========================================================================
    //
    // Executes the inner declaration normally, then records its name in
    // exportedNames_ so the enclosing module-definition can collect it.

    void Interpreter::execExportDecl(const ExportDecl *node)
    {
        // For exported variable assignments, we must force-define in the current
        // (module) scope to avoid walking up the parent chain and updating a
        // builtin/parent variable instead.  Functions, classes, etc. already
        // define in the current scope.
        if (auto *a = dynamic_cast<const Assignment *>(node->declaration.get()))
        {
            XObject value = eval(a->value.get());
            currentEnv_->define(a->name, std::move(value));
            exportedNames_.insert(a->name);
        }
        else if (auto *im = dynamic_cast<const ImmutableBinding *>(node->declaration.get()))
        {
            XObject value = eval(im->value.get());
            currentEnv_->defineImmutable(im->name, std::move(value));
            exportedNames_.insert(im->name);
        }
        else
        {
            // Execute the inner declaration normally
            exec(node->declaration.get());

            // Figure out what name was declared and record it
            if (auto *f = dynamic_cast<const FnDef *>(node->declaration.get()))
                exportedNames_.insert(f->name);
            else if (auto *c = dynamic_cast<const ClassDef *>(node->declaration.get()))
                exportedNames_.insert(c->name);
            else if (auto *s = dynamic_cast<const StructDef *>(node->declaration.get()))
                exportedNames_.insert(s->name);
            else if (auto *e = dynamic_cast<const EnumDef *>(node->declaration.get()))
                exportedNames_.insert(e->name);
            else if (auto *m = dynamic_cast<const ModuleDef *>(node->declaration.get()))
                exportedNames_.insert(m->name);
            else if (auto *df = dynamic_cast<const DecoratedFnDef *>(node->declaration.get()))
                exportedNames_.insert(df->fnDef->name);
            else if (auto *dc = dynamic_cast<const DecoratedClassDef *>(node->declaration.get()))
                exportedNames_.insert(dc->classDef->name);
        }
    }

    // ========================================================================
    // New bring statement: bring X of mod->path, bring * of mod, etc.
    // ========================================================================
    //
    // Handles the new module-aware bring syntax.  Each BringPart describes one
    // segment: items to bring + the module path to resolve them from.
    //
    // Resolution order for a module path like "math->trig":
    //   1. Walk currentEnv_ looking for "math" — must be an XModule
    //   2. Inside math's exports, look for submodule "trig"
    //   3. Extract requested items from the final module's exports
    //
    // TODO: When bytecode/VM cache (.xelc) is ready, check __xelcache__
    //       first and skip source re-evaluation if hash matches.

    // ========================================================================
    // executeModuleFile — parse + execute a .xell file, return module objects
    // ========================================================================

    std::unordered_map<std::string, std::shared_ptr<XModule>>
    Interpreter::executeModuleFile(const std::string &filePath)
    {
        std::unordered_map<std::string, std::shared_ptr<XModule>> result;

        // Read the file
        std::ifstream f(filePath);
        if (!f.is_open())
            return result;
        std::string source((std::istreambuf_iterator<char>(f)),
                           std::istreambuf_iterator<char>());

        std::string canonicalFile = ModuleResolver::canonicalize(filePath);
        std::string callerModId = !sourceFile_.empty() ? ModuleResolver::canonicalize(sourceFile_) : "<main>";
        moduleLinker_.addDependency(callerModId, canonicalFile, 0);

        auto modEnv = std::make_shared<Environment>(stdGlobalsEnv_);
        modEnv->define("__name__", XObject::makeString(filePath));
        modEnv->define("__file__", XObject::makeString(filePath));
        modEnv->define("__args__", XObject::makeNone());

        std::string prevModule;
        if (trace_)
        {
            prevModule = trace_->currentModule();
            std::string modName = filePath;
            auto slashPos = modName.rfind('/');
            if (slashPos != std::string::npos)
                modName = modName.substr(slashPos + 1);
            auto dotPos = modName.rfind('.');
            if (dotPos != std::string::npos)
                modName = modName.substr(0, dotPos);
            trace_->setCurrentModule(modName);
        }

        bool insertedImport = importedFiles_.insert(canonicalFile).second;
        {
            auto savedGlobal = globalEnv_;
            auto savedCurrent = currentEnv_;
            auto savedSource = sourceFile_;
            auto savedResolverSource = moduleResolver_.sourceFile();
            bool savedMain = isMainFile_;
            auto savedExports = std::move(exportedNames_);
            auto savedProg = currentProgram_;
            const XStructDef *savedExecClass = executingMethodClass_;

            struct ExecModGuard
            {
                Interpreter &self;
                std::shared_ptr<Environment> prevGlobal;
                std::shared_ptr<Environment> prevCurrent;
                std::string prevSource;
                std::string prevResolverSource;
                bool prevMain;
                std::unordered_set<std::string> prevExports;
                std::shared_ptr<const Program> prevProg;
                const XStructDef *prevExecClass;
                std::string modPath;
                bool rmImport;
                std::string prevTraceMod;
                ~ExecModGuard()
                {
                    self.globalEnv_ = std::move(prevGlobal);
                    self.currentEnv_ = std::move(prevCurrent);
                    self.sourceFile_ = std::move(prevSource);
                    self.moduleResolver_.setSourceFile(prevResolverSource);
                    self.isMainFile_ = prevMain;
                    self.exportedNames_ = std::move(prevExports);
                    self.currentProgram_ = std::move(prevProg);
                    self.executingMethodClass_ = prevExecClass;
                    if (rmImport)
                        self.importedFiles_.erase(modPath);
                    if (self.trace_)
                        self.trace_->setCurrentModule(prevTraceMod);
                }
            } modGuard{*this, std::move(savedGlobal), std::move(savedCurrent),
                       std::move(savedSource), std::move(savedResolverSource),
                       savedMain, std::move(savedExports),
                       std::move(savedProg), savedExecClass, canonicalFile,
                       insertedImport, prevModule};

            exportedNames_.clear();
            globalEnv_ = modEnv;
            currentEnv_ = modEnv;
            sourceFile_ = filePath;
            moduleResolver_.setSourceFile(filePath);
            isMainFile_ = false;
            executingMethodClass_ = nullptr;

            try
            {
                auto modIR = FrontendCompiler::compileIR(
                    source, CompileOptions{filePath, "", false, 1, &sourceMap_});
                moduleLinker_.registerModule(modIR);
                auto modProgram = modIR->program;
                loadedPrograms_.push_back(modProgram);
                currentProgram_ = modProgram;
                for (const auto &stmt : modProgram->statements)
                {
                    exec(stmt.get());
                }
            }
            catch (...)
            {
                moduleLinker_.removeDependency(callerModId, canonicalFile);
                throw;
            }
        }

        // Collect all module objects from the module's global environment
        auto allNames = modEnv->allNames();
        for (const auto &name : allNames)
        {
            if (modEnv->hasLocal(name))
            {
                XObject val = modEnv->get(name, 0);
                if (val.isModule())
                {
                    auto mod = val.asModuleShared();
                    mod->filePath = filePath;
                    result[name] = mod;
                    // Also cache in our resolver
                    moduleResolver_.cacheModule(name, mod);
                }
            }
        }

        importedFileEnvs_[canonicalFile] = modEnv;

        return result;
    }

    // ========================================================================
    // Expression evaluation
    // ========================================================================

    XObject Interpreter::eval(const Expr *expr)
    {
        // Literals
        if (auto *p = dynamic_cast<const NumberLiteral *>(expr))
            return XObject::makeFloat(p->value);

        if (auto *p = dynamic_cast<const IntLiteral *>(expr))
            return XObject::makeInt(p->value);

        if (auto *p = dynamic_cast<const FloatLiteral *>(expr))
            return XObject::makeFloat(p->value);

        if (auto *p = dynamic_cast<const ImaginaryLiteral *>(expr))
            return XObject::makeComplex(0.0, p->value);

        if (auto *p = dynamic_cast<const BoolLiteral *>(expr))
            return XObject::makeBool(p->value);

        if (dynamic_cast<const NoneLiteral *>(expr))
            return XObject::makeNone();

        if (auto *p = dynamic_cast<const StringLiteral *>(expr))
        {
            if (p->isRaw)
                return XObject::makeString(p->value);
            if (p->isFString || p->value.find('{') != std::string::npos)
            {
                // Interpolate (process {expr})
                return XObject::makeString(interpolate(p->value, p->line));
            }
            // Regular string — no interpolation
            return XObject::makeString(p->value);
        }

        // Identifier
        if (auto *p = dynamic_cast<const Identifier *>(expr))
        {
            if (currentEnv_->has(p->name))
                return currentEnv_->get(p->name, p->line);
            auto bit = builtins_.find(p->name);
            if (bit != builtins_.end())
            {
                auto cit = builtinFnCache_.find(p->name);
                if (cit != builtinFnCache_.end())
                    return cit->second;
                XObject fnObj = XObject::makeFunction(p->name, {}, nullptr);
                const_cast<XFunction &>(fnObj.asFunction()).nativeImpl = bit->second;
                builtinFnCache_.emplace(p->name, fnObj);
                return fnObj;
            }
            return currentEnv_->get(p->name, p->line);
        }

        // Compound literals
        if (auto *p = dynamic_cast<const ListLiteral *>(expr))
            return evalList(p);
        if (auto *p = dynamic_cast<const TupleLiteral *>(expr))
            return evalTuple(p);
        if (auto *p = dynamic_cast<const SetLiteral *>(expr))
            return evalSet(p);
        if (auto *p = dynamic_cast<const FrozenSetLiteral *>(expr))
            return evalFrozenSet(p);
        if (auto *p = dynamic_cast<const MapLiteral *>(expr))
            return evalMap(p);
        if (auto *p = dynamic_cast<const ListComprehension *>(expr))
            return evalListComprehension(p);
        if (auto *p = dynamic_cast<const SetComprehension *>(expr))
            return evalSetComprehension(p);
        if (auto *p = dynamic_cast<const MapComprehension *>(expr))
            return evalMapComprehension(p);

        // Operators
        if (auto *p = dynamic_cast<const BinaryExpr *>(expr))
            return evalBinary(p);
        if (auto *p = dynamic_cast<const ChainedComparisonExpr *>(expr))
            return evalChainedComparison(p);
        if (auto *p = dynamic_cast<const UnaryExpr *>(expr))
            return evalUnary(p);
        if (auto *p = dynamic_cast<const PostfixExpr *>(expr))
            return evalPostfix(p);

        // Calls & access
        if (auto *p = dynamic_cast<const CallExpr *>(expr))
            return evalCall(p);
        if (auto *p = dynamic_cast<const IndexAccess *>(expr))
            return evalIndex(p);
        if (auto *p = dynamic_cast<const SliceExpr *>(expr))
            return evalSlice(p);
        if (auto *p = dynamic_cast<const MemberAccess *>(expr))
            return evalMember(p);

        // New expression types
        if (auto *p = dynamic_cast<const TernaryExpr *>(expr))
            return evalTernary(p);
        if (auto *p = dynamic_cast<const LambdaExpr *>(expr))
            return evalLambda(p);
        if (auto *p = dynamic_cast<const SpreadExpr *>(expr))
            return evalSpread(p);
        if (auto *p = dynamic_cast<const YieldExpr *>(expr))
            return evalYield(p);
        if (auto *p = dynamic_cast<const AwaitExpr *>(expr))
            return evalAwait(p);
        if (auto *p = dynamic_cast<const BytesLiteral *>(expr))
            return evalBytes(p);
        if (auto *p = dynamic_cast<const FStringExpr *>(expr))
            return evalFString(p);

        // Expression-mode constructs
        if (auto *p = dynamic_cast<const IfExpr *>(expr))
            return evalIfExpr(p);
        if (auto *p = dynamic_cast<const ForExpr *>(expr))
            return evalForExpr(p);
        if (auto *p = dynamic_cast<const WhileExpr *>(expr))
            return evalWhileExpr(p);
        if (auto *p = dynamic_cast<const LoopExpr *>(expr))
            return evalLoopExpr(p);
        if (auto *p = dynamic_cast<const InCaseExpr *>(expr))
            return evalInCaseExpr(p);
        if (auto *p = dynamic_cast<const ShellCmdExpr *>(expr))
            return evalShellCmd(p);
        if (auto *p = dynamic_cast<const ShellBlock *>(expr))
            return evalShellBlock(p);

        throw NotImplementedError("unknown expression node", expr->line);
    }

    // ---- Binary expressions ------------------------------------------------

    // Exact numeric comparison without precision loss on int64_t
    static bool compareNumeric(const XObject &left, const XObject &right,
                               const std::string &op, int line)
    {
        if (left.isComplex() || right.isComplex())
            throw TypeError("comparison not supported for complex numbers", line);

        if (left.isInt() && right.isInt())
        {
            int64_t l = left.asInt(), r = right.asInt();
            if (op == ">")
                return l > r;
            if (op == "<")
                return l < r;
            if (op == ">=")
                return l >= r;
            return l <= r;
        }

        if (left.isFloat() && right.isFloat())
        {
            double l = left.asFloat(), r = right.asFloat();
            if (op == ">")
                return l > r;
            if (op == "<")
                return l < r;
            if (op == ">=")
                return l >= r;
            return l <= r;
        }

        // Mixed int64_t and double: exact comparison
        auto cmpIntDouble = [](int64_t i, double d, bool &isNaN) -> int
        {
            if (std::isnan(d))
            {
                isNaN = true;
                return 0;
            }
            isNaN = false;
            if (d >= 9223372036854775808.0)
                return -1;
            if (d < -9223372036854775808.0)
                return 1;
            double di = std::trunc(d);
            int64_t id = static_cast<int64_t>(di);
            if (i < id)
                return -1;
            if (i > id)
                return 1;
            double frac = d - di;
            if (frac > 0.0)
                return -1;
            if (frac < 0.0)
                return 1;
            return 0;
        };

        bool isNaN = false;
        int cmp = left.isInt()
                      ? cmpIntDouble(left.asInt(), right.asFloat(), isNaN)
                      : -cmpIntDouble(right.asInt(), left.asFloat(), isNaN);
        if (isNaN)
            return false;
        if (op == ">")
            return cmp > 0;
        if (op == "<")
            return cmp < 0;
        if (op == ">=")
            return cmp >= 0;
        return cmp <= 0;
    }

    XObject Interpreter::evalBinary(const BinaryExpr *node)
    {
        const std::string &op = node->op;

        // x belong TypeName -> bool (type/class check; RHS is a bare type name)
        if (op == "belong")
        {
            XObject subject = eval(node->left.get());
            const auto *id = dynamic_cast<const Identifier *>(node->right.get());
            if (!id)
                throw TypeError("'belong' expects a type name on the right", node->line);
            return XObject::makeBool(matchesType(subject, id->name));
        }

        // ================================================================
        // Pipe operator: "|>"
        //   Strings: shell pipe (concatenate with " | ")
        //   Instances: __pipe__ magic method
        // ================================================================
        if (op == "|>")
        {
            XObject left = eval(node->left.get());
            XObject right = eval(node->right.get());
            // Magic method dispatch
            if (left.isInstance())
            {
                XObject result;
                std::vector<XObject> magicArgs = {std::move(right)};
                if (callMagicMethod(left, "__pipe__", magicArgs, node->line, result))
                    return result;
                right = std::move(magicArgs[0]);
            }
            if (!left.isString() || !right.isString())
                throw TypeError("pipe operator '|>' requires string operands (command strings), got " +
                                    std::string(xtype_name(left.type())) + " and " +
                                    std::string(xtype_name(right.type())),
                                node->line);
            return XObject::makeString(left.asString() + " | " + right.asString());
        }

        // ================================================================
        // Shell AND: expr1 && expr2
        //   - If left is a number: 0 = success → eval right; non-0 = fail → return left
        //   - If left is a map with "exit_code": use that exit code
        //   - Otherwise: truthy → eval right; falsy → return left
        // ================================================================
        if (op == "&&" || op == "||")
        {
            XObject left = eval(node->left.get());

            bool isSuccess = false;
            if (left.isNumber())
            {
                isSuccess = (left.asNumber() == 0.0);
            }
            else if (left.isMap())
            {
                const XObject *c = left.asMap().get("code");
                if (!c)
                    c = left.asMap().get("exit_code");
                if (c && c->isNumber())
                {
                    const XObject *sig = left.asMap().get("signal");
                    int sigVal = (sig && sig->isInt()) ? (int)sig->asInt() : 0;
                    isSuccess = (c->asNumber() == 0.0) && (sigVal == 0);
                }
                else
                {
                    isSuccess = left.truthy();
                }
            }
            else
            {
                isSuccess = left.truthy();
            }

            if (op == "&&")
                return isSuccess ? eval(node->right.get()) : left;
            return !isSuccess ? eval(node->right.get()) : left;
        }

        // Short-circuit logical operators
        if (op == "and")
        {
            XObject left = eval(node->left.get());
            if (!left.truthy())
                return left;
            return eval(node->right.get());
        }
        if (op == "or")
        {
            XObject left = eval(node->left.get());
            if (left.truthy())
                return left;
            return eval(node->right.get());
        }

        // Evaluate both sides
        XObject left = eval(node->left.get());
        XObject right = eval(node->right.get());

        // ================================================================
        // Magic method dispatch for operator overloading on instances
        // Check if the left operand is an instance with the corresponding
        // __op__ method before falling through to default behavior.
        // ================================================================
        if (left.isInstance())
        {
            static const std::unordered_map<std::string, std::string> opToMagic = {
                {"+", "__add__"},
                {"-", "__sub__"},
                {"*", "__mul__"},
                {"/", "__div__"},
                {"%", "__mod__"},
                {"**", "__pow__"},
                {"&", "__and__"},
                {"|", "__or__"},
                {"^", "__xor__"},
                {"<<", "__lshift__"},
                {">>", "__rshift__"},
                {"|>", "__pipe__"},
                {"==", "__eq__"},
                {"!=", "__ne__"},
                {"<", "__lt__"},
                {">", "__gt__"},
                {"<=", "__le__"},
                {">=", "__ge__"},
            };
            auto it = opToMagic.find(op);
            if (it != opToMagic.end())
            {
                XObject result;
                std::vector<XObject> magicArgs = {std::move(right)};
                if (callMagicMethod(left, it->second, magicArgs, node->line, result))
                    return result;
                // If __ne__ not defined but __eq__ is, derive != from ==
                if (op == "!=")
                {
                    std::vector<XObject> eqArgs = {std::move(magicArgs[0])};
                    if (callMagicMethod(left, "__eq__", eqArgs, node->line, result))
                        return XObject::makeBool(!result.truthy());
                    // Restore right from eqArgs (magicArgs[0] was moved into eqArgs)
                    right = std::move(eqArgs[0]);
                }
                else
                {
                    // Restore right for fallback
                    right = std::move(magicArgs[0]);
                }
            }
        }

        // Equality / inequality (any types)
        if (op == "==")
        {
            try
            {
                return XObject::makeBool(left.equals(right));
            }
            catch (const ValueError &ve)
            {
                throw ValueError(ve.detail(), node->line);
            }
        }
        if (op == "!=")
        {
            try
            {
                return XObject::makeBool(!left.equals(right));
            }
            catch (const ValueError &ve)
            {
                throw ValueError(ve.detail(), node->line);
            }
        }

        // Value equality: a is b / a is not b (types are checked with 'belong')
        if (op == "is" || op == "is not")
        {
            bool negate = (op == "is not");
            bool result = false;
            try
            {
                result = left.equals(right);
            }
            catch (const ValueError &ve)
            {
                throw ValueError(ve.detail(), node->line);
            }
            return XObject::makeBool(negate ? !result : result);
        }

        // Containment check: x in collection / x not in collection
        if (op == "in" || op == "not in")
        {
            bool negate = (op == "not in");
            if (right.isInstance())
            {
                XObject res;
                std::vector<XObject> magicArgs = {left};
                if (callMagicMethod(right, "__contains__", magicArgs, node->line, res))
                {
                    bool found = res.truthy();
                    return XObject::makeBool(negate ? !found : found);
                }
            }
            bool found = xobjectContains(right, left, node->line, op.c_str());
            return XObject::makeBool(negate ? !found : found);
        }

        // Comparison (numbers and strings)
        if (op == ">" || op == "<" || op == ">=" || op == "<=")
        {
            if (left.isNumeric() && right.isNumeric())
                return XObject::makeBool(compareNumeric(left, right, op, node->line));
            if (left.isString() && right.isString())
            {
                const auto &l = left.asString();
                const auto &r = right.asString();
                if (op == ">")
                    return XObject::makeBool(l > r);
                if (op == "<")
                    return XObject::makeBool(l < r);
                if (op == ">=")
                    return XObject::makeBool(l >= r);
                return XObject::makeBool(l <= r);
            }
            throw TypeError("unsupported operand types for " + op + ": " +
                                std::string(xtype_name(left.type())) + " and " +
                                std::string(xtype_name(right.type())),
                            node->line);
        }

        // Arithmetic, exponentiation, and bitwise operators
        if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%" ||
            op == "**" || op == "|" || op == "&" || op == "^" || op == "<<" || op == ">>")
        {
            return applyBinaryOpCore(op, std::move(left), std::move(right), node->line);
        }

        throw NotImplementedError("binary operator '" + op + "'", node->line);
    }

    // ---- Chained comparison: a < b < c → (a<b) and (b<c) ------------------

    XObject Interpreter::evalChainedComparison(const ChainedComparisonExpr *node)
    {
        // Helper lambda: compare two XObjects with the given comparison operator
        auto compare = [&](const XObject &left, const XObject &right,
                           const std::string &op, int line) -> bool
        {
            if (left.isNumeric() && right.isNumeric())
                return compareNumeric(left, right, op, line);
            if (left.isString() && right.isString())
            {
                const auto &l = left.asString();
                const auto &r = right.asString();
                if (op == ">")
                    return l > r;
                if (op == "<")
                    return l < r;
                if (op == ">=")
                    return l >= r;
                return l <= r;
            }
            throw TypeError("unsupported operand types for " + op + ": " +
                                std::string(xtype_name(left.type())) + " and " +
                                std::string(xtype_name(right.type())),
                            line);
        };

        // Evaluate first operand
        XObject prev = eval(node->operands[0].get());

        // Short-circuit: evaluate each pair, reusing the previous right-hand value
        for (size_t i = 0; i < node->ops.size(); i++)
        {
            XObject curr = eval(node->operands[i + 1].get());
            if (!compare(prev, curr, node->ops[i], node->line))
                return XObject::makeBool(false);
            prev = std::move(curr);
        }

        return XObject::makeBool(true);
    }

    // ---- Unary expressions -------------------------------------------------

    XObject Interpreter::evalUnary(const UnaryExpr *node)
    {
        const std::string &op = node->op;

        if (op == "not" || op == "!")
        {
            return XObject::makeBool(!eval(node->operand.get()).truthy());
        }

        if (op == "-")
        {
            XObject val = eval(node->operand.get());
            // Magic method: __neg__
            if (val.isInstance())
            {
                XObject result;
                std::vector<XObject> noArgs;
                if (callMagicMethod(val, "__neg__", noArgs, node->line, result))
                    return result;
            }
            if (val.isInt())
            {
                int64_t v = val.asInt();
                if (v == INT64_MIN)
                    throw OverflowError("integer negation overflow", node->line);
                return XObject::makeInt(-v);
            }
            if (val.isFloat())
                return XObject::makeFloat(-val.asFloat());
            if (val.isComplex())
                return XObject::makeComplex(-val.asComplex());
            throw TypeError("unary '-' requires a number, got " +
                                std::string(xtype_name(val.type())),
                            node->line);
        }

        // Prefix ++ and --
        if (op == "++" || op == "--")
        {
            auto *ident = dynamic_cast<const Identifier *>(node->operand.get());
            if (!ident)
                throw TypeError("prefix " + op + " requires a variable", node->line);

            XObject val = currentEnv_->get(ident->name, node->line);
            if (!val.isNumeric())
                throw TypeError("prefix " + op + " requires a number", node->line);

            if (val.isInt())
            {
                int64_t newVal = 0;
                bool overflow = (op == "++")
                                    ? __builtin_add_overflow(val.asInt(), int64_t(1), &newVal)
                                    : __builtin_sub_overflow(val.asInt(), int64_t(1), &newVal);
                if (overflow)
                    throw OverflowError("integer " + op + " overflow", node->line);
                XObject result = XObject::makeInt(newVal);
                currentEnv_->set(ident->name, XObject::makeInt(newVal), node->line);
                return result;
            }
            double newVal = val.asNumber() + (op == "++" ? 1.0 : -1.0);
            XObject result = XObject::makeFloat(newVal);
            currentEnv_->set(ident->name, XObject::makeFloat(newVal), node->line);
            return result; // prefix returns new value
        }

        // Bitwise NOT: ~x
        if (op == "~")
        {
            XObject val = eval(node->operand.get());
            // Magic method: __invert__
            if (val.isInstance())
            {
                XObject result;
                std::vector<XObject> noArgs;
                if (callMagicMethod(val, "__invert__", noArgs, node->line, result))
                    return result;
            }
            if (!val.isInt())
                throw TypeError("unary '~' requires an integer, got " +
                                    std::string(xtype_name(val.type())),
                                node->line);
            return XObject::makeInt(~val.asInt());
        }

        throw NotImplementedError("unary operator '" + op + "'", node->line);
    }

    // ---- Postfix expressions -----------------------------------------------

    XObject Interpreter::evalPostfix(const PostfixExpr *node)
    {
        auto *ident = dynamic_cast<const Identifier *>(node->operand.get());
        if (!ident)
            throw TypeError("postfix " + node->op + " requires a variable", node->line);

        XObject val = currentEnv_->get(ident->name, node->line);
        if (!val.isNumeric())
            throw TypeError("postfix " + node->op + " requires a number", node->line);

        if (val.isInt())
        {
            int64_t oldVal = val.asInt();
            int64_t newVal = 0;
            bool overflow = (node->op == "++")
                                ? __builtin_add_overflow(oldVal, int64_t(1), &newVal)
                                : __builtin_sub_overflow(oldVal, int64_t(1), &newVal);
            if (overflow)
                throw OverflowError("integer " + node->op + " overflow", node->line);
            currentEnv_->set(ident->name, XObject::makeInt(newVal), node->line);
            return XObject::makeInt(oldVal);
        }
        double oldVal = val.asNumber();
        double newVal = oldVal + (node->op == "++" ? 1.0 : -1.0);
        currentEnv_->set(ident->name, XObject::makeFloat(newVal), node->line);
        return XObject::makeFloat(oldVal); // postfix returns old value
    }

    // ---- Overload resolution helpers -----------------------------------------

    static bool matchesType(const XObject &obj, const std::string &typeName)
    {
        if (typeName.empty())
            return true; // no annotation = accepts anything
        if (typeName == "str" || typeName == "string" || typeName == "String")
            return obj.isString();
        if (typeName == "int" || typeName == "Int")
            return obj.isInt();
        if (typeName == "float" || typeName == "Float")
            return obj.isFloat();
        if (typeName == "bool")
            return obj.isBool();
        if (typeName == "list" || typeName == "List")
            return obj.isList();
        if (typeName == "map" || typeName == "Map")
            return obj.isMap();
        if (typeName == "fn" || typeName == "func")
            return obj.isFunction();
        if (typeName == "set" || typeName == "Set")
            return obj.isSet();
        if (typeName == "tuple" || typeName == "Tuple")
            return obj.isTuple();
        if (typeName == "complex" || typeName == "Complex")
            return obj.isComplex();
        if (typeName == "num" || typeName == "number")
            return obj.isNumber();
        if (typeName == "none")
            return obj.isNone();
        if (typeName == "bytes")
            return obj.isBytes();
        if (typeName == "frozen_set" || typeName == "iset" || typeName == "iSet")
            return obj.isFrozenSet();
        // Check for custom class/struct instances
        if (obj.isInstance())
            return obj.asInstance().structDef->isOrInherits(typeName); // subtype-aware
        return false; // unknown type name
    }

    static bool fnHasTypeAnnotations(const XFunction &fn)
    {
        for (const auto &t : fn.typeAnnotations)
            if (!t.empty())
                return true;
        return false;
    }

    static bool typesMatchFn(const XFunction &fn, const std::vector<XObject> &args)
    {
        for (size_t i = 0; i < fn.params.size() && i < args.size(); i++)
        {
            if (i < fn.typeAnnotations.size() && !fn.typeAnnotations[i].empty())
            {
                if (!matchesType(args[i], fn.typeAnnotations[i]))
                    return false;
            }
        }
        return true;
    }

    static size_t countRequiredParams(const XFunction &fn)
    {
        size_t minReq = 0;
        for (size_t i = 0; i < fn.params.size(); i++)
        {
            if (i >= fn.defaults.size() || fn.defaults[i] == nullptr)
                minReq = i + 1;
        }
        return minReq;
    }

    static bool arityMatches(const XFunction &fn, size_t argCount)
    {
        size_t minReq = countRequiredParams(fn);
        size_t maxReq = fn.isVariadic ? SIZE_MAX : fn.params.size();
        return argCount >= minReq && argCount <= maxReq;
    }

    // ---- Function calls ----------------------------------------------------

    XObject Interpreter::evalCall(const CallExpr *node)
    {
        // Evaluate arguments, handling spread and named (keyword) args
        std::vector<XObject> args;
        std::vector<std::pair<std::string, XObject>> namedArgs;
        bool hasNamedArgs = false;
        for (const auto &arg : node->args)
        {
            if (auto *spread = dynamic_cast<const SpreadExpr *>(arg.get()))
            {
                XObject val = eval(spread->operand.get());
                if (!val.isList())
                    throw TypeError("spread operator in function call requires a list, got " +
                                        std::string(xtype_name(val.type())),
                                    spread->line);
                for (const auto &item : val.asList())
                    args.push_back(item);
            }
            else if (auto *named = dynamic_cast<const NamedArgExpr *>(arg.get()))
            {
                // Collect named args separately for keyword argument matching
                namedArgs.emplace_back(named->name, eval(named->value.get()));
                hasNamedArgs = true;
            }
            else
            {
                if (hasNamedArgs)
                    throw TypeError("positional argument follows keyword argument", node->line);
                args.push_back(eval(arg.get()));
            }
        }
        const std::vector<std::pair<std::string, XObject>> *namedArgsPtr =
            hasNamedArgs ? &namedArgs : nullptr;

        // Helper to invoke an arbitrary callable XObject (function, native fn, or __call__ instance)
        auto invokeObject = [&](const XObject &fnObj, std::vector<XObject> &callArgs,
                                const std::string &errName) -> XObject
        {
            if (fnObj.isNativeFn())
            {
                if (hasNamedArgs)
                    throw TypeError("native function '" + errName + "' does not accept keyword arguments", node->line);
                return fnObj.asNativeFn().fn(callArgs, node->line);
            }
            if (fnObj.isFunction())
            {
                const XFunction &fn = fnObj.asFunction();
                if (!fn.overloads.empty())
                {
                    std::vector<const XFunction *> candidates;
                    candidates.push_back(&fn);
                    for (const auto &ovl : fn.overloads)
                        if (ovl.isFunction())
                            candidates.push_back(&ovl.asFunction());

                    const XFunction *typeMatch = nullptr;
                    const XFunction *arityMatch = nullptr;
                    size_t totalArgs = callArgs.size() + (namedArgsPtr ? namedArgsPtr->size() : 0);
                    for (const auto *cand : candidates)
                    {
                        if (!arityMatches(*cand, totalArgs))
                            continue;
                        if (fnHasTypeAnnotations(*cand))
                        {
                            if (typesMatchFn(*cand, callArgs))
                            {
                                typeMatch = cand;
                                break;
                            }
                        }
                        else if (!arityMatch)
                        {
                            arityMatch = cand;
                        }
                    }
                    if (typeMatch)
                        return callUserFn(*typeMatch, callArgs, node->line, nullptr, namedArgsPtr);
                    if (arityMatch)
                        return callUserFn(*arityMatch, callArgs, node->line, nullptr, namedArgsPtr);
                    throw TypeError("no matching overload for '" + errName +
                                        "' with " + std::to_string(totalArgs) + " argument(s)",
                                    node->line);
                }
                return callUserFn(fn, callArgs, node->line, nullptr, namedArgsPtr);
            }
            if (fnObj.isInstance())
            {
                XObject callRes;
                if (callMagicMethod(fnObj, "__call__", callArgs, node->line, callRes))
                    return callRes;
            }
            throw TypeError("'" + errName + "' is not callable (got " +
                                std::string(xtype_name(fnObj.type())) + ")",
                            node->line);
        };

        // Computed-callee call: fns[0](x), get_fn()(x)
        if (node->calleeExpr)
        {
            XObject calleeObj = eval(node->calleeExpr.get());
            return invokeObject(calleeObj, args, "<expression>");
        }

        // Check builtins first, BUT user-defined functions take precedence
        // (allows shadowing builtins, like Python)
        if (currentEnv_->has(node->callee))
        {
            XObject fnObj = currentEnv_->get(node->callee, node->line);
            if (fnObj.isFunction())
            {
                const XFunction &fn = fnObj.asFunction();
                // If this function has overloads, resolve the best match
                if (!fn.overloads.empty())
                {
                    // Collect all candidates
                    std::vector<const XFunction *> candidates;
                    candidates.push_back(&fn);
                    for (const auto &ovl : fn.overloads)
                    {
                        if (ovl.isFunction())
                            candidates.push_back(&ovl.asFunction());
                    }

                    // Resolution: exact type match first, then arity-only (dynamic)
                    const XFunction *typeMatch = nullptr;
                    const XFunction *arityMatch = nullptr;
                    size_t totalArgs = args.size() + (namedArgsPtr ? namedArgsPtr->size() : 0);
                    for (const auto *cand : candidates)
                    {
                        if (!arityMatches(*cand, totalArgs))
                            continue;
                        if (namedArgsPtr && !namedArgsPtr->empty())
                        {
                            bool allNamesValid = true;
                            for (const auto &[kname, _] : *namedArgsPtr)
                            {
                                if (std::find(cand->params.begin(), cand->params.end(), kname) == cand->params.end())
                                {
                                    allNamesValid = false;
                                    break;
                                }
                            }
                            if (!allNamesValid)
                                continue;
                        }

                        if (fnHasTypeAnnotations(*cand))
                        {
                            if (typesMatchFn(*cand, args))
                            {
                                typeMatch = cand;
                                break; // first exact type match wins
                            }
                        }
                        else
                        {
                            if (!arityMatch)
                                arityMatch = cand; // first arity match (dynamic)
                        }
                    }

                    if (typeMatch)
                        return callUserFn(*typeMatch, args, node->line, nullptr, namedArgsPtr);
                    if (arityMatch)
                        return callUserFn(*arityMatch, args, node->line, nullptr, namedArgsPtr);

                    // No match found
                    throw TypeError("no matching overload for '" + node->callee +
                                        "' with " + std::to_string(totalArgs) + " argument(s)",
                                    node->line);
                }
                return callUserFn(fn, args, node->line, nullptr, namedArgsPtr);
            }

            // ---- Struct/Class construction: Name(args...) ----
            if (fnObj.isStructDef())
            {
                const XStructDef &def = fnObj.asStructDef();

                // Interfaces cannot be instantiated
                if (def.isInterface)
                    throw TypeError("cannot instantiate interface '" + def.name + "'", node->line);

                // Abstract classes cannot be instantiated directly
                if (def.isAbstract)
                    throw TypeError("cannot instantiate abstract class '" + def.name + "'", node->line);

                // Mixins cannot be instantiated
                if (def.isMixin)
                    throw TypeError("cannot instantiate mixin '" + def.name + "'", node->line);

                // Singleton: return cached instance if it already exists
                if (def.isSingleton && !def.singletonInstance.isNone())
                    return def.singletonInstance;

                auto defPtr = fnObj.asStructDefShared();
                XInstance inst(def.name, defPtr);

                if (def.isClass)
                {
                    // Class construction: initialize ALL inherited fields to defaults
                    auto allFields = def.allFields();
                    for (const auto &fi : allFields)
                        inst.fields[fi.name] = fi.defaultValue.clone();

                    // Look for __init__ method (own or inherited)
                    auto [initMethodInfo, initOwner] = def.findMethodWithOwner("__init__");
                    if (initMethodInfo && initMethodInfo->fnObject.isFunction())
                    {
                        // Call __init__(self, args...)
                        // Create the instance object — ref-counted so copies share data
                        XObject instObj = XObject::makeInstance(std::move(inst));
                        // Keep a copy — callUserFn will move from initArgs[0]
                        XObject result = instObj;
                        std::vector<XObject> initArgs;
                        initArgs.push_back(std::move(instObj));
                        for (auto &a : args)
                            initArgs.push_back(std::move(a));
                        // Pass correct parent for the class that defines __init__
                        std::shared_ptr<XStructDef> parentDef = nullptr;
                        if (initOwner && initOwner->isClass && !initOwner->parents.empty())
                            parentDef = initOwner->parents[0];
                        {
                            ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, initOwner);
                            callUserFn(initMethodInfo->fnObject.asFunction(), initArgs, node->line, parentDef, namedArgsPtr);
                        }
                        // @immutable: freeze instance after __init__ completes
                        if (def.isImmutable)
                            result.asInstanceMut().frozen = true;
                        // @singleton: cache the instance
                        if (def.isSingleton)
                            defPtr->singletonInstance = result;
                        // Return the instance — `result` shares the same XData,
                        // so mutations by __init__ are visible
                        return result;
                    }
                    else
                    {
                        // No __init__: fall through to struct-style positional/named construction
                        // Merge named arg values into args for raw AST field matching
                        if (hasNamedArgs)
                        {
                            for (auto &[n, v] : namedArgs)
                                args.push_back(std::move(v));
                        }
                        // Check for named arguments
                        bool hasNamed = false;
                        for (const auto &rawArg : node->args)
                            if (dynamic_cast<const NamedArgExpr *>(rawArg.get()))
                            {
                                hasNamed = true;
                                break;
                            }

                        if (hasNamed)
                        {
                            size_t ai = 0;
                            for (const auto &rawArg : node->args)
                            {
                                auto *na = dynamic_cast<const NamedArgExpr *>(rawArg.get());
                                if (!na)
                                    throw ParseError("cannot mix positional and named arguments in class construction", node->line);
                                bool found = false;
                                for (const auto &fi : allFields)
                                    if (fi.name == na->name)
                                    {
                                        found = true;
                                        break;
                                    }
                                if (!found)
                                    throw AttributeError("'" + def.name + "' has no field '" + na->name + "'", node->line);
                                inst.fields[na->name] = std::move(args[ai++]);
                            }
                        }
                        else
                        {
                            if (args.size() > allFields.size())
                                throw ArityError(def.name, (int)allFields.size(), (int)args.size(), node->line);
                            for (size_t i = 0; i < args.size(); i++)
                                inst.fields[allFields[i].name] = std::move(args[i]);
                        }
                        // @immutable: freeze instance after construction
                        if (def.isImmutable)
                            inst.frozen = true;
                        auto resultObj = XObject::makeInstance(std::move(inst));
                        // @singleton: cache the instance
                        if (def.isSingleton)
                            defPtr->singletonInstance = resultObj;
                        return resultObj;
                    }
                }
                else
                {
                    // Struct construction (no __init__): Initialize all fields to their defaults
                    for (const auto &fi : def.fields)
                        inst.fields[fi.name] = fi.defaultValue.clone();

                    // Merge named arg values into args for raw AST field matching
                    if (hasNamedArgs)
                    {
                        for (auto &[n, v] : namedArgs)
                            args.push_back(std::move(v));
                    }

                    // Check for named arguments (NamedArgExpr) from the raw AST
                    bool hasNamed = false;
                    for (const auto &rawArg : node->args)
                    {
                        if (dynamic_cast<const NamedArgExpr *>(rawArg.get()))
                        {
                            hasNamed = true;
                            break;
                        }
                    }

                    if (hasNamed)
                    {
                        size_t ai = 0;
                        for (const auto &rawArg : node->args)
                        {
                            auto *na = dynamic_cast<const NamedArgExpr *>(rawArg.get());
                            if (!na)
                                throw ParseError("cannot mix positional and named arguments in struct construction", node->line);
                            bool found = false;
                            for (const auto &fi : def.fields)
                                if (fi.name == na->name)
                                {
                                    found = true;
                                    break;
                                }
                            if (!found)
                                throw AttributeError("'" + def.name + "' has no field '" + na->name + "'", node->line);
                            inst.fields[na->name] = std::move(args[ai++]);
                        }
                    }
                    else
                    {
                        if (args.size() > def.fields.size())
                            throw ArityError(def.name, (int)def.fields.size(), (int)args.size(), node->line);
                        for (size_t i = 0; i < args.size(); i++)
                            inst.fields[def.fields[i].name] = std::move(args[i]);
                    }

                    return XObject::makeInstance(std::move(inst));
                }
            }
        }

        // ---- Instance method call: obj->method(args) ----
        // The parser rewrites obj->method(a, b) as CallExpr("method", [obj, a, b])
        // So if the first arg is an instance, check its struct for the method.
        // This must be checked BEFORE builtins so struct methods shadow builtin names.
        // Uses findMethodWithOwner() to get the defining class, enabling correct
        // parent resolution in deep inheritance hierarchies.
        if (!args.empty() && args[0].isInstance())
        {
            const XInstance &inst = args[0].asInstance();
            auto [mi, ownerClass] = inst.structDef->findMethodWithOwner(node->callee);
            if (mi && mi->fnObject.isFunction())
            {
                // Check access level for method call
                if (ownerClass)
                    checkAccess(mi->access, node->callee, *ownerClass, node->line);
                // Pass the first parent of the DEFINING class as parentClassDef
                std::shared_ptr<XStructDef> parentDef = nullptr;
                if (ownerClass && ownerClass->isClass && !ownerClass->parents.empty())
                    parentDef = ownerClass->parents[0];
                // Track which class defines this method for access control
                ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, ownerClass);
                return callUserFn(mi->fnObject.asFunction(), args, node->line, parentDef, namedArgsPtr);
            }
            // Function-valued field: obj->cb(args)
            if (node->isMethodCall)
            {
                XObject fieldFn;
                bool hasFieldFn = false;
                {
                    auto lk = args[0].lock();
                    auto fit = inst.fields.find(node->callee);
                    if (fit != inst.fields.end())
                    {
                        fieldFn = fit->second;
                        hasFieldFn = true;
                    }
                }
                if (hasFieldFn)
                {
                    if (inst.structDef)
                    {
                        auto [fi, fieldOwner] = inst.structDef->findFieldWithOwner(node->callee);
                        if (fi && fieldOwner)
                            checkAccess(fi->access, node->callee, *fieldOwner, node->line);
                    }
                    std::vector<XObject> callArgs;
                    callArgs.reserve(args.size() - 1);
                    for (size_t i = 1; i < args.size(); i++)
                        callArgs.push_back(std::move(args[i]));
                    return invokeObject(fieldFn, callArgs, node->callee);
                }
            }
        }

        // ---- Module method call: mod->fn(args) ----
        // The parser rewrites mod->fn(a, b) as CallExpr("fn", [mod, a, b]) with isMethodCall=true.
        // Only dispatch to module exports when this is actually a method call rewrite,
        // NOT when a module just happens to be the first argument of a regular function call.
        // ---- Module method call: mod->fn(args) ----
        if (node->isMethodCall && !args.empty() && args[0].isModule())
        {
            const auto &mod = *args[0].asModuleShared();

            // ---- Handle built-in modules ----
            if (mod.isBuiltin)
            {
                if (moduleRegistry_.moduleHasFunction(mod.name, node->callee))
                {
                    auto it = allBuiltins_.find(node->callee);
                    if (it != allBuiltins_.end())
                    {
                        // Remove the module object from args
                        args.erase(args.begin());
                        // Call the builtin function directly
                        return it->second(args, node->line);
                    }
                }
                throw AttributeError("built-in module '" + mod.name +
                                         "' has no function '" + node->callee + "'",
                                     node->line);
            }

            // ---- Handle user-defined modules ----
            const XObject *exported = mod.getExport(node->callee);
            if (exported && exported->isFunction())
            {
                // Remove the module from args (module functions don't take self)
                args.erase(args.begin());
                return callUserFn(exported->asFunction(), args, node->line, nullptr, namedArgsPtr);
            }
            if (exported && exported->isNativeFn())
            {
                args.erase(args.begin());
                if (hasNamedArgs)
                    throw TypeError("native function '" + node->callee + "' does not accept keyword arguments", node->line);
                return exported->asNativeFn().fn(args, node->line);
            }
            if (exported)
                throw TypeError("'" + node->callee + "' in module '" + mod.name +
                                    "' is not callable",
                                node->line);
            throw AttributeError("module '" + mod.name + "' has no export '" +
                                     node->callee + "'",
                                 node->line);
        }

        // ---- Parent method call: parent->method(args) ----
        // Inside a class method, `parent` is the parent class definition.
        // parent->method(args) should call the parent's method with `self` injected.
        // The parser rewrites parent->method(a, b) as CallExpr("method", [parent, a, b])
        // We detect that the first arg is a STRUCT_DEF (class), look up the method,
        // then replace the first arg with `self` from the current scope.
        // We use findMethodWithOwner to correctly set `parent` for the called method.
        if (!args.empty() && args[0].isStructDef())
        {
            const XStructDef &calledParentDef = args[0].asStructDef();
            if (calledParentDef.isClass)
            {
                // Check for static method call first: ClassName->static_method(args)
                // Static methods don't take `self`, so strip the class def from args
                const XStructMethodInfo *smi = calledParentDef.findStaticMethod(node->callee);
                if (smi && smi->fnObject.isFunction())
                {
                    // Remove the class def from args — static methods have no self
                    args.erase(args.begin());
                    return callUserFn(smi->fnObject.asFunction(), args, node->line, nullptr, namedArgsPtr);
                }

                auto [mi, ownerClass] = calledParentDef.findMethodWithOwner(node->callee);
                if (mi && mi->fnObject.isFunction())
                {
                    // Inject `self` from current scope instead of the class def
                    if (currentEnv_->has("self"))
                    {
                        args[0] = currentEnv_->get("self", node->line);
                        // Pass the owner class's first parent for correct parent chain
                        std::shared_ptr<XStructDef> nextParent = nullptr;
                        if (ownerClass && ownerClass->isClass && !ownerClass->parents.empty())
                            nextParent = ownerClass->parents[0];
                        ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, ownerClass);
                        return callUserFn(mi->fnObject.asFunction(), args, node->line, nextParent, namedArgsPtr);
                    }
                }
            }
        }

        auto bit = builtins_.find(node->callee);
        if (bit != builtins_.end())
        {
            auto result = bit->second(args, node->line);

            // Trace: emit VAR_CHANGED for mutating builtins (push, pop, etc.)
            if (trace_ && trace_->enabled && !args.empty())
            {
                static const std::unordered_set<std::string> mutatingBuiltins = {
                    "push", "pop", "shift", "unshift", "insert", "remove_val",
                    "sort", "sort_desc", "add", "remove", "delete_key", "merge"};
                if (mutatingBuiltins.count(node->callee) && !node->args.empty())
                {
                    // Extract the variable name from the first argument AST node
                    if (auto *id = dynamic_cast<const Identifier *>(node->args[0].get()))
                    {
                        // Re-read the variable's current value after mutation
                        if (currentEnv_->has(id->name))
                        {
                            XObject val = currentEnv_->get(id->name, node->line);
                            trace_->emitVar(TraceEvent::VAR_CHANGED, node->line, id->name,
                                            std::string(xtype_name(val.type())), val.toString(),
                                            node->callee + "()", node->line);
                        }
                    }
                }
            }

            return result;
        }

        // ---- Frozen struct/class construction: ~Name(args...) ----
        if (node->callee.size() > 1 && node->callee[0] == '~')
        {
            std::string baseName = node->callee.substr(1);
            if (currentEnv_->has(baseName))
            {
                XObject fnObj = currentEnv_->get(baseName, node->line);
                if (fnObj.isStructDef())
                {
                    const XStructDef &def = fnObj.asStructDef();

                    // Singleton: return cached instance if it already exists
                    if (def.isSingleton && !def.singletonInstance.isNone())
                        return def.singletonInstance;

                    auto defPtr = fnObj.asStructDefShared();
                    XInstance inst(def.name, defPtr);
                    inst.frozen = true;

                    if (def.isClass)
                    {
                        // Class frozen construction: use allFields, support __init__
                        auto allFields = def.allFields();
                        for (const auto &fi : allFields)
                            inst.fields[fi.name] = fi.defaultValue.clone();

                        auto [initMethodInfo, initOwner] = def.findMethodWithOwner("__init__");
                        if (initMethodInfo && initMethodInfo->fnObject.isFunction())
                        {
                            // Call __init__ — but freeze AFTER init completes
                            inst.frozen = false;
                            XObject instObj = XObject::makeInstance(std::move(inst));
                            // Keep a copy — callUserFn will move from initArgs[0]
                            XObject result = instObj;
                            std::vector<XObject> initArgs;
                            initArgs.push_back(std::move(instObj));
                            for (auto &a : args)
                                initArgs.push_back(std::move(a));
                            std::shared_ptr<XStructDef> parentDef = nullptr;
                            if (initOwner && initOwner->isClass && !initOwner->parents.empty())
                                parentDef = initOwner->parents[0];
                            {
                                ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, initOwner);
                                callUserFn(initMethodInfo->fnObject.asFunction(), initArgs, node->line, parentDef, namedArgsPtr);
                            }
                            // Freeze after __init__ — result shares same XData
                            result.asInstanceMut().frozen = true;
                            return result;
                        }
                        else
                        {
                            // No __init__: struct-style positional/named
                            // Merge named arg values into args for raw AST field matching
                            if (hasNamedArgs)
                            {
                                for (auto &[n, v] : namedArgs)
                                    args.push_back(std::move(v));
                            }
                            bool hasNamed = false;
                            for (const auto &rawArg : node->args)
                                if (dynamic_cast<const NamedArgExpr *>(rawArg.get()))
                                {
                                    hasNamed = true;
                                    break;
                                }
                            if (hasNamed)
                            {
                                size_t ai = 0;
                                for (const auto &rawArg : node->args)
                                {
                                    auto *na = dynamic_cast<const NamedArgExpr *>(rawArg.get());
                                    if (!na)
                                        throw ParseError("cannot mix positional and named arguments in class construction", node->line);
                                    bool found = false;
                                    for (const auto &fi : allFields)
                                        if (fi.name == na->name)
                                        {
                                            found = true;
                                            break;
                                        }
                                    if (!found)
                                        throw AttributeError("'" + def.name + "' has no field '" + na->name + "'", node->line);
                                    inst.fields[na->name] = std::move(args[ai++]);
                                }
                            }
                            else
                            {
                                if (args.size() > allFields.size())
                                    throw ArityError(def.name, (int)allFields.size(), (int)args.size(), node->line);
                                for (size_t i = 0; i < args.size(); i++)
                                    inst.fields[allFields[i].name] = std::move(args[i]);
                            }
                            return XObject::makeInstance(std::move(inst));
                        }
                    }
                    else
                    {
                        // Struct frozen construction (original)
                        for (const auto &fi : def.fields)
                            inst.fields[fi.name] = fi.defaultValue.clone();

                        // Merge named arg values into args for raw AST field matching
                        if (hasNamedArgs)
                        {
                            for (auto &[n, v] : namedArgs)
                                args.push_back(std::move(v));
                        }

                        bool hasNamed = false;
                        for (const auto &rawArg : node->args)
                            if (dynamic_cast<const NamedArgExpr *>(rawArg.get()))
                            {
                                hasNamed = true;
                                break;
                            }

                        if (hasNamed)
                        {
                            size_t ai = 0;
                            for (const auto &rawArg : node->args)
                            {
                                auto *na = dynamic_cast<const NamedArgExpr *>(rawArg.get());
                                if (!na)
                                    throw ParseError("cannot mix positional and named arguments in struct construction", node->line);
                                bool found = false;
                                for (const auto &fi : def.fields)
                                    if (fi.name == na->name)
                                    {
                                        found = true;
                                        break;
                                    }
                                if (!found)
                                    throw AttributeError("'" + def.name + "' has no field '" + na->name + "'", node->line);
                                inst.fields[na->name] = std::move(args[ai++]);
                            }
                        }
                        else
                        {
                            if (args.size() > def.fields.size())
                                throw ArityError(def.name, (int)def.fields.size(), (int)args.size(), node->line);
                            for (size_t i = 0; i < args.size(); i++)
                                inst.fields[def.fields[i].name] = std::move(args[i]);
                        }

                        return XObject::makeInstance(std::move(inst));
                    }
                }
            }
        }

        // If the function exists in a Tier 2 module, give a helpful error
        auto abit = allBuiltins_.find(node->callee);
        if (abit != allBuiltins_.end())
        {
            std::string modName = moduleRegistry_.findModuleForFunction(node->callee);
            throw RuntimeError("'" + node->callee + "' requires: bring * of " + modName,
                               node->line);
        }

        // ---- Instance method call: obj->method(args) ----
        // (Already checked above before builtins, this is a second pass
        //  for the case where the first arg became an instance after the
        //  Tier 2 module check.)
        if (!args.empty() && args[0].isInstance())
        {
            const XInstance &inst = args[0].asInstance();
            auto [mi, ownerClass] = inst.structDef->findMethodWithOwner(node->callee);
            if (mi && mi->fnObject.isFunction())
            {
                if (ownerClass)
                    checkAccess(mi->access, node->callee, *ownerClass, node->line);
                std::shared_ptr<XStructDef> parentDef = nullptr;
                if (ownerClass && ownerClass->isClass && !ownerClass->parents.empty())
                    parentDef = ownerClass->parents[0];
                ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, ownerClass);
                return callUserFn(mi->fnObject.asFunction(), args, node->line, parentDef, namedArgsPtr);
            }
        }

        // ---- Module method call (second pass, after Tier 2 check) ----
        // NOTE: ALready checking it so 2nd time is not needed: Only the first one is needed. The second one is a fallback for cases where the module object was discovered after the Tier 2 check, but since args[0].isModule() is already true early on, the first block will always catch it. The second block is redundant and can be removed
        // if (node->isMethodCall && !args.empty() && args[0].isModule())
        // {
        //     const auto &mod = *args[0].asModuleShared();
        //     const XObject *exported = mod.getExport(node->callee);
        //     if (exported && exported->isFunction())
        //     {
        //         args.erase(args.begin());
        //         return callUserFn(exported->asFunction(), args, node->line);
        //     }
        //     if (exported)
        //         throw TypeError("'" + node->callee + "' in module '" + mod.name + "' is not callable", node->line);
        //     throw AttributeError("module '" + mod.name + "' has no export '" + node->callee + "'", node->line);
        // }

        // Look up user-defined function (throws if not found)
        XObject fnObj;
        try
        {
            fnObj = currentEnv_->get(node->callee, node->line);
        }
        catch (const UndefinedVariableError &)
        {
            throw UndefinedFunctionError(node->callee, node->line);
        }

        // Magic method: __call__ — if the callee is an instance with __call__
        if (fnObj.isInstance())
        {
            XObject result;
            if (callMagicMethod(fnObj, "__call__", args, node->line, result))
                return result;
            throw TypeError("'" + node->callee + "' is not callable (no __call__ method)", node->line);
        }

        if (fnObj.isNativeFn())
        {
            if (hasNamedArgs)
                throw TypeError("native function '" + node->callee + "' does not accept keyword arguments", node->line);
            const auto &native = fnObj.asNativeFn();
            return native.fn(args, node->line);
        }

        if (!fnObj.isFunction())
            throw TypeError("'" + node->callee + "' is not a function", node->line);

        const XFunction &fn = fnObj.asFunction();
        if (!fn.overloads.empty())
        {
            std::vector<const XFunction *> candidates;
            candidates.push_back(&fn);
            for (const auto &ovl : fn.overloads)
                if (ovl.isFunction())
                    candidates.push_back(&ovl.asFunction());

            const XFunction *typeMatch = nullptr;
            const XFunction *arityMatch = nullptr;
            size_t totalArgs = args.size() + (namedArgsPtr ? namedArgsPtr->size() : 0);
            for (const auto *cand : candidates)
            {
                if (!arityMatches(*cand, totalArgs))
                    continue;
                if (namedArgsPtr && !namedArgsPtr->empty())
                {
                    bool allNamesValid = true;
                    for (const auto &[kname, _] : *namedArgsPtr)
                    {
                        if (std::find(cand->params.begin(), cand->params.end(), kname) == cand->params.end())
                        {
                            allNamesValid = false;
                            break;
                        }
                    }
                    if (!allNamesValid)
                        continue;
                }
                if (fnHasTypeAnnotations(*cand))
                {
                    if (typesMatchFn(*cand, args))
                    {
                        typeMatch = cand;
                        break;
                    }
                }
                else
                {
                    if (!arityMatch)
                        arityMatch = cand;
                }
            }
            if (typeMatch)
                return callUserFn(*typeMatch, args, node->line, nullptr, namedArgsPtr);
            if (arityMatch)
                return callUserFn(*arityMatch, args, node->line, nullptr, namedArgsPtr);
            throw TypeError("no matching overload for '" + node->callee +
                                "' with " + std::to_string(totalArgs) + " argument(s)",
                            node->line);
        }

        return callUserFn(fn, args, node->line, nullptr, namedArgsPtr);
    }

    XObject Interpreter::callUserFn(const XFunction &fn, std::vector<XObject> &args, int line,
                                    std::shared_ptr<XStructDef> parentClassDef,
                                    const std::vector<std::pair<std::string, XObject>> *namedArgs)
    {
        if (fn.nativeImpl)
            return fn.nativeImpl(args, line);

        // ---- Keyword argument resolution ----
        // If named args are provided, reorder/fill them into the positional args
        // vector to match parameter names. Done BEFORE generator check so kwargs
        // work with generators too.
        if (namedArgs && !namedArgs->empty())
        {
            // Build a map of param_name -> index
            std::unordered_map<std::string, size_t> paramIndex;
            for (size_t i = 0; i < fn.params.size(); i++)
                paramIndex[fn.params[i]] = i;

            // Expand args to full param size, filling with sentinel "unfilled" values
            size_t totalParams = fn.params.size();
            if (args.size() > totalParams && !fn.isVariadic)
                throw ArityError(fn.name, (int)totalParams, (int)(args.size() + namedArgs->size()), line);

            std::vector<XObject> resolved(totalParams, XObject::makeNone());
            std::vector<bool> filled(totalParams, false);

            // First, place positional args
            for (size_t i = 0; i < args.size() && i < totalParams; i++)
            {
                resolved[i] = std::move(args[i]);
                filled[i] = true;
            }

            // Preserve any extra positional args for variadic parameters
            if (fn.isVariadic && args.size() > totalParams)
            {
                for (size_t i = totalParams; i < args.size(); i++)
                    resolved.push_back(std::move(args[i]));
            }

            // Then, place named args by matching parameter names
            for (const auto &[name, value] : *namedArgs)
            {
                auto it = paramIndex.find(name);
                if (it == paramIndex.end())
                    throw TypeError("'" + fn.name + "()' got an unexpected keyword argument '" + name + "'", line);
                size_t idx = it->second;
                if (filled[idx])
                    throw TypeError("'" + fn.name + "()' got multiple values for argument '" + name + "'", line);
                resolved[idx] = value;
                filled[idx] = true;
            }

            // Fill unfilled slots with defaults
            for (size_t i = 0; i < totalParams; i++)
            {
                if (!filled[i])
                {
                    if (i < fn.defaults.size() && fn.defaults[i] != nullptr)
                        resolved[i] = eval(fn.defaults[i]);
                    else
                        throw TypeError("'" + fn.name + "()' missing required argument: '" + fn.params[i] + "'", line);
                }
            }

            args = std::move(resolved);
        }

        // If this is a generator function, create a generator instead of executing
        if (fn.isGenerator)
            return createGenerator(fn, args, line);

        size_t minRequired = 0;
        // Count required params (those without defaults)
        for (size_t i = 0; i < fn.params.size(); i++)
        {
            if (i >= fn.defaults.size() || fn.defaults[i] == nullptr)
                minRequired = i + 1;
        }

        // Arity check with defaults and variadic
        if (fn.isVariadic)
        {
            // Variadic: need at least minRequired args
            if (args.size() < minRequired)
                throw ArityError(fn.name, (int)minRequired, (int)args.size(), line);
        }
        else
        {
            // Non-variadic: need at least minRequired, at most fn.params.size()
            if (args.size() < minRequired)
                throw ArityError(fn.name, (int)minRequired, (int)args.size(), line);
            if (args.size() > fn.params.size())
                throw ArityError(fn.name, (int)fn.params.size(), (int)args.size(), line);
        }

        // Recursion guard
        if (callDepth_ >= MAX_CALL_DEPTH)
            throw RecursionError(MAX_CALL_DEPTH, line);

        // Lexical scoping: parent = the environment where the function was *defined*
        auto fnEnv = std::make_shared<Environment>(fn.closureEnv ? fn.closureEnv : currentEnv_);

        // Bind parameters
        for (size_t i = 0; i < fn.params.size(); i++)
        {
            if (i < args.size())
            {
                fnEnv->define(fn.params[i], std::move(args[i]));
            }
            else if (i < fn.defaults.size() && fn.defaults[i] != nullptr)
            {
                // Evaluate default value in the closure environment
                fnEnv->define(fn.params[i], eval(fn.defaults[i]));
            }
            else
            {
                fnEnv->define(fn.params[i], XObject::makeNone());
            }
        }

        // Bind variadic parameter: collect remaining args into a list
        if (fn.isVariadic && !fn.variadicName.empty())
        {
            XList varArgs;
            for (size_t i = fn.params.size(); i < args.size(); i++)
            {
                varArgs.push_back(std::move(args[i]));
            }
            fnEnv->define(fn.variadicName, XObject::makeList(std::move(varArgs)));
        }

        // If a parent class definition was explicitly provided, bind `parent`
        // This enables parent->method(args) calls inside class methods.
        // The parentClassDef is the FIRST parent of the class that DEFINES the
        // method being called, ensuring correct parent resolution in deep hierarchies.
        if (parentClassDef)
        {
            fnEnv->define("parent", XObject::makeStructDef(parentClassDef));
        }
        else
        {
            // Fallback: if no explicit parent provided but self is a class instance
            // parameter, use the instance's class parents (works for single-level
            // hierarchies). We check fn.params rather than walking the scope chain
            // to avoid traversing potentially-dangling closure environments.
            bool hasSelfParam = false;
            for (const auto &p : fn.params)
                if (p == "self")
                {
                    hasSelfParam = true;
                    break;
                }
            if (hasSelfParam && fnEnv->has("self"))
            {
                XObject selfObj = fnEnv->get("self", line);
                if (selfObj.isInstance())
                {
                    const XInstance &selfInst = selfObj.asInstance();
                    if (selfInst.structDef && selfInst.structDef->isClass &&
                        !selfInst.structDef->parents.empty())
                    {
                        fnEnv->define("parent",
                                     XObject::makeStructDef(selfInst.structDef->parents[0]));
                    }
                }
            }
        }

        // Execute body, catching GiveSignal for return values
        callDepth_++;
        uint32_t callerFileId = currentProgram_ ? currentProgram_->fileId : 0;
        SourceSpan callSpan{callerFileId, line, 0, line, 0};
        std::string callerFile = (callerFileId != 0) ? sourceMap_.filePath(callerFileId) : sourceFile_;
        callStack_.push_back({fn.name, line, callSpan, callerFile});
        auto savedEnv = currentEnv_;
        auto savedProgram = currentProgram_;
        auto savedSourceFile = sourceFile_;
        struct FnProgramGuard
        {
            std::shared_ptr<const Program> &curProg;
            std::shared_ptr<const Program> prevProg;
            std::string &curFile;
            std::string prevFile;
            ~FnProgramGuard()
            {
                curProg = std::move(prevProg);
                curFile = std::move(prevFile);
            }
        } fnProgGuard{currentProgram_, std::move(savedProgram), sourceFile_, std::move(savedSourceFile)};
        if (fn.owningProgram)
        {
            currentProgram_ = fn.owningProgram;
            if (fn.owningProgram->fileId != 0)
                sourceFile_ = sourceMap_.filePath(fn.owningProgram->fileId);
        }
        currentEnv_ = fnEnv;

        // @debug on fn: auto-enable tracing for this function call
        bool debugFnRestore = false;
        bool debugFnPrevEnabled = false;
        if (trace_ && trace_->isFunctionDebugEnabled(fn.name))
        {
            debugFnPrevEnabled = trace_->enabled;
            trace_->enabled = true;
            debugFnRestore = true;
        }

        // Trace: function called
        if (trace_ && trace_->enabled)
        {
            trace_->emitFn(TraceEvent::FN_CALLED, line, fn.name,
                           std::to_string(args.size()) + " args", "",
                           "call", line);
            trace_->pushCallStack(fn.name);
        }

        // @profile fn: start timing if this function is profiled
        bool isProfiling = trace_ && trace_->isFunctionProfiled(fn.name);
        auto profileStart = isProfiling ? std::chrono::high_resolution_clock::now()
                                        : std::chrono::high_resolution_clock::time_point{};

        XObject result = XObject::makeNone();
        try
        {
            // Lambda with single expression — evaluate and return it
            if (fn.lambdaSingleExpr)
            {
                result = eval(fn.lambdaSingleExpr);
            }
            else if (fn.body)
            {
                for (const auto &stmt : *fn.body)
                {
                    exec(stmt.get());
                }
            }
        }
        catch (GiveSignal &sig)
        {
            result = std::move(sig.value);
        }
        catch (const BreakSignal &bs)
        {
            if (!tracebackCaptured_)
            {
                lastTraceback_ = callStack_;
                tracebackCaptured_ = true;
            }
            if (!callStack_.empty())
                callStack_.pop_back();
            currentEnv_ = savedEnv;
            callDepth_--;
            if (trace_ && trace_->enabled)
                trace_->popCallStack();
            if (debugFnRestore)
                trace_->enabled = debugFnPrevEnabled;
            throw RuntimeError("break outside of loop", bs.line);
        }
        catch (const ContinueSignal &cs)
        {
            if (!tracebackCaptured_)
            {
                lastTraceback_ = callStack_;
                tracebackCaptured_ = true;
            }
            if (!callStack_.empty())
                callStack_.pop_back();
            currentEnv_ = savedEnv;
            callDepth_--;
            if (trace_ && trace_->enabled)
                trace_->popCallStack();
            if (debugFnRestore)
                trace_->enabled = debugFnPrevEnabled;
            throw RuntimeError("continue outside of loop", cs.line);
        }
        catch (...)
        {
            // Snapshot the call stack for traceback BEFORE unwinding
            if (!tracebackCaptured_)
            {
                lastTraceback_ = callStack_;
                tracebackCaptured_ = true;
            }

            // Cleanup call stack on any exception before re-throwing
            if (!callStack_.empty())
                callStack_.pop_back();
            currentEnv_ = savedEnv;
            callDepth_--;

            if (trace_ && trace_->enabled)
                trace_->popCallStack();
            if (debugFnRestore)
                trace_->enabled = debugFnPrevEnabled;

            throw;
        }

        // @profile fn: emit profile result with execution time
        if (isProfiling)
        {
            auto profileEnd = std::chrono::high_resolution_clock::now();
            auto durationUs = std::chrono::duration_cast<std::chrono::microseconds>(profileEnd - profileStart).count();
            std::string timeStr;
            if (durationUs < 1000)
                timeStr = std::to_string(durationUs) + "µs";
            else if (durationUs < 1000000)
                timeStr = std::to_string(durationUs / 1000) + "." + std::to_string((durationUs % 1000) / 100) + "ms";
            else
                timeStr = std::to_string(durationUs / 1000000) + "." + std::to_string((durationUs % 1000000) / 100000) + "s";
            // Print profile result
            std::cout << "[PROFILE] " << fn.name << ": " << timeStr << std::endl;
            // Emit trace event
            if (trace_->enabled)
            {
                trace_->emit(TraceEvent::PROFILE_RESULT, line, fn.name, "", timeStr);
            }
        }

        // Trace: function returned
        if (trace_ && trace_->enabled)
        {
            trace_->emitFn(TraceEvent::FN_RETURNED, line, fn.name,
                           "", result.toString(),
                           "return", line);
            trace_->popCallStack();
        }

        // @debug on fn: restore previous tracing state
        if (debugFnRestore)
            trace_->enabled = debugFnPrevEnabled;

        currentEnv_ = savedEnv;
        callDepth_--;
        if (!callStack_.empty())
            callStack_.pop_back();
        return result;
    }

    // ---- Index access: obj[index] ------------------------------------------

    static size_t resolveIndex64(const XObject &idx, size_t size, const std::string &kind, int line)
    {
        if (!idx.isInt())
            throw TypeError(kind + " index must be an int", line);
        int64_t index = idx.asInt();
        int64_t sz = static_cast<int64_t>(size);
        if (index < 0)
            index += sz;
        if (index < 0 || index >= sz)
            throw IndexError(kind + " index " + std::to_string(index) + " out of range (size " +
                                 std::to_string(size) + ")",
                             line);
        return static_cast<size_t>(index);
    }

    XObject Interpreter::evalIndex(const IndexAccess *node)
    {
        XObject obj = eval(node->object.get());
        XObject idx = eval(node->index.get());

        // Magic method: __get__(self, key) for instances
        if (obj.isInstance())
        {
            XObject result;
            std::vector<XObject> getArgs = {idx};
            if (callMagicMethod(obj, "__get__", getArgs, node->line, result))
                return result;
        }

        if (obj.isList())
        {
            auto lk = obj.lock();
            const auto &list = obj.asList();
            return list[resolveIndex64(idx, list.size(), "list", node->line)];
        }

        if (obj.isTuple())
        {
            const auto &tup = obj.asTuple();
            return tup[resolveIndex64(idx, tup.size(), "tuple", node->line)];
        }

        if (obj.isMap())
        {
            auto lk = obj.lock();
            // Map keys can be any hashable type — look up by XObject key
            const XObject *val = obj.asMap().get(idx);
            if (!val)
            {
                if (idx.isString())
                    throw KeyError(idx.asString(), node->line);
                else
                    throw KeyError(idx.toString(), node->line);
            }
            return *val;
        }

        if (obj.isString())
        {
            const auto &str = obj.asString();
            return XObject::makeString(std::string(1, str[resolveIndex64(idx, str.size(), "string", node->line)]));
        }

        throw TypeError("indexing not supported on " + std::string(xtype_name(obj.type())), node->line);
    }

    // ---- Slice access: obj[start:end:step] ---------------------------------

    XObject Interpreter::evalSlice(const SliceExpr *node)
    {
        XObject obj = eval(node->object.get());

        // Helper: resolve slice indices with Python-like semantics
        auto resolveSlice = [&](int64_t size, bool hasStart, int64_t rawStart,
                                bool hasEnd, int64_t rawEnd,
                                int64_t step) -> std::tuple<int64_t, int64_t, int64_t>
        {
            if (step == 0)
                throw ValueError("slice step cannot be zero", node->line);

            int64_t start, end;
            if (step > 0)
            {
                start = hasStart ? rawStart : 0;
                end = hasEnd ? rawEnd : size;
            }
            else
            {
                start = hasStart ? rawStart : size - 1;
                end = hasEnd ? rawEnd : -(size + 1);
            }

            // Clamp negative indices
            if (start < 0)
                start += size;
            if (end < 0)
                end += size;

            // Clamp to bounds
            if (step > 0)
            {
                if (start < 0)
                    start = 0;
                if (start > size)
                    start = size;
                if (end < 0)
                    end = 0;
                if (end > size)
                    end = size;
            }
            else
            {
                if (start < -1)
                    start = -1;
                if (start >= size)
                    start = size - 1;
                if (end < -1)
                    end = -1;
                if (end >= size)
                    end = size - 1;
            }

            return {start, end, step};
        };

        // Evaluate optional slice components
        bool hasStart = (node->start != nullptr);
        bool hasEnd = (node->end != nullptr);
        int64_t rawStart = 0, rawEnd = 0, step = 1;

        if (hasStart)
        {
            XObject s = eval(node->start.get());
            if (!s.isInt())
                throw TypeError("slice start must be an int", node->line);
            rawStart = s.asInt();
        }
        if (hasEnd)
        {
            XObject e = eval(node->end.get());
            if (!e.isInt())
                throw TypeError("slice end must be an int", node->line);
            rawEnd = e.asInt();
        }
        if (node->step)
        {
            XObject st = eval(node->step.get());
            if (!st.isInt())
                throw TypeError("slice step must be an int", node->line);
            step = st.asInt();
        }

        // List slicing
        if (obj.isList())
        {
            auto lk = obj.lock();
            const auto &list = obj.asList();
            auto [start, end, s] = resolveSlice((int)list.size(), hasStart, rawStart, hasEnd, rawEnd, step);
            std::vector<XObject> result;
            if (s > 0)
            {
                for (int i = start; i < end; i += s)
                    result.push_back(list[i]);
            }
            else
            {
                for (int i = start; i > end; i += s)
                    result.push_back(list[i]);
            }
            return XObject::makeList(std::move(result));
        }

        // Tuple slicing
        if (obj.isTuple())
        {
            const auto &tup = obj.asTuple();
            auto [start, end, s] = resolveSlice((int)tup.size(), hasStart, rawStart, hasEnd, rawEnd, step);
            std::vector<XObject> result;
            if (s > 0)
            {
                for (int i = start; i < end; i += s)
                    result.push_back(tup[i]);
            }
            else
            {
                for (int i = start; i > end; i += s)
                    result.push_back(tup[i]);
            }
            return XObject::makeTuple(std::move(result));
        }

        // String slicing
        if (obj.isString())
        {
            const auto &str = obj.asString();
            auto [start, end, s] = resolveSlice((int)str.size(), hasStart, rawStart, hasEnd, rawEnd, step);
            std::string result;
            if (s > 0)
            {
                for (int i = start; i < end; i += s)
                    result += str[i];
            }
            else
            {
                for (int i = start; i > end; i += s)
                    result += str[i];
            }
            return XObject::makeString(std::move(result));
        }

        throw TypeError("slicing not supported on " + std::string(xtype_name(obj.type())), node->line);
    }

    // ---- Member access: obj->member ----------------------------------------

    XObject Interpreter::evalMember(const MemberAccess *node)
    {
        XObject obj = eval(node->object.get());

        if (obj.isMap())
        {
            auto lk = obj.lock();
            const XObject *val = obj.asMap().get(node->member);
            if (!val)
                throw KeyError(node->member, node->line);
            return *val;
        }

        // Enum member access: Color->Red
        if (obj.isEnum())
        {
            const auto &e = obj.asEnum();
            auto it = e.members.find(node->member);
            if (it == e.members.end())
                throw KeyError(node->member + " is not a member of enum " + e.name, node->line);
            return it->second;
        }

        // Bytes member access for properties
        if (obj.isBytes())
        {
            if (node->member == "length" || node->member == "len")
                return XObject::makeInt(static_cast<int64_t>(obj.asBytes().data.size()));
        }

        // Instance field access: inst->field
        if (obj.isInstance())
        {
            const XInstance &inst = obj.asInstance();

            // Check for property getter first: get name(self) : ... ;
            if (inst.structDef && inst.structDef->isClass)
            {
                const XPropertyInfo *prop = inst.structDef->findProperty(node->member);
                if (prop)
                {
                    checkAccess(prop->access, node->member, *inst.structDef, node->line);
                    if (prop->getter.isNone())
                        throw AttributeError("property '" + node->member + "' is write-only", node->line);
                    // Call the getter with (self)
                    const XFunction &getterFn = prop->getter.asFunction();
                    std::vector<XObject> getterArgs;
                    getterArgs.push_back(obj);
                    // Set executingMethodClass_ for access control inside getter
                    ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, inst.structDef.get());
                    return callUserFn(getterFn, getterArgs, node->line);
                }
            }

            XObject fieldVal;
            bool hasField = false;
            {
                auto lk = obj.lock();
                auto it = inst.fields.find(node->member);
                if (it != inst.fields.end())
                {
                    fieldVal = it->second;
                    hasField = true;
                }
            }
            if (hasField)
            {
                // Check field access level
                if (inst.structDef && inst.structDef->isClass)
                {
                    auto [fi, ownerClass] = inst.structDef->findFieldWithOwner(node->member);
                    if (fi && ownerClass)
                        checkAccess(fi->access, node->member, *ownerClass, node->line);
                }
                return fieldVal;
            }

            // Check if it's a method name (for passing methods as values)
            // Uses findMethod() to search the full inheritance chain
            if (inst.structDef)
            {
                auto [mi, ownerClass] = inst.structDef->findMethodWithOwner(node->member);
                if (mi)
                {
                    if (ownerClass)
                        checkAccess(mi->access, node->member, *ownerClass, node->line);
                    return mi->fnObject;
                }
            }

            throw AttributeError("'" + inst.typeName + "' has no field '" + node->member + "'", node->line);
        }

        // Struct/Class definition member access — allows parent->method and static member references
        if (obj.isStructDef())
        {
            const XStructDef &def = obj.asStructDef();

            // Check static fields first (ClassName->staticField)
            const XStructFieldInfo *sfi = def.findStaticField(node->member);
            if (sfi)
                return sfi->defaultValue;

            // Check static methods (ClassName->staticMethod)
            const XStructMethodInfo *smi = def.findStaticMethod(node->member);
            if (smi)
                return smi->fnObject;

            // Allow instance method lookup on class definitions (for parent->method patterns)
            const XStructMethodInfo *mi = def.findMethod(node->member);
            if (mi)
                return mi->fnObject;
            std::string kind = def.isClass ? "class" : "struct";
            throw AttributeError("'" + def.name + "' " + kind + " has no member '" + node->member + "'", node->line);
        }

        // Module member access: mod->name (exported symbol or submodule)
        if (obj.isModule())
        {
            const auto &mod = *obj.asModuleShared();

            // __name__ dunder
            if (node->member == "__name__")
                return XObject::makeString(mod.qualifiedName());
            // __file__ / __path__ — absolute source path
            if (node->member == "__file__" || node->member == "__path__")
                return XObject::makeString(mod.filePath);
            // __module__ — parent module name
            if (node->member == "__module__")
            {
                if (mod.parentName.empty())
                    return XObject::makeNone();
                return XObject::makeString(mod.parentName);
            }
            // __version__ — user-set version string
            if (node->member == "__version__")
            {
                if (mod.version.empty())
                    return XObject::makeNone();
                return XObject::makeString(mod.version);
            }
            // __cached__ — path to .xelc bytecode (future)
            if (node->member == "__cached__")
            {
                if (mod.cachedPath.empty())
                    return XObject::makeNone();
                return XObject::makeString(mod.cachedPath);
            }
            // __exports__ — list of exported names
            if (node->member == "__exports__")
            {
                XList names;
                for (const auto &n : mod.exportNames())
                    names.push_back(XObject::makeString(n));
                return XObject::makeList(std::move(names));
            }
            // __submodules__ — list of submodule names
            if (node->member == "__submodules__")
            {
                XList names;
                for (const auto &n : mod.submoduleNames())
                    names.push_back(XObject::makeString(n));
                return XObject::makeList(std::move(names));
            }

            // Check exports
            const XObject *val = mod.getExport(node->member);
            if (val)
                return *val;

            // Check submodules
            if (mod.hasSubmodule(node->member))
            {
                auto sub = mod.submodules.at(node->member);
                return XObject::makeModule(sub);
            }

            throw AttributeError("module '" + mod.name + "' has no export '" + node->member + "'", node->line);
        }

        throw TypeError("member access (->) not supported on " +
                            std::string(xtype_name(obj.type())),
                        node->line);
    }

    // ---- List literal ------------------------------------------------------

    XObject Interpreter::evalList(const ListLiteral *node)
    {
        XList elements;
        for (const auto &elem : node->elements)
        {
            // Handle spread expressions within list literals
            if (auto *spread = dynamic_cast<const SpreadExpr *>(elem.get()))
            {
                XObject val = eval(spread->operand.get());
                if (!val.isList())
                    throw TypeError("spread operator requires a list, got " +
                                        std::string(xtype_name(val.type())),
                                    spread->line);
                for (const auto &item : val.asList())
                    elements.push_back(item);
            }
            else
            {
                elements.push_back(eval(elem.get()));
            }
        }
        return XObject::makeList(std::move(elements));
    }

    // ---- Map literal -------------------------------------------------------

    XObject Interpreter::evalMap(const MapLiteral *node)
    {
        XMap map;
        for (const auto &entry : node->entries)
        {
            XObject key = eval(entry.first.get());
            map.set(key, eval(entry.second.get()));
        }
        return XObject::makeMap(std::move(map));
    }

    // ---- Tuple literal -----------------------------------------------------

    XObject Interpreter::evalTuple(const TupleLiteral *node)
    {
        XTuple elements;
        for (const auto &elem : node->elements)
        {
            elements.push_back(eval(elem.get()));
        }
        return XObject::makeTuple(std::move(elements));
    }

    // ---- Set literal -------------------------------------------------------

    XObject Interpreter::evalSet(const SetLiteral *node)
    {
        XSet set;
        for (const auto &elem : node->elements)
        {
            XObject val = eval(elem.get());
            if (!isHashable(val))
                throw HashError("set elements must be hashable (immutable), got " +
                                    std::string(xtype_name(val.type())),
                                node->line);
            set.add(val);
        }
        return XObject::makeSet(std::move(set));
    }

    // ---- Frozen set literal ------------------------------------------------

    XObject Interpreter::evalFrozenSet(const FrozenSetLiteral *node)
    {
        XSet set;
        for (const auto &elem : node->elements)
        {
            XObject val = eval(elem.get());
            if (!isHashable(val))
                throw HashError("frozen set elements must be hashable (immutable), got " +
                                    std::string(xtype_name(val.type())),
                                node->line);
            set.add(val);
        }
        return XObject::makeFrozenSet(std::move(set));
    }

    // ---- Shell command expression -------------------------------------------

    XObject Interpreter::evalShellCmd(const ShellCmdExpr *node)
    {
        // Execute the shell command and collect stdout
        std::string cmd = node->command;
#if defined(_WIN32) || defined(_WIN64)
        FILE *pipe = _popen(cmd.c_str(), "r");
#else
        FILE *pipe = popen(cmd.c_str(), "r");
#endif
        if (!pipe)
            throw RuntimeError("Shell command failed to execute: " + cmd, node->line);

        std::string output;
        char buf[4096];
        while (fgets(buf, sizeof(buf), pipe))
            output += buf;

#if defined(_WIN32) || defined(_WIN64)
        int exitCode = _pclose(pipe);
#else
        int exitCode = pclose(pipe);
#endif
        (void)exitCode;

        // Split output into lines
        std::vector<XObject> lines;
        std::istringstream ss(output);
        std::string line;
        while (std::getline(ss, line))
        {
            // Remove trailing \r on Windows
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back(XObject::makeString(line));
        }

        return XObject::makeList(std::move(lines));
    }

    XObject Interpreter::evalShellBlock(const ShellBlock *node)
    {
        std::string stdinMode = (node->mode == ShellBlockMode::PLAIN) ? "inherit" : "closed";
        bool check = (node->mode == ShellBlockMode::PLAIN) ? true : false;
        double timeoutSeconds = 0.0;
        bool hasMaxOutputLimit = (node->mode != ShellBlockMode::PLAIN);
        size_t maxOutputBytes = 16 * 1024 * 1024;
        std::string cwd = "";
        std::unordered_map<std::string, std::string> envMap;

        for (const auto &opt : node->options)
        {
            XObject val = eval(opt.value.get());
            if (opt.name == "timeout")
            {
                if (!val.isInt() && !val.isFloat())
                    throw TypeError("timeout option must be a number", opt.line);
                timeoutSeconds = val.asNumber();
                if (timeoutSeconds < 0.0)
                    throw ValueError("timeout option must be non-negative", opt.line);
            }
            else if (opt.name == "max_output")
            {
                if (!val.isInt())
                    throw TypeError("max_output option must be an integer", opt.line);
                int64_t bytes = val.asInt();
                if (bytes < 0)
                    throw ValueError("max_output option must be non-negative", opt.line);
                hasMaxOutputLimit = true;
                maxOutputBytes = static_cast<size_t>(bytes);
            }
            else if (opt.name == "stdin")
            {
                if (!val.isString())
                    throw TypeError("stdin option must be a string ('closed' or 'inherit')", opt.line);
                std::string s = val.asString();
                if (s != "closed" && s != "inherit")
                    throw ValueError("stdin option must be 'closed' or 'inherit', got '" + s + "'", opt.line);
                stdinMode = s;
            }
            else if (opt.name == "check")
            {
                if (!val.isBool())
                    throw TypeError("check option must be a boolean", opt.line);
                check = val.asBool();
            }
            else if (opt.name == "cwd")
            {
                if (!val.isString())
                    throw TypeError("cwd option must be a string", opt.line);
                cwd = val.asString();
                if (access(cwd.c_str(), F_OK) != 0)
                    throw ProcessError("cwd directory does not exist: " + cwd, opt.line);
            }
            else if (opt.name == "env")
            {
                if (!val.isMap())
                    throw TypeError("env option must be a map", opt.line);
                for (auto it = val.asMap().begin(); it.valid(); it.next())
                {
                    std::string k = it.key().isString() ? it.key().asString() : it.key().toString();
                    if (k.rfind("XELL_", 0) == 0)
                        throw ValueError("User env cannot define variables starting with 'XELL_'", opt.line);
                    envMap[k] = it.value().isString() ? it.value().asString() : it.value().toString();
                }
            }
        }

        std::string shellPath = ShellAdapter::findShellExecutable();

        if (!ShellAdapter::isPosixShell(shellPath) && !node->interpolatedExprs.empty())
        {
            throw RuntimeError("Shell interpolation @{...} is not supported for shell: " + shellPath, node->line);
        }

        // Assemble script with interpolation
        std::string script;
        size_t exprIdx = 0;

        for (const auto &seg : node->segments)
        {
            if (!seg.isExpr)
            {
                script += seg.text;
            }
            else
            {
                XObject val = eval(node->interpolatedExprs[exprIdx].get());

                if (val.isMap())
                {
                    throw TypeError("Dictionary interpolation inside shell block is not supported", seg.line);
                }

                if (val.isList())
                {
                    const auto &list = val.asList();
                    std::string expansion;
                    for (size_t i = 0; i < list.size(); ++i)
                    {
                        if (list[i].isMap() || list[i].isList())
                        {
                            throw TypeError("Nested containers inside list interpolation are not supported", seg.line);
                        }
                        std::string varName = "XELL_" + std::to_string(exprIdx) + "_" + std::to_string(i);
                        envMap[varName] = list[i].isString() ? list[i].asString() : list[i].toString();

                        if (i > 0)
                            expansion += " ";

                        if (seg.quoteContext == ShellQuoteContext::UNQUOTED)
                        {
                            expansion += "\"$" + varName + "\"";
                        }
                        else
                        {
                            expansion += "$" + varName;
                        }
                    }
                    script += expansion;
                }
                else
                {
                    std::string varName = "XELL_" + std::to_string(exprIdx);
                    envMap[varName] = val.isString() ? val.asString() : val.toString();

                    if (seg.quoteContext == ShellQuoteContext::UNQUOTED)
                    {
                        script += "\"$" + varName + "\"";
                    }
                    else
                    {
                        script += "$" + varName;
                    }
                }

                exprIdx++;
            }
        }

        std::string failFast = ShellAdapter::getFailFastPrefix(shellPath);
        std::string fullScript = failFast + script;

        ProcessOptions popts;
        popts.stdinMode = stdinMode;
        popts.captureStdout = (node->mode == ShellBlockMode::CAPTURE);
        popts.captureStderr = (node->mode == ShellBlockMode::CAPTURE);
        popts.timeoutSeconds = timeoutSeconds;
        popts.hasMaxOutputLimit = hasMaxOutputLimit;
        popts.maxOutputBytes = maxOutputBytes;
        popts.cwd = cwd;
        popts.env = std::move(envMap);

        std::vector<std::string> argv = {shellPath, "-c", fullScript};
        ProcessExecutionResult result = ShellRunner::run(argv, popts, node->line);

        if (result.timedOut)
        {
            throw ShellTimeoutError("Shell block timed out after " + std::to_string(timeoutSeconds) + "s",
                                    node->line, result.stdoutStr, result.stderrStr);
        }

        if (result.outputLimitExceeded)
        {
            throw ShellOutputLimitError("Shell block output limit exceeded (" + std::to_string(maxOutputBytes) + " bytes)",
                                        node->line, result.stdoutStr, result.stderrStr);
        }

        if (check && !result.success)
        {
            int linesInPrefix = 0;
            for (char ch : failFast)
            {
                if (ch == '\n')
                    linesInPrefix++;
            }

            int shellLine = -1;
            std::regex re(R"((?:line\s+|:\s*)(\d+):)");
            std::smatch match;
            if (std::regex_search(result.stderrStr, match, re))
            {
                try
                {
                    int reported = std::stoi(match[1].str());
                    int adjusted = reported - linesInPrefix;
                    if (adjusted >= 1)
                        shellLine = adjusted;
                }
                catch (...)
                {
                }
            }

            std::string reason = "Shell block failed with exit code " + std::to_string(result.exitCode);
            if (result.signalNum > 0)
            {
                reason = "Shell block killed by signal " + std::to_string(result.signalNum);
            }
            if (shellLine > 0)
            {
                reason += " (shell line " + std::to_string(shellLine) + ")";
            }
            if (!result.stderrStr.empty())
            {
                size_t newlinePos = result.stderrStr.find('\n');
                std::string firstErr = (newlinePos == std::string::npos) ? result.stderrStr : result.stderrStr.substr(0, newlinePos);
                size_t start = firstErr.find_first_not_of(" \t\r\n");
                size_t end = firstErr.find_last_not_of(" \t\r\n");
                if (start != std::string::npos && end != std::string::npos)
                {
                    firstErr = firstErr.substr(start, end - start + 1);
                    reason += ": " + firstErr;
                }
            }
            throw ShellProcessError(reason, node->line, result.stdoutStr, result.stderrStr,
                                    result.exitCode, result.signalNum, shellLine);
        }

        if (node->mode == ShellBlockMode::CAPTURE)
        {
            XMap res;
            res.set("stdout", XObject::makeString(result.stdoutStr));
            res.set("stderr", XObject::makeString(result.stderrStr));
            res.set("code", XObject::makeInt(result.exitCode));
            res.set("exit_code", XObject::makeInt(result.exitCode));
            res.set("signal", XObject::makeInt(result.signalNum));
            res.set("success", XObject::makeBool(result.success));
            return XObject::makeMap(std::move(res));
        }
        else
        {
            return XObject::makeInt(result.exitCode);
        }
    }

    // ---- Comprehension helpers (shared recursive iteration) ----------------

    // Recursively iterate through comprehension clauses.
    // For each complete combination, calls emitFn with the current environment.
    void Interpreter::runCompClauses(
        const std::vector<CompClause> &clauses,
        size_t idx,
        const std::function<void()> &emitFn)
    {
        if (idx >= clauses.size())
        {
            emitFn();
            return;
        }

        const auto &clause = clauses[idx];
        if (!clause.isFor)
        {
            // if-clause: evaluate condition, skip if falsy
            XObject cond = eval(clause.condition.get());
            if (cond.truthy())
                runCompClauses(clauses, idx + 1, emitFn);
            return;
        }

        // for-clause: iterate over the iterable
        XObject src = eval(clause.iterable.get());
        auto items = materializeIterable(src, 0);

        for (size_t i = 0; i < items.size(); i++)
        {
            if (clause.vars.size() == 1)
            {
                currentEnv_->define(clause.vars[0], items[i]);
            }
            else
            {
                // Destructuring: items[i] must be a list/tuple
                const auto &val = items[i];
                if (val.type() == XType::LIST)
                {
                    auto &lst = val.asList();
                    for (size_t v = 0; v < clause.vars.size(); v++)
                        currentEnv_->define(clause.vars[v],
                                            v < lst.size() ? lst[v] : XObject::makeNone());
                }
                else if (val.type() == XType::TUPLE)
                {
                    auto &tup = val.asTuple();
                    for (size_t v = 0; v < clause.vars.size(); v++)
                        currentEnv_->define(clause.vars[v],
                                            v < tup.size() ? tup[v] : XObject::makeNone());
                }
                else
                {
                    throw TypeError("Cannot destructure non-list/tuple value in comprehension", 0);
                }
            }
            runCompClauses(clauses, idx + 1, emitFn);
        }
    }

    // ---- List comprehension: [expr for x in iterable if cond ...] ----------

    XObject Interpreter::evalListComprehension(const ListComprehension *node)
    {
        auto compEnv = std::make_shared<Environment>(currentEnv_);
        ScopedRestore<std::shared_ptr<Environment>> envGuard(currentEnv_, compEnv);

        std::vector<XObject> result;
        runCompClauses(node->clauses, 0, [&]()
                       { result.push_back(eval(node->valueExpr.get())); });

        return XObject::makeList(std::move(result));
    }

    // ---- Set comprehension: {expr for x in iterable if cond ...} -----------

    XObject Interpreter::evalSetComprehension(const SetComprehension *node)
    {
        auto compEnv = std::make_shared<Environment>(currentEnv_);
        ScopedRestore<std::shared_ptr<Environment>> envGuard(currentEnv_, compEnv);

        XSet set;
        runCompClauses(node->clauses, 0, [&]()
                       {
            XObject val = eval(node->valueExpr.get());
            if (!isHashable(val))
                throw HashError("set comprehension elements must be hashable", node->line);
            set.add(val); });

        return XObject::makeSet(std::move(set));
    }

    // ---- Map comprehension: {key: val for x in iterable if cond ...} -------

    XObject Interpreter::evalMapComprehension(const MapComprehension *node)
    {
        auto compEnv = std::make_shared<Environment>(currentEnv_);
        ScopedRestore<std::shared_ptr<Environment>> envGuard(currentEnv_, compEnv);

        XMap map;
        runCompClauses(node->clauses, 0, [&]()
                       {
            XObject key = eval(node->keyExpr.get());
            XObject val = eval(node->valueExpr.get());
            map.set(key, val); });

        return XObject::makeMap(std::move(map));
    }

    // ---- Ternary expression: value if condition else alternative -----------

    XObject Interpreter::evalTernary(const TernaryExpr *node)
    {
        XObject condition = eval(node->condition.get());
        if (condition.truthy())
            return eval(node->value.get());
        return eval(node->alternative.get());
    }

    // ---- Lambda expression: creates an anonymous function ------------------

    XObject Interpreter::evalLambda(const LambdaExpr *node)
    {
        auto fn = XObject::makeFunction("<lambda>", node->params, &node->body, currentEnv_);
        XFunction &fnRef = const_cast<XFunction &>(fn.asFunction());
        fnRef.owningProgram = currentProgram_;
        if (node->singleExpr)
        {
            fnRef.lambdaSingleExpr = node->singleExpr.get();
        }
        return fn;
    }

    // ---- Spread expression (standalone) ------------------------------------

    XObject Interpreter::evalSpread(const SpreadExpr *node)
    {
        // When spread appears in a standalone context, just evaluate the operand
        // The actual spreading happens in evalList/evalCall
        return eval(node->operand.get());
    }

    // ---- Bytes literal: b"..." -------------------------------------------

    XObject Interpreter::evalBytes(const BytesLiteral *node)
    {
        // The lexer stores the raw byte content (with escape sequences processed)
        return XObject::makeBytes(node->bytes);
    }

    // ---- F-string expression: f"..." -------------------------------------

    XObject Interpreter::evalFString(const FStringExpr *node)
    {
        std::string result;
        for (const auto &part : node->parts)
        {
            if (!part.isExpr)
            {
                result += part.text;
                continue;
            }

            XObject val = eval(part.expr.get());
            if (!part.formatSpec.empty())
            {
                result += applyFormatSpec(val, part.formatSpec, node->line);
                continue;
            }

            // Check for __str__ or __print__ magic method on instances
            if (val.isInstance())
            {
                XObject magicResult;
                std::vector<XObject> noArgs;
                if (callMagicMethod(val, "__str__", noArgs, node->line, magicResult))
                {
                    result += magicResult.toString();
                    continue;
                }
                if (callMagicMethod(val, "__print__", noArgs, node->line, magicResult))
                {
                    result += magicResult.toString();
                    continue;
                }
            }
            result += val.toString();
        }
        return XObject::makeString(result);
    }

    // ---- Yield expression (for generators) --------------------------------

    XObject Interpreter::evalYield(const YieldExpr *node)
    {
        if (!activeGeneratorState_)
            throw TypeError("yield can only be used inside a generator function", node->line);

        XObject value = node->value ? eval(node->value.get()) : XObject::makeNone();

        // Signal the yield to the generator orchestrator
        auto *gs = activeGeneratorState_;
        {
            std::lock_guard<std::mutex> lk(gs->mtx);
            for (auto &lineStr : output_)
                gs->pendingOutput.push_back(std::move(lineStr));
            output_.clear();
            delete gs->yieldedValue;
            gs->yieldedValue = new XObject(std::move(value));
            gs->phase = GeneratorState::YIELDED;
        }
        gs->cv.notify_all();

        // Wait for next() to resume us
        {
            std::unique_lock<std::mutex> lk(gs->mtx);
            gs->cv.wait(lk, [gs]
                        { return gs->cancelled || gs->phase == GeneratorState::RUNNING || gs->phase == GeneratorState::DONE; });
        }

        // If cancelled or DONE was signaled, the generator is being abandoned
        if (gs->cancelled || gs->phase == GeneratorState::DONE)
            throw GiveSignal{XObject::makeNone()}; // unwind the generator

        return XObject::makeNone(); // yield always "returns" none to the generator body
    }

    // ---- Await expression (for async) ------------------------------------

    XObject Interpreter::evalAwait(const AwaitExpr *node)
    {
        XObject obj = eval(node->operand.get());

        // If the operand is a generator, exhaust it and return the last value
        if (obj.isGenerator())
        {
            XObject lastValue = XObject::makeNone();
            while (true)
            {
                auto [done, val] = nextGeneratorValue(obj, node->line);
                if (done)
                    break;
                lastValue = std::move(val);
            }

            auto &gs = obj.asGeneratorMut().state;
            if (gs->worker.joinable())
                gs->worker.join();

            return lastValue;
        }

        // For non-generator values, await is a no-op (returns the value as-is)
        // This allows simple async compatibility
        return obj;
    }

    // ---- Enum definition ---------------------------------------------------

    void Interpreter::execEnumDef(const EnumDef *node)
    {
        XEnum enumDef(node->name);
        int64_t autoValue = 0;

        for (size_t i = 0; i < node->members.size(); i++)
        {
            const std::string &memberName = node->members[i];
            enumDef.memberNames.push_back(memberName);

            if (i < node->memberValues.size() && node->memberValues[i])
            {
                // Custom value
                XObject val = eval(node->memberValues[i].get());
                if (val.isInt())
                    autoValue = val.asInt() + 1;
                enumDef.members[memberName] = std::move(val);
            }
            else
            {
                // Auto-increment integer value
                enumDef.members[memberName] = XObject::makeInt(autoValue);
                autoValue++;
            }
        }

        currentEnv_->set(node->name, XObject::makeEnum(std::move(enumDef)), node->line);
    }

    // ---- Struct definition -------------------------------------------------

    void Interpreter::execStructDef(const StructDef *node)
    {
        auto def = std::make_shared<XStructDef>(node->name);

        // Evaluate field default values
        for (const auto &field : node->fields)
        {
            XStructFieldInfo fi;
            fi.name = field.name;
            fi.defaultValue = field.defaultValue ? eval(field.defaultValue.get())
                                                 : XObject::makeNone();
            def->fields.push_back(std::move(fi));
        }

        // Compile methods: create XFunction objects
        for (const auto &method : node->methods)
        {
            XStructMethodInfo mi;
            mi.name = method->name;
            auto fnObj = XObject::makeFunction(method->name, method->params,
                                               &method->body, currentEnv_);
            // Copy default parameter info
            XFunction &fnRef = const_cast<XFunction &>(fnObj.asFunction());
            fnRef.owningProgram = currentProgram_;
            fnRef.defaults.clear();
            for (const auto &d : method->defaults)
                fnRef.defaults.push_back(d.get());
            fnRef.isVariadic = method->isVariadic;
            fnRef.variadicName = method->variadicName;
            fnRef.isGenerator = containsYield(method->body);
            fnRef.isAsync = method->isAsync;
            fnRef.typeAnnotations = method->paramTypes;
            mi.fnObject = std::move(fnObj);
            def->methods.push_back(std::move(mi));
        }

        currentEnv_->set(node->name, XObject::makeStructDef(def), node->line);
    }

    // ---- Class definition: class Name [inherits P1, P2] : body ; ----------

    // Helper: convert AST AccessLevel to runtime AccessLevel
    static AccessLevel astToRuntimeAccess(xell::AccessLevel astLevel)
    {
        switch (astLevel)
        {
        case xell::AccessLevel::PRIVATE:
            return AccessLevel::PRIVATE;
        case xell::AccessLevel::PROTECTED:
            return AccessLevel::PROTECTED;
        default:
            return AccessLevel::PUBLIC;
        }
    }

    // Access control enforcement.
    // Checks whether the current execution context (scope) has permission to
    // access a member with the given access level on the given owning class.
    //
    // Rules:
    //   PUBLIC    — accessible from anywhere
    //   PROTECTED — accessible from this class or subclasses (self is in scope
    //               and self's class isOrInherits owning class)
    //   PRIVATE   — accessible only from this class (self is in scope and
    //               self's class name matches owning class name)
    void Interpreter::checkAccess(AccessLevel access, const std::string &memberName,
                                  const XStructDef &owningClass, int line)
    {
        if (access == AccessLevel::PUBLIC)
            return; // always OK

        // Determine the class context of the currently executing code.
        // We use executingMethodClass_ (set by method dispatch sites) which tracks
        // which class DEFINED the currently running method. This is more accurate
        // than looking at self's concrete type, because a parent class's public method
        // should be able to access its own private fields even when called on a subclass
        // instance.
        const XStructDef *callerClass = executingMethodClass_;

        if (access == AccessLevel::PRIVATE)
        {
            // Private: only accessible from methods defined in the SAME class
            if (!callerClass || callerClass->name != owningClass.name)
                throw AccessError("'" + memberName + "' is private in '" + owningClass.name + "'", line);
        }
        else if (access == AccessLevel::PROTECTED)
        {
            // Protected: accessible from this class or subclasses
            if (!callerClass || !callerClass->isOrInherits(owningClass.name))
                throw AccessError("'" + memberName + "' is protected in '" + owningClass.name + "'", line);
        }
    }

    void Interpreter::execClassDef(const ClassDef *node)
    {
        auto def = std::make_shared<XStructDef>(node->name);
        def->isClass = !node->isMixin; // mixins are not classes
        def->isAbstract = node->isAbstract;
        def->isMixin = node->isMixin;

        // Resolve parent classes from the current environment
        for (const auto &parentName : node->parents)
        {
            XObject parentObj = currentEnv_->get(parentName, node->line);
            if (!parentObj.isStructDef())
                throw TypeError("'" + parentName + "' is not a class/struct", node->line);
            const XStructDef &parentDef = parentObj.asStructDef();
            if (!parentDef.isClass)
                throw TypeError("'" + parentName + "' is a struct, not a class (cannot inherit from structs)", node->line);
            def->parents.push_back(parentObj.asStructDefShared());
        }

        // Resolve implemented interfaces
        for (const auto &ifaceName : node->interfaces)
        {
            XObject ifaceObj = currentEnv_->get(ifaceName, node->line);
            if (!ifaceObj.isStructDef())
                throw TypeError("'" + ifaceName + "' is not an interface", node->line);
            const XStructDef &ifaceDef = ifaceObj.asStructDef();
            if (!ifaceDef.isInterface)
                throw TypeError("'" + ifaceName + "' is not an interface (use 'inherits' for classes)", node->line);
            def->interfaces.push_back(ifaceObj.asStructDefShared());
        }

        // Resolve mixins
        for (const auto &mixinName : node->mixins)
        {
            XObject mixinObj = currentEnv_->get(mixinName, node->line);
            if (!mixinObj.isStructDef())
                throw TypeError("'" + mixinName + "' is not a mixin", node->line);
            const XStructDef &mixinDef = mixinObj.asStructDef();
            if (!mixinDef.isMixin)
                throw TypeError("'" + mixinName + "' is not a mixin (use 'inherits' for classes)", node->line);
            def->mixins.push_back(mixinObj.asStructDefShared());
        }

        // Evaluate field default values — separate static from instance
        for (const auto &field : node->fields)
        {
            XStructFieldInfo fi;
            fi.name = field.name;
            fi.defaultValue = field.defaultValue ? eval(field.defaultValue.get())
                                                 : XObject::makeNone();
            fi.access = astToRuntimeAccess(field.access);
            if (field.isStatic)
                def->staticFields.push_back(std::move(fi));
            else
                def->fields.push_back(std::move(fi));
        }

        // Compile methods: create XFunction objects — separate static from instance
        for (const auto &method : node->methods)
        {
            // Mixins cannot have __init__
            if (def->isMixin && method->name == "__init__")
                throw TypeError("mixin '" + node->name + "' cannot have __init__ (constructors not allowed in mixins)", node->line);

            XStructMethodInfo mi;
            mi.name = method->name;
            mi.access = astToRuntimeAccess(method->access);
            mi.isAbstract = method->isAbstract;

            if (method->isAbstract)
            {
                // Abstract methods: create a lightweight placeholder function
                auto fnObj = XObject::makeFunction(method->name, method->params,
                                                   nullptr, currentEnv_);
                mi.fnObject = std::move(fnObj);
                def->methods.push_back(std::move(mi));
                continue;
            }

            auto fnObj = XObject::makeFunction(method->name, method->params,
                                               &method->body, currentEnv_);
            // Copy default parameter info
            XFunction &fnRef = const_cast<XFunction &>(fnObj.asFunction());
            fnRef.owningProgram = currentProgram_;
            fnRef.defaults.clear();
            for (const auto &d : method->defaults)
                fnRef.defaults.push_back(d.get());
            fnRef.isVariadic = method->isVariadic;
            fnRef.variadicName = method->variadicName;
            fnRef.isGenerator = containsYield(method->body);
            fnRef.isAsync = method->isAsync;
            fnRef.typeAnnotations = method->paramTypes;
            mi.fnObject = std::move(fnObj);
            if (method->isStatic)
                def->staticMethods.push_back(std::move(mi));
            else
                def->methods.push_back(std::move(mi));
        }

        // Compile properties: create XFunction objects for getters/setters
        for (auto &prop : node->properties)
        {
            XPropertyInfo pi;
            pi.name = prop.name;
            pi.access = astToRuntimeAccess(prop.access);
            if (prop.getter)
            {
                auto getterFn = XObject::makeFunction(
                    "__get_" + prop.name, prop.getter->params,
                    &prop.getter->body, currentEnv_);
                const_cast<XFunction &>(getterFn.asFunction()).owningProgram = currentProgram_;
                pi.getter = std::move(getterFn);
            }
            else
            {
                pi.getter = XObject::makeNone();
            }
            if (prop.setter)
            {
                auto setterFn = XObject::makeFunction(
                    "__set_" + prop.name, prop.setter->params,
                    &prop.setter->body, currentEnv_);
                const_cast<XFunction &>(setterFn.asFunction()).owningProgram = currentProgram_;
                pi.setter = std::move(setterFn);
            }
            else
            {
                pi.setter = XObject::makeNone();
            }
            def->properties.push_back(std::move(pi));
        }

        // Validate interface implementation — check all required methods exist
        for (const auto &iface : def->interfaces)
        {
            for (const auto &reqMethod : iface->methods)
            {
                // Search for the method in the class (including inherited methods)
                const XStructMethodInfo *found = def->findMethod(reqMethod.name);
                if (!found)
                {
                    throw TypeError("class '" + node->name + "' does not implement method '" +
                                        reqMethod.name + "' required by interface '" + iface->name + "'",
                                    node->line);
                }
                // Check parameter count matches
                const XFunction &reqFn = reqMethod.fnObject.asFunction();
                const XFunction &implFn = found->fnObject.asFunction();
                if (implFn.params.size() != reqFn.params.size())
                {
                    throw TypeError("method '" + reqMethod.name + "' in class '" + node->name +
                                        "' has " + std::to_string(implFn.params.size()) +
                                        " parameter(s), but interface '" + iface->name +
                                        "' requires " + std::to_string(reqFn.params.size()),
                                    node->line);
                }
            }
        }

        // Validate abstract method implementation — if not abstract itself,
        // all abstract methods from the entire inheritance chain must be implemented
        if (!def->isAbstract)
        {
            // Collect all abstract methods from the entire ancestor chain
            std::vector<std::pair<std::string, std::string>> abstractMethods; // (method name, originating class)
            std::function<void(const XStructDef &)> collectAbstract = [&](const XStructDef &cls)
            {
                for (const auto &m : cls.methods)
                {
                    if (m.isAbstract)
                        abstractMethods.push_back({m.name, cls.name});
                }
                for (const auto &p : cls.parents)
                    collectAbstract(*p);
            };
            for (const auto &parent : def->parents)
                collectAbstract(*parent);

            // Check each abstract method is implemented by this class or its ancestors
            for (const auto &[methodName, originClass] : abstractMethods)
            {
                const XStructMethodInfo *found = def->findMethod(methodName);
                if (!found || found->isAbstract)
                {
                    throw TypeError("class '" + node->name +
                                        "' does not implement abstract method '" +
                                        methodName + "' from '" + originClass + "'",
                                    node->line);
                }
            }
        }

        currentEnv_->set(node->name, XObject::makeStructDef(def), node->line);
    }

    // ---- Interface definition ------------------------------------------------

    void Interpreter::execInterfaceDef(const InterfaceDef *node)
    {
        auto def = std::make_shared<XStructDef>(node->name);
        def->isInterface = true;

        // Store method signatures as methods with empty bodies
        // (they serve as contract declarations)
        for (const auto &sig : node->methodSigs)
        {
            XStructMethodInfo mi;
            mi.name = sig.name;
            mi.access = AccessLevel::PUBLIC;
            // Store param count in a lightweight way — we create a minimal function placeholder
            std::vector<std::string> params;
            for (int i = 0; i < sig.paramCount; i++)
                params.push_back("_p" + std::to_string(i));
            mi.fnObject = XObject::makeFunction(sig.name, params, nullptr, currentEnv_);
            def->methods.push_back(std::move(mi));
        }

        currentEnv_->set(node->name, XObject::makeStructDef(def), node->line);
    }

    // ---- Apply binary op helper (for augmented assignment) -----------------

    XObject Interpreter::applyBinaryOp(const std::string &op, XObject left, XObject right, int line)
    {
        // Magic method dispatch for operator overloading on instances
        if (left.isInstance())
        {
            static const std::unordered_map<std::string, std::string> opToMagic = {
                {"+", "__add__"},
                {"-", "__sub__"},
                {"*", "__mul__"},
                {"/", "__div__"},
                {"%", "__mod__"},
                {"**", "__pow__"},
                {"&", "__and__"},
                {"|", "__or__"},
                {"^", "__xor__"},
                {"<<", "__lshift__"},
                {">>", "__rshift__"},
            };
            auto it = opToMagic.find(op);
            if (it != opToMagic.end())
            {
                XObject result;
                std::vector<XObject> magicArgs = {std::move(right)};
                if (callMagicMethod(left, it->second, magicArgs, line, result))
                    return result;
                right = std::move(magicArgs[0]);
            }
        }
        return applyBinaryOpCore(op, std::move(left), std::move(right), line);
    }

    XObject Interpreter::applyBinaryOpCore(const std::string &op, XObject left, XObject right, int line)
    {
        if (op == "+")
        {
            if (left.isNumeric() && right.isNumeric())
            {
                if (left.isComplex() || right.isComplex())
                {
                    XComplex a = left.isComplex() ? left.asComplex() : XComplex(left.asNumber(), 0.0);
                    XComplex b = right.isComplex() ? right.asComplex() : XComplex(right.asNumber(), 0.0);
                    return XObject::makeComplex(a + b);
                }
                if (left.isInt() && right.isInt())
                {
                    int64_t res = 0;
                    if (__builtin_add_overflow(left.asInt(), right.asInt(), &res))
                        throw OverflowError("integer addition overflow", line);
                    return XObject::makeInt(res);
                }
                return XObject::makeFloat(left.asNumber() + right.asNumber());
            }
            if (left.isString() || right.isString())
                return XObject::makeString(left.toString() + right.toString());
            if (left.isList() && right.isList())
            {
                XList result;
                {
                    auto lk = left.lock();
                    result = left.asList();
                }
                XList rhs;
                {
                    auto lk = right.lock();
                    rhs = right.asList();
                }
                result.insert(result.end(), rhs.begin(), rhs.end());
                return XObject::makeList(std::move(result));
            }
            throw TypeError("unsupported operand types for +: " +
                                std::string(xtype_name(left.type())) + " and " +
                                std::string(xtype_name(right.type())),
                            line);
        }
        if (op == "-" || op == "*" || op == "/" || op == "%")
        {
            if (!left.isNumeric() || !right.isNumeric())
                throw TypeError("unsupported operand types for " + op + ": " +
                                    std::string(xtype_name(left.type())) + " and " +
                                    std::string(xtype_name(right.type())),
                                line);
            if (left.isComplex() || right.isComplex())
            {
                XComplex a = left.isComplex() ? left.asComplex() : XComplex(left.asNumber(), 0.0);
                XComplex b = right.isComplex() ? right.asComplex() : XComplex(right.asNumber(), 0.0);
                if (op == "-")
                    return XObject::makeComplex(a - b);
                if (op == "*")
                    return XObject::makeComplex(a * b);
                if (op == "%")
                    throw TypeError("modulo (%) not supported for complex numbers", line);
                if (b.real == 0.0 && b.imag == 0.0)
                    throw DivisionByZeroError(line);
                return XObject::makeComplex(a / b);
            }
            if (left.isInt() && right.isInt())
            {
                int64_t l = left.asInt(), r = right.asInt();
                if (op == "-")
                {
                    int64_t res = 0;
                    if (__builtin_sub_overflow(l, r, &res))
                        throw OverflowError("integer subtraction overflow", line);
                    return XObject::makeInt(res);
                }
                if (op == "*")
                {
                    int64_t res = 0;
                    if (__builtin_mul_overflow(l, r, &res))
                        throw OverflowError("integer multiplication overflow", line);
                    return XObject::makeInt(res);
                }
                if (op == "%")
                {
                    if (r == 0)
                        throw DivisionByZeroError(line);
                    if (l == INT64_MIN && r == -1)
                        return XObject::makeInt(0);
                    return XObject::makeInt(l % r);
                }
                if (r == 0)
                    throw DivisionByZeroError(line);
                if (l == INT64_MIN && r == -1)
                    throw OverflowError("integer division overflow", line);
                if (l % r == 0)
                    return XObject::makeInt(l / r);
                return XObject::makeFloat(static_cast<double>(l) / static_cast<double>(r));
            }
            double l = left.asNumber(), r = right.asNumber();
            if (op == "-")
                return XObject::makeFloat(l - r);
            if (op == "*")
                return XObject::makeFloat(l * r);
            if (op == "%")
            {
                if (r == 0.0)
                    throw DivisionByZeroError(line);
                return XObject::makeFloat(std::fmod(l, r));
            }
            if (r == 0.0)
                throw DivisionByZeroError(line);
            return XObject::makeFloat(l / r);
        }

        // Bitwise operators: &, |, ^, <<, >>
        if (op == "&" || op == "|" || op == "^" || op == "<<" || op == ">>")
        {
            if (!left.isInt() || !right.isInt())
                throw TypeError("unsupported operand types for " + op + ": " +
                                    std::string(xtype_name(left.type())) + " and " +
                                    std::string(xtype_name(right.type())) +
                                    " (bitwise operators require integers)",
                                line);
            int64_t l = left.asInt(), r = right.asInt();
            if (op == "&")
                return XObject::makeInt(l & r);
            if (op == "|")
                return XObject::makeInt(l | r);
            if (op == "^")
                return XObject::makeInt(l ^ r);
            if (r < 0 || r >= 64)
                throw ValueError("shift count out of range (must be 0..63)", line);
            if (op == "<<")
                return XObject::makeInt(static_cast<int64_t>(static_cast<uint64_t>(l) << r));
            // op == ">>"
            return XObject::makeInt(l >> r);
        }

        // Exponentiation: **
        if (op == "**")
        {
            if (!left.isNumeric() || !right.isNumeric())
                throw TypeError("unsupported operand types for **: " +
                                    std::string(xtype_name(left.type())) + " and " +
                                    std::string(xtype_name(right.type())),
                                line);
            if (left.isComplex() || right.isComplex())
            {
                XComplex a = left.isComplex() ? left.asComplex() : XComplex(left.asNumber(), 0.0);
                XComplex b = right.isComplex() ? right.asComplex() : XComplex(right.asNumber(), 0.0);
                std::complex<double> ca(a.real, a.imag), cb(b.real, b.imag);
                auto result = std::pow(ca, cb);
                return XObject::makeComplex(XComplex(result.real(), result.imag()));
            }
            if (left.isInt() && right.isInt())
            {
                int64_t base = left.asInt(), exp = right.asInt();
                if (exp < 0)
                    return XObject::makeFloat(std::pow(static_cast<double>(base), static_cast<double>(exp)));
                int64_t result = 1;
                int64_t b = base;
                uint64_t e = static_cast<uint64_t>(exp);
                while (e > 0)
                {
                    if (e & 1)
                    {
                        if (__builtin_mul_overflow(result, b, &result))
                            throw OverflowError("integer exponentiation overflow", line);
                    }
                    e >>= 1;
                    if (e > 0)
                    {
                        if (__builtin_mul_overflow(b, b, &b))
                            throw OverflowError("integer exponentiation overflow", line);
                    }
                }
                return XObject::makeInt(result);
            }
            return XObject::makeFloat(std::pow(left.asNumber(), right.asNumber()));
        }

        throw NotImplementedError("binary operator '" + op + "'", line);
    }

    // ---- Member assignment: obj->field = value -----------------------------

    void Interpreter::execMemberAssignment(const MemberAssignment *node)
    {
        // Evaluate the object — ref-counted, so mutations propagate
        XObject obj = eval(node->object.get());
        XObject rhs = eval(node->value.get());

        // For augmented assignment (+=, -=, etc.), read current value, apply op
        XObject value;
        if (!node->augmentedOp.empty())
        {
            // Read current member value
            XObject current;
            if (obj.isInstance())
            {
                const XInstance &inst = obj.asInstance();
                if (inst.structDef && inst.structDef->isClass)
                {
                    const XPropertyInfo *prop = inst.structDef->findProperty(node->member);
                    if (prop)
                    {
                        checkAccess(prop->access, node->member, *inst.structDef, node->line);
                        if (prop->getter.isNone())
                            throw AttributeError("property '" + node->member + "' is write-only", node->line);
                        const XFunction &getterFn = prop->getter.asFunction();
                        std::vector<XObject> getterArgs = {obj};
                        ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, inst.structDef.get());
                        current = callUserFn(getterFn, getterArgs, node->line);
                    }
                    else
                    {
                        auto it = inst.fields.find(node->member);
                        bool foundField = false;
                        {
                            auto lk = obj.lock();
                            auto it = inst.fields.find(node->member);
                            if (it != inst.fields.end())
                            {
                                current = it->second;
                                foundField = true;
                            }
                        }
                        if (foundField)
                        {
                            auto [fi, ownerClass] = inst.structDef->findFieldWithOwner(node->member);
                            if (fi && ownerClass)
                                checkAccess(fi->access, node->member, *ownerClass, node->line);
                        }
                        else
                        {
                            throw AttributeError("'" + inst.typeName + "' has no field '" + node->member + "'", node->line);
                        }
                    }
                }
                else
                {
                    bool foundField = false;
                    {
                        auto lk = obj.lock();
                        auto it = inst.fields.find(node->member);
                        if (it != inst.fields.end())
                        {
                            current = it->second;
                            foundField = true;
                        }
                    }
                    if (!foundField)
                        throw AttributeError("'" + inst.typeName + "' has no field '" + node->member + "'", node->line);
                }
            }
            else if (obj.isMap())
            {
                auto lk = obj.lock();
                const XObject *found = obj.asMap().get(node->member);
                if (found)
                    current = *found;
                else
                    throw KeyError("key '" + node->member + "' not found in map", node->line);
            }
            else if (obj.isStructDef())
            {
                const XStructDef &def = obj.asStructDef();
                const XStructFieldInfo *sfi = def.findStaticField(node->member);
                if (sfi)
                    current = sfi->defaultValue;
                else
                    throw AttributeError("static field '" + node->member + "' not found", node->line);
            }
            else
            {
                throw TypeError("augmented member assignment not supported on " +
                                    std::string(xtype_name(obj.type())),
                                node->line);
            }
            value = applyBinaryOp(node->augmentedOp, std::move(current), std::move(rhs), node->line);
        }
        else
        {
            value = std::move(rhs);
        }

        if (obj.isInstance())
        {
            XInstance &inst = obj.asInstanceMut();
            // Check if instance is frozen (created with ~ prefix)
            if (inst.frozen)
                throw ImmutabilityError("cannot modify field '" + node->member +
                                            "' on frozen instance of '" + inst.typeName + "'",
                                        node->line);

            // Check for property setter first: set name(self, val) : ... ;
            if (inst.structDef && inst.structDef->isClass)
            {
                const XPropertyInfo *prop = inst.structDef->findProperty(node->member);
                if (prop)
                {
                    checkAccess(prop->access, node->member, *inst.structDef, node->line);
                    if (prop->setter.isNone())
                        throw AttributeError("property '" + node->member + "' is read-only", node->line);
                    // Call the setter with (self, value)
                    const XFunction &setterFn = prop->setter.asFunction();
                    std::vector<XObject> setterArgs;
                    setterArgs.push_back(obj);
                    setterArgs.push_back(std::move(value));
                    ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, inst.structDef.get());
                    callUserFn(setterFn, setterArgs, node->line);
                    return;
                }
            }

            // Only allow setting fields that exist in the struct/class definition
            // For classes, use findField() to search the full inheritance chain
            bool found = false;
            if (inst.structDef->isClass)
            {
                const XStructFieldInfo *fi = inst.structDef->findField(node->member);
                found = (fi != nullptr);
                // Check access level on write
                if (fi)
                {
                    auto [fiOwned, ownerClass] = inst.structDef->findFieldWithOwner(node->member);
                    if (fiOwned && ownerClass)
                        checkAccess(fiOwned->access, node->member, *ownerClass, node->line);
                }
            }
            else
            {
                for (const auto &fi : inst.structDef->fields)
                {
                    if (fi.name == node->member)
                    {
                        found = true;
                        break;
                    }
                }
            }
            if (!found)
                throw AttributeError("'" + inst.typeName + "' has no field '" + node->member + "'", node->line);
            {
                auto lk = obj.lock();
                inst.fields[node->member] = std::move(value);
            }
            return;
        }

        if (obj.isMap())
        {
            // Map member assignment: m->key = value
            XObject key = XObject::makeString(node->member);
            auto lk = obj.lock();
            obj.asMapMut().set(key, std::move(value));
            return;
        }

        // Static field assignment: ClassName->staticField = value
        if (obj.isStructDef())
        {
            XStructDef &def = const_cast<XStructDef &>(obj.asStructDef());
            XStructFieldInfo *sfi = def.findStaticFieldMut(node->member);
            if (sfi)
            {
                sfi->defaultValue = std::move(value);
                return;
            }
            std::string kind = def.isClass ? "class" : "struct";
            throw AttributeError("'" + def.name + "' " + kind + " has no static field '" + node->member + "'", node->line);
        }

        throw TypeError("member assignment not supported on " +
                            std::string(xtype_name(obj.type())),
                        node->line);
    }

    // ---- Index assignment: list[i] = val  or  map[key] = val ---------------

    void Interpreter::execIndexAssignment(const IndexAssignment *node)
    {
        XObject obj = eval(node->object.get());
        XObject idx = eval(node->index.get());
        XObject rhs = eval(node->value.get());

        // For augmented assignment (+=, -=, etc.), read current value, apply op
        XObject value;
        if (!node->augmentedOp.empty())
        {
            XObject current;
            if (obj.isList())
            {
                auto lk = obj.lock();
                const auto &list = obj.asList();
                current = list[resolveIndex64(idx, list.size(), "list", node->line)];
            }
            else if (obj.isMap())
            {
                auto lk = obj.lock();
                const XObject *found = obj.asMap().get(idx);
                if (found)
                    current = *found;
                else
                    throw KeyError("key '" + idx.toString() + "' not found in map", node->line);
            }
            else
            {
                throw TypeError("augmented index assignment not supported on " +
                                    std::string(xtype_name(obj.type())),
                                node->line);
            }
            value = applyBinaryOp(node->augmentedOp, std::move(current), std::move(rhs), node->line);
        }
        else
        {
            value = std::move(rhs);
        }

        // Magic method: __set__(self, key, val) for instances
        if (obj.isInstance())
        {
            XObject result;
            std::vector<XObject> setArgs = {idx, std::move(value)};
            if (callMagicMethod(obj, "__set__", setArgs, node->line, result))
                return;
        }

        if (obj.isList())
        {
            auto lk = obj.lock();
            auto &list = obj.asListMut();
            size_t index = resolveIndex64(idx, list.size(), "list", node->line);
            list[index] = std::move(value);
            return;
        }

        if (obj.isMap())
        {
            auto lk = obj.lock();
            obj.asMapMut().set(idx, std::move(value));
            return;
        }

        throw TypeError("index assignment not supported on " +
                            std::string(xtype_name(obj.type())),
                        node->line);
    }

    // ---- Decorated function definition -------------------------------------

    void Interpreter::execDecoratedFnDef(const DecoratedFnDef *node)
    {
        // First, execute the function definition normally
        execFnDef(node->fnDef.get());

        // Then wrap it with each decorator (bottom-up: last decorator is innermost)
        std::string fnName = node->fnDef->name;
        XObject fn = currentEnv_->get(fnName, node->line);

        for (auto it = node->decorators.rbegin(); it != node->decorators.rend(); ++it)
        {
            const std::string &decoratorName = *it;

            // @debug on a function — enable tracing for this function
            if (decoratorName == "debug")
            {
                if (trace_)
                    trace_->enableForFunction(fnName);
                continue;
            }

            // Look up decorator function
            XObject decoratorFn;
            if (currentEnv_->has(decoratorName))
            {
                decoratorFn = currentEnv_->get(decoratorName, node->line);
            }
            else
            {
                auto bit = builtins_.find(decoratorName);
                if (bit != builtins_.end())
                {
                    // Wrap builtin as a call
                    std::vector<XObject> args = {fn};
                    fn = bit->second(args, node->line);
                    continue;
                }
                throw UndefinedVariableError(decoratorName, node->line);
            }

            if (!decoratorFn.isFunction())
                throw TypeError("decorator '" + decoratorName + "' is not a function", node->line);

            // Call the decorator with the function as argument
            std::vector<XObject> args = {fn};
            fn = callUserFn(decoratorFn.asFunction(), args, node->line);
        }

        // Replace the function in the environment with the decorated version
        currentEnv_->set(fnName, std::move(fn), node->line);
    }

    // ---- Decorated class definition -----------------------------------------

    void Interpreter::execDecoratedClassDef(const DecoratedClassDef *node)
    {
        // First, execute the class definition normally
        execClassDef(node->classDef.get());

        // Then apply decorators (bottom-up: last decorator is innermost)
        std::string className = node->classDef->name;

        for (auto it = node->decorators.rbegin(); it != node->decorators.rend(); ++it)
        {
            const std::string &decoratorName = *it;

            // Built-in class decorators: set flags on the XStructDef
            if (decoratorName == "dataclass")
            {
                XObject classObj = currentEnv_->get(className, node->line);
                if (!classObj.isStructDef())
                    throw TypeError("@dataclass can only be applied to classes", node->line);
                auto defPtr = classObj.asStructDefShared();
                defPtr->isDataclass = true;
                // @dataclass: the class already supports field-based construction.
                // No __init__ needed — the default struct-style construction handles it.
                continue;
            }
            if (decoratorName == "immutable")
            {
                XObject classObj = currentEnv_->get(className, node->line);
                if (!classObj.isStructDef())
                    throw TypeError("@immutable can only be applied to classes", node->line);
                auto defPtr = classObj.asStructDefShared();
                defPtr->isImmutable = true;
                continue;
            }
            if (decoratorName == "singleton")
            {
                XObject classObj = currentEnv_->get(className, node->line);
                if (!classObj.isStructDef())
                    throw TypeError("@singleton can only be applied to classes", node->line);
                auto defPtr = classObj.asStructDefShared();
                defPtr->isSingleton = true;
                continue;
            }

            // User-defined class decorators: call decorator(classObj) and replace
            XObject classObj = currentEnv_->get(className, node->line);
            XObject decoratorFn;
            if (currentEnv_->has(decoratorName))
            {
                decoratorFn = currentEnv_->get(decoratorName, node->line);
            }
            else
            {
                auto bit = builtins_.find(decoratorName);
                if (bit != builtins_.end())
                {
                    std::vector<XObject> args = {classObj};
                    classObj = bit->second(args, node->line);
                    currentEnv_->set(className, std::move(classObj), node->line);
                    continue;
                }
                throw UndefinedVariableError(decoratorName, node->line);
            }

            if (!decoratorFn.isFunction())
                throw TypeError("decorator '" + decoratorName + "' is not a function", node->line);

            std::vector<XObject> args = {classObj};
            classObj = callUserFn(decoratorFn.asFunction(), args, node->line);
            currentEnv_->set(className, std::move(classObj), node->line);
        }
    }

    // ---- Generator creation ------------------------------------------------

    XObject Interpreter::createGenerator(const XFunction &fn, std::vector<XObject> &args, int line)
    {
        XGenerator gen;
        gen.fnName = fn.name;

        // Create environment for the generator body
        auto closureEnv = fn.closureEnv ? fn.closureEnv : currentEnv_;

        // Capture a shared owned env for the generator's closure
        auto genEnv = std::make_shared<Environment>(closureEnv);

        // Bind parameters
        for (size_t i = 0; i < fn.params.size(); i++)
        {
            if (i < args.size())
                genEnv->define(fn.params[i], std::move(args[i]));
            else if (i < fn.defaults.size() && fn.defaults[i] != nullptr)
                genEnv->define(fn.params[i], eval(fn.defaults[i]));
            else
                genEnv->define(fn.params[i], XObject::makeNone());
        }

        // Bind variadic
        if (fn.isVariadic && !fn.variadicName.empty())
        {
            XList varArgs;
            for (size_t i = fn.params.size(); i < args.size(); i++)
                varArgs.push_back(std::move(args[i]));
            genEnv->define(fn.variadicName, XObject::makeList(std::move(varArgs)));
        }

        // Capture references we need in the worker thread
        // IMPORTANT: capture raw pointer, NOT shared_ptr, to avoid circular dependency.
        // The thread holding a shared_ptr would prevent ~GeneratorState from running,
        // but ~GeneratorState::join() is what terminates the thread — deadlock.
        // Raw pointer is safe because ~GeneratorState() joins the thread before cleanup.
        GeneratorState *stateRaw = gen.state.get();
        gen.state->env = genEnv;
        const auto *body = fn.body;
        auto owningProg = fn.owningProgram;

        // Collect active Tier 2 modules so the generator interpreter has the same builtins
        std::vector<std::string> activeTier2Modules;
        for (const auto &modName : moduleRegistry_.tier2ModuleNames())
        {
            const auto &funcs = moduleRegistry_.moduleFunctions(modName);
            for (const auto &funcName : funcs)
            {
                if (builtins_.count(funcName))
                {
                    activeTier2Modules.push_back(modName);
                    break;
                }
            }
        }

        gen.state->worker = std::thread([stateRaw, body, owningProg, activeTier2Modules]()
                                        {
            // Wait for first next() call
            {
                std::unique_lock<std::mutex> lk(stateRaw->mtx);
                stateRaw->cv.wait(lk, [stateRaw] {
                    return stateRaw->cancelled || stateRaw->phase == GeneratorState::RUNNING || stateRaw->phase == GeneratorState::DONE;
                });
            }
            if (stateRaw->cancelled || stateRaw->phase == GeneratorState::DONE) return;

            // Create a mini-interpreter for the generator body
            Interpreter genInterp;
            for (const auto &modName : activeTier2Modules)
                genInterp.loadModule(modName);
            genInterp.output_ = {};  // generator captures output separately
            genInterp.activeGeneratorState_ = stateRaw;

            // We execute in the generator's env (owned by GeneratorState)
            ScopedRestore<std::shared_ptr<Environment>> envGuard(genInterp.currentEnv_, stateRaw->env);

            try {
                if (body) {
                    for (const auto &stmt : *body) {
                        genInterp.exec(stmt.get());
                    }
                }
            } catch (const GiveSignal &) {
                // give terminates generator without yielding a value
            } catch (const BreakSignal &bs) {
                std::lock_guard<std::mutex> lk(stateRaw->mtx);
                stateRaw->error = std::make_exception_ptr(RuntimeError("break outside of loop", bs.line));
            } catch (const ContinueSignal &cs) {
                std::lock_guard<std::mutex> lk(stateRaw->mtx);
                stateRaw->error = std::make_exception_ptr(RuntimeError("continue outside of loop", cs.line));
            } catch (...) {
                std::lock_guard<std::mutex> lk(stateRaw->mtx);
                stateRaw->error = std::current_exception();
            }

            // Flush any remaining output and signal completion
            {
                std::lock_guard<std::mutex> lk(stateRaw->mtx);
                for (auto &lineStr : genInterp.output_)
                    stateRaw->pendingOutput.push_back(std::move(lineStr));
                genInterp.output_.clear();
                stateRaw->phase = GeneratorState::DONE;
            }
            stateRaw->cv.notify_all(); });

        gen.state->started = true;
        return XObject::makeGenerator(std::move(gen));
    }

    // ---- Try / Catch / Finally ---------------------------------------------

    void Interpreter::execTryCatch(const TryCatchStmt *node)
    {
        try
        {
            auto tryEnv = std::make_shared<Environment>(currentEnv_);
            execBlock(node->tryBody, tryEnv);
        }
        catch (const XellError &e)
        {
            // Error handled — reset traceback capture so future errors get fresh tracebacks
            tracebackCaptured_ = false;

            std::string category = e.category();

            // Find the first catch clause whose type filter matches (or catch-all)
            const CatchClause *matched = nullptr;
            for (const auto &clause : node->catchClauses)
            {
                if (clause.errorTypes.empty())
                {
                    // catch-all — always matches
                    matched = &clause;
                    break;
                }
                // Check if error category matches any of the listed types
                // Also match parent "Error" type (every error is-an Error)
                for (const auto &typeName : clause.errorTypes)
                {
                    if (typeName == category || typeName == "Error")
                    {
                        matched = &clause;
                        break;
                    }
                }
                if (matched)
                    break;
            }

            if (!matched)
            {
                // No catch clause matched — run finally and re-throw
                if (!node->finallyBody.empty())
                {
                    auto finallyEnv = std::make_shared<Environment>(currentEnv_);
                    execBlock(node->finallyBody, finallyEnv);
                }
                throw;
            }

            // Trace: error caught
            if (trace_ && trace_->enabled)
                trace_->emit(TraceEvent::ERROR_CAUGHT, e.line(), matched->varName,
                             e.category(), e.detail(), "catch", "try", node->line);

            auto catchEnv = std::make_shared<Environment>(currentEnv_);

            // Build traceback as a list of maps [{name: "funcname", line: N}, ...]
            XList tracebackList;
            for (const auto &frame : lastTraceback_)
            {
                XMap frameMap;
                frameMap.set("name", XObject::makeString(frame.functionName));
                frameMap.set("line", XObject::makeInt(frame.callLine));
                tracebackList.push_back(XObject::makeMap(std::move(frameMap)));
            }
            lastTraceback_.clear();

            // Create error as a proper class instance (Gap 1.8)
            auto it = errorClasses_.find(category);
            if (it == errorClasses_.end())
                it = errorClasses_.find("Error"); // fallback to base Error

            XInstance errInst(category, it->second);
            errInst.fields["message"] = XObject::makeString(e.detail());
            errInst.fields["type"] = XObject::makeString(category);
            errInst.fields["line"] = XObject::makeInt(e.line());
            errInst.fields["traceback"] = XObject::makeList(std::move(tracebackList));

            if (const auto *spe = dynamic_cast<const ShellProcessError *>(&e))
            {
                errInst.fields["stdout"] = XObject::makeString(spe->stdoutStr);
                errInst.fields["stderr"] = XObject::makeString(spe->stderrStr);
                errInst.fields["code"] = XObject::makeInt(spe->exitCode);
                errInst.fields["exit_code"] = XObject::makeInt(spe->exitCode);
                errInst.fields["signal"] = XObject::makeInt(spe->signalNum);
            }

            catchEnv->define(matched->varName, XObject::makeInstance(std::move(errInst)));

            try
            {
                execBlock(matched->body, catchEnv);
            }
            catch (...)
            {
                // If finally exists, run it before re-throwing
                if (!node->finallyBody.empty())
                {
                    auto finallyEnv = std::make_shared<Environment>(currentEnv_);
                    execBlock(node->finallyBody, finallyEnv);
                }
                throw;
            }
        }
        catch (...)
        {
            // Non-XellError exceptions — still run finally
            if (!node->finallyBody.empty())
            {
                auto finallyEnv = std::make_shared<Environment>(currentEnv_);
                execBlock(node->finallyBody, finallyEnv);
            }
            throw;
        }

        // Always run finally
        if (!node->finallyBody.empty())
        {
            auto finallyEnv = std::make_shared<Environment>(currentEnv_);
            execBlock(node->finallyBody, finallyEnv);
        }
    }

    // ---- throw — user-thrown errors ------------------------------------------

    void Interpreter::execThrow(const ThrowStmt *node)
    {
        int ln = node->line;

        // Bare throw (re-throw): not supported outside catch blocks.
        // A future enhancement could track the active exception, but for now
        // bare throw is a RuntimeError.
        if (!node->value)
        {
            throw RuntimeError("bare 'throw' with no value", ln);
        }

        XObject val = eval(node->value.get());

        // String → throw as RuntimeError with that message
        if (val.isString())
        {
            throw RuntimeError(val.asString(), ln);
        }

        // Instance (error object) → extract type and message, re-throw as C++ exception
        if (val.isInstance())
        {
            std::string msg = "user error";
            std::string type;
            {
                auto lk = val.lock();
                const auto &inst = val.asInstance();
                type = inst.typeName;
                auto msgIt = inst.fields.find("message");
                if (msgIt != inst.fields.end() && msgIt->second.isString())
                    msg = msgIt->second.asString();
                auto typeIt = inst.fields.find("type");
                if (typeIt != inst.fields.end() && typeIt->second.isString())
                    type = typeIt->second.asString();
            }

            // Dispatch to matching C++ error class
            if (type == "TypeError")
                throw TypeError(msg, ln);
            if (type == "IndexError")
                throw IndexError(msg, ln);
            if (type == "KeyError")
                throw KeyError(msg, ln);
            if (type == "ValueError")
                throw ValueError(msg, ln);
            if (type == "DivisionByZero")
                throw DivisionByZeroError(ln);
            if (type == "IOError")
                throw IOError(msg, ln);
            if (type == "FileNotFound")
                throw FileNotFoundError(msg, ln);
            if (type == "ConversionError")
                throw ConversionError(msg, ln);
            if (type == "AttributeError")
                throw AttributeError(msg, ln);
            if (type == "ImmutabilityError")
                throw ImmutabilityError(msg, ln);
            if (type == "OverflowError")
                throw OverflowError(msg, ln);
            if (type == "IterationError")
                throw IterationError(msg, ln);
            if (type == "HashError")
                throw HashError(msg, ln);
            throw RuntimeError(msg, ln);
        }

        // Map → structured error with "message" and optional "type" keys (backward compat)
        if (val.isMap())
        {
            std::string msg = "user error";
            std::string type = "RuntimeError";
            {
                auto lk = val.lock();
                const auto &m = val.asMap();
                if (auto *mp = m.get("message"))
                    msg = mp->isString() ? mp->asString() : mp->toString();
                if (auto *tp = m.get("type"))
                    type = tp->isString() ? tp->asString() : tp->toString();
            }

            // Dispatch to the matching C++ error class when the type matches
            // a known category, so catch blocks see the correct type.
            if (type == "TypeError")
                throw TypeError(msg, ln);
            if (type == "IndexError")
                throw IndexError(msg, ln);
            if (type == "KeyError")
                throw KeyError(msg, ln);
            if (type == "DivisionByZero")
                throw DivisionByZeroError(ln);
            if (type == "ArityError")
                throw RuntimeError(msg, ln); // ArityError needs extra params
            if (type == "IOError")
                throw IOError(msg, ln);
            if (type == "FileNotFound")
                throw FileNotFoundError(msg, ln);
            if (type == "ConversionError")
                throw ConversionError(msg, ln);
            if (type == "AttributeError")
                throw AttributeError(msg, ln);
            if (type == "ImmutabilityError")
                throw ImmutabilityError(msg, ln);
            if (type == "OverflowError")
                throw OverflowError(msg, ln);
            if (type == "IterationError")
                throw IterationError(msg, ln);
            if (type == "HashError")
                throw HashError(msg, ln);

            // Default: throw as RuntimeError with the user-specified type as category
            throw RuntimeError(msg, ln);
        }

        throw TypeError(std::string("throw expects a string or map, got ") + xtype_name(val.type()), ln);
    }

    // ---- let ... be (RAII / Context Manager) ---------------------------------

    void Interpreter::execLet(const LetStmt *node)
    {
        int ln = node->line;
        auto letEnv = std::make_shared<Environment>(currentEnv_);

        // Track entered resources for reverse-order cleanup
        struct EnteredResource
        {
            XObject resource; // the original object (call __exit__ on this)
            int line;
        };
        std::vector<EnteredResource> entered;

        // Helper: call __exit__ on all entered resources in reverse order.
        // Returns true if all __exit__ calls succeeded; if one throws, captures it.
        auto callExitsReverse = [&](std::exception_ptr &exitExc)
        {
            for (int i = (int)entered.size() - 1; i >= 0; --i)
            {
                try
                {
                    std::vector<XObject> noArgs;
                    XObject ignored;
                    if (!callMagicMethod(entered[i].resource, "__exit__",
                                         noArgs, entered[i].line, ignored))
                    {
                        throw TypeError("__exit__ not found on resource", entered[i].line);
                    }
                }
                catch (...)
                {
                    if (!exitExc)
                        exitExc = std::current_exception();
                    // Continue calling remaining __exit__ methods even if one fails
                }
            }
        };

        // Phase 1: Evaluate each binding, call __enter__, bind result
        // Use letEnv so earlier bindings are visible to later binding expressions
        auto savedEnv = currentEnv_;
        currentEnv_ = letEnv;
        for (size_t i = 0; i < node->bindings.size(); ++i)
        {
            const auto &binding = node->bindings[i];
            try
            {
                // Evaluate the resource expression
                XObject resource = eval(binding.expr.get());

                // Validate the resource has __enter__ and __exit__
                if (!resource.isInstance())
                    throw TypeError("let ... be requires an instance with __enter__ and __exit__", binding.line);

                // Call __enter__
                std::vector<XObject> noArgs;
                XObject enterResult;
                if (!callMagicMethod(resource, "__enter__", noArgs, binding.line, enterResult))
                    throw TypeError("let ... be requires __enter__ on '" +
                                        (resource.asInstance().structDef
                                             ? resource.asInstance().structDef->name
                                             : std::string("unknown")) +
                                        "'",
                                    binding.line);

                // Check __exit__ exists too (fail early)
                const XInstance &inst = resource.asInstance();
                if (inst.structDef)
                {
                    auto [mi, _] = inst.structDef->findMethodWithOwner("__exit__");
                    if (!mi)
                        throw TypeError("let ... be requires __exit__ on '" +
                                            inst.structDef->name + "'",
                                        binding.line);
                }

                // Track the resource for cleanup
                entered.push_back({resource, binding.line});

                // Bind the __enter__ result to the name (unless "_" discard)
                if (binding.name != "_")
                    letEnv->define(binding.name, std::move(enterResult));
            }
            catch (...)
            {
                // __enter__ of binding i failed — clean up already-entered (0..i-1)
                std::exception_ptr exitExc;
                callExitsReverse(exitExc);
                currentEnv_ = savedEnv;
                // Re-throw the original __enter__ failure (exitExc lost if both fail)
                throw;
            }
        }

        // Phase 2: Execute the body block, then always run __exit__ in reverse
        // currentEnv_ is already pointing to letEnv from Phase 1
        std::exception_ptr bodyExc;
        try
        {
            for (const auto &stmt : node->body)
                exec(stmt.get());
        }
        catch (...)
        {
            bodyExc = std::current_exception();
        }

        // Restore parent environment
        currentEnv_ = savedEnv;

        // Phase 3: Call __exit__ on all resources in reverse order
        std::exception_ptr exitExc;
        callExitsReverse(exitExc);

        // Phase 4: Propagate exceptions
        // If the body threw, re-throw it (even if __exit__ also threw — body error takes priority,
        // unless we want __exit__ to replace it like Python. Per the plan: __exit__ error replaces.)
        if (bodyExc)
        {
            if (exitExc)
                std::rethrow_exception(exitExc); // __exit__ error replaces body error (per plan)
            std::rethrow_exception(bodyExc);
        }
        if (exitExc)
            std::rethrow_exception(exitExc);
    }

    // ---- InCase (switch/match) ---------------------------------------------

    void Interpreter::execInCase(const InCaseStmt *node)
    {
        XObject subject = eval(node->subject.get());

        for (const auto &clause : node->clauses)
        {
            bool matched = false;
            auto clauseEnv = std::make_shared<Environment>(currentEnv_);

            if (clause.kind == ClauseKind::BELONG_TYPE)
            {
                // belong TypeName: check if subject is of that type/class
                matched = matchesType(subject, clause.typeName);
            }
            else if (clause.kind == ClauseKind::BIND_CAPTURE)
            {
                // bind varname: always structurally matches; guard applied below
                matched = true;
                clauseEnv->define(clause.bindName, subject);
            }
            else
            {
                // IS_VALUE: value equality check
                for (const auto &val : clause.values)
                {
                    XObject matchVal = eval(val.get());
                    if (subject.equals(matchVal))
                    {
                        matched = true;
                        break;
                    }
                }
            }

            if (matched)
            {
                // Evaluate optional guard
                if (clause.guard)
                {
                    ScopedRestore<std::shared_ptr<Environment>> guardEnv(currentEnv_, clauseEnv);
                    XObject guardResult = eval(clause.guard.get());
                    if (!guardResult.truthy())
                        continue; // guard failed, try next clause
                }

                execBlock(clause.body, clauseEnv);
                return; // first match wins
            }
        }

        // No match — run else body
        if (!node->elseBody.empty())
        {
            auto elseEnv = std::make_shared<Environment>(currentEnv_);
            execBlock(node->elseBody, elseEnv);
        }
    }

    // ---- Destructuring assignment: a, b = [1, 2] ---------------------------

    void Interpreter::execDestructuring(const DestructuringAssignment *node)
    {
        XObject value = eval(node->value.get());

        auto traceBind = [&](const std::string &name, const XObject &bound)
        {
            if (name == "_")
                return;
            if (trace_ && trace_->enabled)
            {
                bool exists = currentEnv_->has(name);
                trace_->emitVar(exists ? TraceEvent::VAR_CHANGED : TraceEvent::VAR_BORN,
                                node->line, name,
                                std::string(xtype_name(bound.type())), bound.toString(),
                                "destructuring", node->line);
            }
            currentEnv_->set(name, bound, node->line);
        };

        std::function<XObject(const XObject &, const std::string &)> getObjectField =
            [&](const XObject &obj, const std::string &key) -> XObject
        {
            if (obj.isMap())
            {
                const XObject *val = obj.asMap().get(key);
                return val ? *val : XObject::makeNone();
            }

            if (!obj.isInstance())
                throw TypeError("map/object destructuring requires a map or instance on the right side, got " +
                                    std::string(xtype_name(obj.type())),
                                node->line);

            const XInstance &inst = obj.asInstance();
            if (inst.structDef && inst.structDef->isClass)
            {
                const XPropertyInfo *prop = inst.structDef->findProperty(key);
                if (prop)
                {
                    checkAccess(prop->access, key, *inst.structDef, node->line);
                    if (prop->getter.isNone())
                        throw AttributeError("property '" + key + "' is write-only", node->line);
                    const XFunction &getterFn = prop->getter.asFunction();
                    std::vector<XObject> getterArgs;
                    getterArgs.push_back(obj);
                    ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, inst.structDef.get());
                    return callUserFn(getterFn, getterArgs, node->line);
                }
            }

            auto it = inst.fields.find(key);
            if (it != inst.fields.end())
            {
                if (inst.structDef && inst.structDef->isClass)
                {
                    auto [fi, ownerClass] = inst.structDef->findFieldWithOwner(key);
                    if (fi && ownerClass)
                        checkAccess(fi->access, key, *ownerClass, node->line);
                }
                return it->second;
            }
            return XObject::makeNone();
        };

        std::function<void(const DestructuringPattern *, const XObject &)> bindPattern =
            [&](const DestructuringPattern *pattern, const XObject &src)
        {
            if (!pattern)
                return;

            switch (pattern->kind)
            {
            case DestructuringPattern::Kind::NAME:
            case DestructuringPattern::Kind::REST:
                traceBind(pattern->name, src);
                return;

            case DestructuringPattern::Kind::LIST:
            {
                std::vector<XObject> items;
                if (src.isList())
                {
                    auto lk = src.lock();
                    items = src.asList();
                }
                else if (src.isTuple())
                {
                    const auto &tup = src.asTuple();
                    items = std::vector<XObject>(tup.begin(), tup.end());
                }
                else
                {
                    throw TypeError("list destructuring requires a list or tuple on the right side, got " +
                                        std::string(xtype_name(src.type())),
                                    node->line);
                }

                size_t sourceIndex = 0;
                for (size_t i = 0; i < pattern->elements.size(); i++)
                {
                    const auto *elem = pattern->elements[i].get();
                    if (elem->kind == DestructuringPattern::Kind::REST)
                    {
                        std::vector<XObject> rest;
                        for (size_t j = sourceIndex; j < items.size(); j++)
                            rest.push_back(items[j]);
                        traceBind(elem->name, XObject::makeList(std::move(rest)));
                        return;
                    }

                    XObject nextVal = sourceIndex < items.size() ? items[sourceIndex] : XObject::makeNone();
                    bindPattern(elem, nextVal);
                    sourceIndex++;
                }
                return;
            }

            case DestructuringPattern::Kind::MAP:
                for (const auto &entry : pattern->entries)
                    bindPattern(entry.pattern.get(), getObjectField(src, entry.key));
                return;
            }
        };

        bindPattern(node->pattern.get(), value);
    }

    // ========================================================================
    // Static members for __hash__ callback
    // ========================================================================

    thread_local Interpreter *Interpreter::currentInterpreter_ = nullptr;

    bool Interpreter::instanceHashCallback(const XObject &instance, int64_t &result)
    {
        if (!currentInterpreter_)
            return false;
        XObject hashResult;
        std::vector<XObject> args;
        if (currentInterpreter_->callMagicMethod(instance, "__hash__", args, 0, hashResult))
        {
            if (hashResult.isInt())
            {
                result = hashResult.asInt();
                return true;
            }
            if (hashResult.isFloat())
            {
                result = static_cast<int64_t>(hashResult.asNumber());
                return true;
            }
            throw HashError("__hash__ must return an integer", 0);
        }
        return false;
    }

    // ========================================================================
    // Magic method helper: call __dunder__ on an instance if it exists
    // ========================================================================

    bool Interpreter::callMagicMethod(const XObject &instance, const std::string &methodName,
                                      std::vector<XObject> &args, int line, XObject &result)
    {
        if (!instance.isInstance())
            return false;
        const XInstance &inst = instance.asInstance();
        if (!inst.structDef)
            return false;
        auto [mi, ownerClass] = inst.structDef->findMethodWithOwner(methodName);
        if (!mi || !mi->fnObject.isFunction())
            return false;

        // Build args: [self, ...args]
        std::vector<XObject> callArgs;
        callArgs.push_back(instance);
        for (auto &a : args)
            callArgs.push_back(std::move(a));

        std::shared_ptr<XStructDef> parentDef = nullptr;
        if (ownerClass && ownerClass->isClass && !ownerClass->parents.empty())
            parentDef = ownerClass->parents[0];
        ScopedRestore<const XStructDef *> methodClassGuard(executingMethodClass_, ownerClass);
        result = callUserFn(mi->fnObject.asFunction(), callArgs, line, parentDef);
        return true;
    }

    // ========================================================================
    // String interpolation:  "hello {expr} world"
    // ========================================================================

    std::string Interpreter::interpolate(const std::string &raw, int line)
    {
        std::string result;
        size_t i = 0;
        while (i < raw.size())
        {
            if (i + 1 < raw.size() && raw[i] == '{' && raw[i + 1] == '{')
            {
                result += '{';
                i += 2;
                continue;
            }
            if (i + 1 < raw.size() && raw[i] == '}' && raw[i + 1] == '}')
            {
                result += '}';
                i += 2;
                continue;
            }
            if (raw[i] == '{')
            {
                // Find matching closing brace (handle nesting and quoted strings)
                size_t depth = 1;
                size_t j = i + 1;
                bool inStr = false;
                char q = '\0';
                bool esc = false;
                while (j < raw.size() && depth > 0)
                {
                    char c = raw[j];
                    if (inStr)
                    {
                        if (esc)
                            esc = false;
                        else if (c == '\\')
                            esc = true;
                        else if (c == q)
                        {
                            inStr = false;
                            q = '\0';
                        }
                        j++;
                        continue;
                    }
                    if (c == '\'' || c == '"')
                    {
                        inStr = true;
                        q = c;
                        j++;
                        continue;
                    }
                    if (c == '{')
                        depth++;
                    else if (c == '}')
                        depth--;
                    j++;
                }
                if (depth != 0)
                {
                    // Unmatched brace — treat as literal
                    result += raw.substr(i);
                    break;
                }
                // Extract expression text between { }
                std::string exprText = raw.substr(i + 1, j - i - 2);

                auto splitFormatSpec = [](const std::string &text)
                {
                    std::pair<std::string, std::string> parts{text, ""};
                    int parenDepth = 0;
                    int bracketDepth = 0;
                    int braceDepth = 0;
                    bool inString = false;
                    char quote = '\0';
                    bool escaped = false;

                    for (size_t idx = 0; idx < text.size(); idx++)
                    {
                        char c = text[idx];
                        if (inString)
                        {
                            if (escaped)
                            {
                                escaped = false;
                                continue;
                            }
                            if (c == '\\')
                            {
                                escaped = true;
                                continue;
                            }
                            if (c == quote)
                            {
                                inString = false;
                                quote = '\0';
                            }
                            continue;
                        }

                        if (c == '\'' || c == '"')
                        {
                            inString = true;
                            quote = c;
                            continue;
                        }
                        if (c == '(')
                            parenDepth++;
                        else if (c == ')')
                            parenDepth--;
                        else if (c == '[')
                            bracketDepth++;
                        else if (c == ']')
                            bracketDepth--;
                        else if (c == '{')
                            braceDepth++;
                        else if (c == '}')
                            braceDepth--;
                        else if (c == ':' && parenDepth == 0 && bracketDepth == 0 && braceDepth == 0)
                        {
                            parts.first = text.substr(0, idx);
                            parts.second = text.substr(idx + 1);
                            break;
                        }
                    }

                    return parts;
                };

                auto [exprOnly, formatSpec] = splitFormatSpec(exprText);

                // Parse → evaluate via FrontendCompiler using active module grammar
                CompileOptions interpOpts;
                interpOpts.filePath = sourceFile_;
                interpOpts.startLine = line;
                interpOpts.useCache = false;
                if (currentProgram_ && currentProgram_->fileId != 0)
                {
                    auto finfo = sourceMap_.get(currentProgram_->fileId);
                    if (!finfo.grammarId.empty() && finfo.grammarId != "default")
                    {
                        interpOpts.grammarPath = finfo.grammarId;
                    }
                }
                auto prog = FrontendCompiler::parse(exprOnly, interpOpts);

                if (prog && !prog->statements.empty())
                {
                    if (auto *es = dynamic_cast<ExprStmt *>(prog->statements[0].get()))
                    {
                        XObject val = eval(es->expr.get());
                        if (!formatSpec.empty())
                        {
                            result += applyFormatSpec(val, formatSpec, line);
                            i = j;
                            continue;
                        }

                        // Check for __str__ or __print__ magic method on instances
                        if (val.isInstance())
                        {
                            XObject magicResult;
                            std::vector<XObject> noArgs;
                            if (callMagicMethod(val, "__str__", noArgs, line, magicResult))
                            {
                                result += magicResult.toString();
                                i = j;
                                continue;
                            }
                            if (callMagicMethod(val, "__print__", noArgs, line, magicResult))
                            {
                                result += magicResult.toString();
                                i = j;
                                continue;
                            }
                        }
                        result += val.toString();
                    }
                }
                i = j;
            }
            else
            {
                result += raw[i];
                i++;
            }
        }
        return result;
    }

    // ========================================================================
    // Debug serialization helpers (Phase 9 — step-through)
    // ========================================================================

    std::string Interpreter::serializeVisibleVars() const
    {
        std::ostringstream ss;
        ss << "{";
        bool first = true;

        // Walk the scope chain from current to global
        const Environment *env = currentEnv_.get();
        while (env)
        {
            auto names = env->allLocalNames();
            for (const auto &name : names)
            {
                // Skip internal names
                if (name.empty() || name[0] == '_')
                    continue;
                try
                {
                    XObject val = env->get(name, 0);
                    if (!first)
                        ss << ",";
                    first = false;
                    ss << "\"" << name << "\":{\"type\":\"" << xtype_name(val.type())
                       << "\",\"value\":\"";
                    // Escape the value string
                    std::string valStr = val.toString();
                    if (valStr.size() > 200)
                        valStr = valStr.substr(0, 200) + "...";
                    for (char c : valStr)
                    {
                        if (c == '"')
                            ss << "\\\"";
                        else if (c == '\\')
                            ss << "\\\\";
                        else if (c == '\n')
                            ss << "\\n";
                        else if (c == '\r')
                            ss << "\\r";
                        else if (c == '\t')
                            ss << "\\t";
                        else
                            ss << c;
                    }
                    ss << "\"}";
                }
                catch (...)
                {
                }
            }
            env = env->parent();
        }

        ss << "}";
        return ss.str();
    }

    std::string Interpreter::serializeCallStack() const
    {
        std::ostringstream ss;
        ss << "[";
        if (trace_)
        {
            auto &stack = trace_->callStack();
            for (size_t i = 0; i < stack.size(); i++)
            {
                if (i > 0)
                    ss << ",";
                ss << "\"" << stack[i] << "\"";
            }
        }
        ss << "]";
        return ss.str();
    }

    std::string Interpreter::formatTraceback(int errorLine) const
    {
        if (lastTraceback_.empty())
            return "";

        std::ostringstream ss;
        ss << "Traceback (most recent call last):\n";
        // Print from bottom (outermost) to top (innermost)
        for (size_t i = 0; i < lastTraceback_.size(); i++)
        {
            const auto &frame = lastTraceback_[i];
            ss << "  ";
            const std::string &fPath = !frame.filePath.empty() ? frame.filePath : sourceFile_;
            if (!fPath.empty() && fPath != "<unknown>")
                ss << "File \"" << fPath << "\", ";
            ss << "line " << frame.callLine;
            if (frame.callSpan.col > 0)
                ss << ":" << frame.callSpan.col;
            ss << ", in " << frame.functionName << "\n";
        }
        return ss.str();
    }

} // namespace xell
