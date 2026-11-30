#pragma once

// =============================================================================
// Environment — Xell's variable scope
// =============================================================================
//
// Each scope (global, function, if/for/while block) is an Environment.
// An Environment holds a string→XObject map and a non-owning pointer to its
// parent scope.
//
// Lookup:
//   get()    — walks up the scope chain, throws UndefinedVariableError on miss
//
// Assignment:
//   set()    — if the variable exists anywhere in the chain, updates it there;
//              otherwise creates it in the current scope.
//              This means globals stay global and locals stay local.
//
// Local declaration:
//   define() — always creates/overwrites in the current scope (used for function
//              parameters, for-loop variables, and built-in seeding).
//
// =============================================================================

#include "xobject.hpp"
#include "../lib/errors/error.hpp"
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <mutex>

namespace xell
{

    class Environment
    {
    public:
        /// Construct the global scope (no parent)
        Environment() : parent_(nullptr) {}

        /// Construct a child scope
        explicit Environment(std::shared_ptr<Environment> parent) : parent_(std::move(parent)) {}

        /// Look up a variable, walking up the scope chain.
        /// Throws UndefinedVariableError if not found anywhere.
        XObject get(const std::string &name, int line) const
        {
            {
                std::lock_guard<std::recursive_mutex> lk(mtx_);
                auto it = vars_.find(name);
                if (it != vars_.end())
                    return it->second;
            }
            if (parent_)
                return parent_->get(name, line);
            throw UndefinedVariableError(name, line);
        }

        /// Set a variable:
        ///   1. Walk up the chain looking for an existing binding.
        ///   2. If found, update it in-place (preserves scope level).
        ///   3. If not found anywhere, create it in the *current* scope.
        void set(const std::string &name, XObject value, int line)
        {
            Environment *env = this;
            while (env)
            {
                std::lock_guard<std::recursive_mutex> lk(env->mtx_);
                auto it = env->vars_.find(name);
                if (it != env->vars_.end())
                {
                    // Check if the variable is immutable
                    if (env->immutables_.count(name))
                        throw ImmutabilityError("cannot reassign immutable variable '" + name + "'", line);
                    it->second = std::move(value);
                    return;
                }
                env = env->parent_.get();
            }
            // Not found anywhere — create in current scope
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            vars_[name] = std::move(value);
        }

        /// Force-define in the current scope (for params, for-loop vars, etc.)
        void define(const std::string &name, XObject value)
        {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            vars_[name] = std::move(value);
        }

        /// Define an immutable variable in the current scope
        void defineImmutable(const std::string &name, XObject value)
        {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            vars_[name] = std::move(value);
            immutables_.insert(name);
        }

        /// Check whether a variable is immutable
        bool isImmutable(const std::string &name) const
        {
            {
                std::lock_guard<std::recursive_mutex> lk(mtx_);
                if (immutables_.count(name))
                    return true;
            }
            if (parent_)
                return parent_->isImmutable(name);
            return false;
        }

        /// Check whether a variable exists anywhere in the chain
        bool has(const std::string &name) const
        {
            {
                std::lock_guard<std::recursive_mutex> lk(mtx_);
                if (vars_.count(name))
                    return true;
            }
            if (parent_)
                return parent_->has(name);
            return false;
        }

        /// Check whether a variable exists in this scope only (no parent walk)
        bool hasLocal(const std::string &name) const
        {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            return vars_.count(name) > 0;
        }

        /// Collect variable names defined in THIS scope only (no parent walk)
        std::vector<std::string> allLocalNames() const
        {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            std::vector<std::string> names;
            names.reserve(vars_.size());
            for (auto &kv : vars_)
                names.push_back(kv.first);
            return names;
        }

        /// Parent accessor (for debugging / testing)
        Environment *parent() const { return parent_.get(); }
        const std::shared_ptr<Environment> &parentShared() const { return parent_; }

        /// Collect all variable names visible from this scope (walks up chain)
        std::vector<std::string> allNames() const
        {
            std::vector<std::string> names;
            const Environment *env = this;
            while (env)
            {
                std::lock_guard<std::recursive_mutex> lk(env->mtx_);
                for (auto &kv : env->vars_)
                    names.push_back(kv.first);
                env = env->parent_.get();
            }
            return names;
        }

        /// Direct access to the variable map (for GC cycle-collector traversal)
        const std::unordered_map<std::string, XObject> &vars() const { return vars_; }

        /// Thread-safe snapshot of the variable map
        std::unordered_map<std::string, XObject> snapshotVars() const
        {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            return vars_;
        }

    private:
        mutable std::recursive_mutex mtx_;
        std::unordered_map<std::string, XObject> vars_;
        std::unordered_set<std::string> immutables_;
        std::shared_ptr<Environment> parent_;
    };

} // namespace xell
