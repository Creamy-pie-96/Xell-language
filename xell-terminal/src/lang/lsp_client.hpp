#pragma once

// =============================================================================
// lsp_client.hpp — Language Server Protocol (3.17) client & manager
// =============================================================================
// Spawns external language servers (clangd, pyright, rust-analyzer, gopls,
// typescript-language-server, xell-lsp, etc.) via JsonRpcTransport and exposes
// async callbacks polled on the main UI thread.
// =============================================================================

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "../editor/sum_tree.hpp"
#include "jsonrpc_transport.hpp"
#include "language_registry.hpp"

namespace xterm
{

    struct LspPosition
    {
        int line = 0;      // 0-based
        int character = 0; // 0-based UTF-16/UTF-8 offset
    };

    struct LspRange
    {
        LspPosition start;
        LspPosition end;
    };

    struct LspLocation
    {
        std::string uri;
        LspRange range;
    };

    struct LspDiagnostic
    {
        LspRange range;
        int severity = 1; // 1=Error, 2=Warning, 3=Info, 4=Hint
        std::string message;
        std::string source;
    };

    struct LspCompletionItem
    {
        std::string label;
        int kind = 1; // LSP CompletionItemKind
        std::string detail;
        std::string insertText;
        bool isSnippet = false;
    };

    struct LspHoverResult
    {
        bool valid = false;
        std::string contents;
        LspRange range;
    };

    struct LspTextEdit
    {
        LspRange range;
        std::string newText;
    };

    struct LspInlayHint
    {
        LspPosition position;
        std::string label;
        int kind = 1; // 1=Type, 2=Parameter
    };

    using LspWorkspaceEdits = std::unordered_map<std::string, std::vector<LspTextEdit>>;

    class LspClient
    {
    public:
        using DiagnosticsHandler = std::function<void(const std::string &uri,
                                                      const std::vector<LspDiagnostic> &diags)>;
        using CompletionCallback = std::function<void(const std::vector<LspCompletionItem> &items)>;
        using LocationsCallback = std::function<void(const std::vector<LspLocation> &locs)>;
        using HoverCallback = std::function<void(const LspHoverResult &hover)>;
        using RenameCallback = std::function<void(const LspWorkspaceEdits &edits)>;
        using InlayHintsCallback = std::function<void(const std::vector<LspInlayHint> &hints)>;
        using SignatureHelpCallback = std::function<void(const std::string &signature)>;

        LspClient() = default;
        ~LspClient() { shutdown(); }

        LspClient(const LspClient &) = delete;
        LspClient &operator=(const LspClient &) = delete;

        bool start(const LanguageConfig &cfg, const std::string &rootPath);
        void shutdown();

        bool isRunning() const { return transport_.isRunning(); }
        bool isInitialized() const { return initialized_; }
        const std::string &languageId() const { return languageId_; }
        const std::string &rootPath() const { return rootPath_; }

        void setDiagnosticsHandler(DiagnosticsHandler h) { onDiagnostics_ = std::move(h); }

        void didOpen(const std::string &uri, const std::string &langId, int version, const std::string &text);
        void didOpen(const std::string &uri, const std::string &langId, int version, const TextSnapshot &snapshot);
        void didChange(const std::string &uri, int version, const std::string &fullText);
        void didChange(const std::string &uri, int version, const TextSnapshot &snapshot);
        void didSave(const std::string &uri, const std::string &text);
        void didSave(const std::string &uri, const TextSnapshot &snapshot);
        void didClose(const std::string &uri);

        void requestCompletion(const std::string &uri, int line, int character, CompletionCallback cb);
        void requestDefinition(const std::string &uri, int line, int character, LocationsCallback cb);
        void requestReferences(const std::string &uri, int line, int character, LocationsCallback cb);
        void requestHover(const std::string &uri, int line, int character, HoverCallback cb);
        void requestRename(const std::string &uri, int line, int character, const std::string &newName, RenameCallback cb);
        void requestInlayHints(const std::string &uri, int startLine, int endLine, InlayHintsCallback cb);
        void requestSignatureHelp(const std::string &uri, int line, int character, SignatureHelpCallback cb);

        size_t poll() { return transport_.poll(); }

        static std::string pathToFileUri(const std::string &path);
        static std::string fileUriToPath(const std::string &uri);

    private:
        JsonRpcTransport transport_;
        std::string languageId_;
        std::string rootPath_;
        bool initialized_ = false;
        std::vector<std::function<void()>> preInitQueue_;
        DiagnosticsHandler onDiagnostics_;

        void sendOrQueue(std::function<void()> fn);
        void handleNotification(const std::string &method, const xell::json::Value &params);
        void handleServerRequest(const xell::json::Value &id,
                                 const std::string &method,
                                 const xell::json::Value &params);

        static LspRange parseRange(const xell::json::Value &v);
        static std::vector<LspLocation> parseLocations(const xell::json::Value &result);
    };

    // ─── Multi-language LSP Manager ──────────────────────────────────────────

    class LspManager
    {
    public:
        using DiagnosticsHandler = LspClient::DiagnosticsHandler;

        ~LspManager() { shutdownAll(); }

        void setDiagnosticsHandler(DiagnosticsHandler h) { onDiagnostics_ = std::move(h); }

        /// Get or lazily start an LspClient for `(lang, filePath)`.
        /// Returns nullptr if `lang.lsp.command` is empty or fails to spawn.
        LspClient *clientForFile(const LanguageConfig &lang,
                                 const std::string &filePath,
                                 const std::string &workspaceRoot);

        /// Lookup an already-running client for `lang.id` without spawning.
        LspClient *findClientForFile(const LanguageConfig &lang,
                                     const std::string &filePath,
                                     const std::string &workspaceRoot) const;

        size_t pollAll();
        void shutdownAll();

        static std::string resolveRootPath(const LanguageConfig &lang,
                                           const std::string &filePath,
                                           const std::string &workspaceRoot);

    private:
        std::unordered_map<std::string, std::unique_ptr<LspClient>> clients_;
        DiagnosticsHandler onDiagnostics_;

        static std::string makeKey(const std::string &langId, const std::string &rootPath)
        {
            return langId + "@" + rootPath;
        }
    };

} // namespace xterm
