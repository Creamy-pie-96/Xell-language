#pragma once

// =============================================================================
// ModuleLinker (Layer E) — Syntax-Agnostic Module Registry & Linker
// =============================================================================
// Coordinates compiled ModuleIR units across heterogeneous grammars:
//   - Assigns canonical module IDs
//   - Tracks dependency edges & detects cycles
//   - Links ModuleIR symbol tables independent of source syntax
// =============================================================================

#include "../ir/module_ir.hpp"
#include "../lib/errors/error.hpp"
#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace xell
{
    namespace module
    {

        class ModuleLinker
        {
        public:
            void registerModule(std::shared_ptr<ir::ModuleIR> ir)
            {
                if (!ir)
                    return;
                modules_[ir->moduleId] = ir;
                auto &deps = dependencies_[ir->moduleId];
                for (const auto &imp : ir->imports)
                {
                    if (std::find(deps.begin(), deps.end(), imp) == deps.end())
                        deps.push_back(imp);
                }
            }

            std::shared_ptr<ir::ModuleIR> getModule(const std::string &moduleId) const
            {
                auto it = modules_.find(moduleId);
                return (it != modules_.end()) ? it->second : nullptr;
            }

            bool hasModule(const std::string &moduleId) const
            {
                return modules_.count(moduleId) > 0;
            }

            void addDependency(const std::string &fromId, const std::string &toId, int line = 0)
            {
                if (fromId == toId || hasCycleFrom(toId, fromId))
                {
                    throw BringError("Circular module dependency detected: '" + fromId + "' <-> '" + toId + "'", line);
                }
                auto &deps = dependencies_[fromId];
                if (std::find(deps.begin(), deps.end(), toId) == deps.end())
                    deps.push_back(toId);
            }

            void removeDependency(const std::string &fromId, const std::string &toId)
            {
                auto it = dependencies_.find(fromId);
                if (it == dependencies_.end())
                    return;
                auto &deps = it->second;
                deps.erase(std::remove(deps.begin(), deps.end(), toId), deps.end());
            }

            bool hasExport(const std::string &moduleId, const std::string &symbol) const
            {
                auto mod = getModule(moduleId);
                if (!mod)
                    return false;
                for (const auto &e : mod->exports)
                {
                    if (e == symbol)
                        return true;
                }
                return false;
            }

            std::vector<std::string> registeredModules() const
            {
                std::vector<std::string> out;
                out.reserve(modules_.size());
                for (const auto &[id, _] : modules_)
                    out.push_back(id);
                return out;
            }

            void clear()
            {
                modules_.clear();
                dependencies_.clear();
            }

        private:
            std::unordered_map<std::string, std::shared_ptr<ir::ModuleIR>> modules_;
            std::unordered_map<std::string, std::vector<std::string>> dependencies_;

            bool hasCycleFrom(const std::string &current, const std::string &target) const
            {
                std::unordered_set<std::string> visited;
                std::vector<std::string> stack = {current};
                while (!stack.empty())
                {
                    std::string node = std::move(stack.back());
                    stack.pop_back();
                    if (node == target)
                        return true;
                    if (!visited.insert(node).second)
                        continue;
                    auto it = dependencies_.find(node);
                    if (it != dependencies_.end())
                    {
                        for (const auto &dep : it->second)
                            stack.push_back(dep);
                    }
                }
                return false;
            }
        };

    } // namespace module
} // namespace xell
