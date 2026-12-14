#pragma once

// =============================================================================
// xell_symbol_provider.hpp — Xell keywords, builtins and variables
// =============================================================================

#include "provider.hpp"
#include "../completer.hpp"

namespace xell
{
namespace completion
{

    class XellSymbolProvider : public ICompletionProvider
    {
    public:
        explicit XellSymbolProvider(Completer &symbols) : symbols_(symbols) {}

        void complete(const CompletionContext &ctx, std::vector<Candidate> &out) override
        {
            for (auto &name : symbols_.complete(ctx.current))
                out.push_back({name, name, symbols_.isKeyword(name) ? CandidateKind::Keyword : CandidateKind::Symbol});
        }

    private:
        Completer &symbols_;
    };

} // namespace completion
} // namespace xell
