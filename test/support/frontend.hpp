#pragma once

// =============================================================================
// Test frontend switch: parse Xell source with the PEG frontend (the default)
// or with the legacy Lexer/Parser, chosen by the XELL_TEST_FRONTEND environment
// variable ("legacy" selects legacy; anything else, or unset, selects PEG).
//
// CTest registers every migrated unit test twice: `<name>` (PEG) and
// `<name>_legacy` (XELL_TEST_FRONTEND=legacy). See CMakeLists.txt.
// =============================================================================

#include "../../src/lexer/lexer.hpp"
#include "../../src/parser/parser.hpp"
#include "../../src/peg_frontend/peg_engine.hpp"
#include <cstdlib>
#include <string>

namespace xell_test
{
    inline bool usePegFrontend()
    {
        const char *v = std::getenv("XELL_TEST_FRONTEND");
        return !(v && std::string(v) == "legacy");
    }

    inline xell::Program parseSource(const std::string &source)
    {
        if (usePegFrontend())
        {
            dialect::XesyConfig cfg;
            auto prog = xell::peg_frontend::XellPegEngine::parse(source, cfg, 0, "<test>");
            return std::move(*prog);
        }
        xell::Lexer lexer(source);
        auto tokens = lexer.tokenize();
        xell::Parser parser(tokens);
        return parser.parse();
    }
} // namespace xell_test
