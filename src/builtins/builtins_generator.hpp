#pragma once

// =============================================================================
// Generator builtins — next, is_exhausted, gen_collect
// =============================================================================

#include "builtin_registry.hpp"
#include <thread>

namespace xell
{

    inline void registerGeneratorBuiltins(BuiltinTable &t, std::vector<std::string> &output, bool &streamOutput)
    {
        // next(generator) — resume generator, return next yielded value
        t["next"] = [&output, &streamOutput](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("next", 1, (int)args.size(), line);
            if (!args[0].isGenerator())
                throw TypeError("next() expects a generator, got " +
                                    std::string(xtype_name(args[0].type())),
                                line);

            auto &gen = args[0].asGeneratorMut();
            XObject val = XObject::makeNone();
            bool done = gen.state->advance(output, val, streamOutput);
            if (done)
                throw RuntimeError("next() called on exhausted generator", line);
            return val;
        };

        // is_exhausted(generator) — check if generator is done
        t["is_exhausted"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_exhausted", 1, (int)args.size(), line);
            if (!args[0].isGenerator())
                throw TypeError("is_exhausted() expects a generator, got " +
                                    std::string(xtype_name(args[0].type())),
                                line);

            auto &gen = args[0].asGenerator();
            std::lock_guard<std::mutex> lock(gen.state->mtx);
            return XObject::makeBool(gen.state->phase == GeneratorState::Phase::DONE);
        };

        // gen_collect(generator) — exhaust generator, return list of all yielded values
        t["gen_collect"] = [&output, &streamOutput](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("gen_collect", 1, (int)args.size(), line);
            if (!args[0].isGenerator())
                throw TypeError("gen_collect() expects a generator, got " +
                                    std::string(xtype_name(args[0].type())),
                                line);

            auto &gen = args[0].asGeneratorMut();
            auto &state = gen.state;
            std::vector<XObject> results;

            while (true)
            {
                XObject val = XObject::makeNone();
                bool done = state->advance(output, val, streamOutput);
                if (done)
                    break;
                results.push_back(std::move(val));
            }

            return XObject::makeList(std::move(results));
        };
    }

    inline void registerGeneratorBuiltins(BuiltinTable &t, std::vector<std::string> &output)
    {
        static bool dummyStream = false;
        registerGeneratorBuiltins(t, output, dummyStream);
    }

    inline void registerGeneratorBuiltins(BuiltinTable &t)
    {
        static std::vector<std::string> dummyOutput;
        static bool dummyStream = false;
        registerGeneratorBuiltins(t, dummyOutput, dummyStream);
    }

} // namespace xell
