#include "lsp_client.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <sstream>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace xterm
{

    // =========================================================================
    // URI Helpers
    // =========================================================================

    std::string LspClient::pathToFileUri(const std::string &path)
    {
        if (path.empty())
            return "";
        std::error_code ec;
        std::string abs = fs::weakly_canonical(path, ec).string();
        if (abs.empty())
            abs = path;
        std::replace(abs.begin(), abs.end(), '\\', '/');
        if (abs.front() != '/')
            abs = "/" + abs;

        std::string out = "file://";
        for (unsigned char c : abs)
        {
            if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':')
            {
                out += static_cast<char>(c);
            }
            else
            {
                char buf[4];
                std::snprintf(buf, sizeof(buf), "%%%02X", c);
                out += buf;
            }
        }
        return out;
    }

    std::string LspClient::fileUriToPath(const std::string &uri)
    {
        const std::string prefix = "file://";
        std::string s = (uri.rfind(prefix, 0) == 0) ? uri.substr(prefix.size()) : uri;

        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == '%' && i + 2 < s.size())
            {
                unsigned int val = 0;
                if (std::sscanf(s.substr(i + 1, 2).c_str(), "%x", &val) == 1)
                {
                    out += static_cast<char>(val);
                    i += 2;
                    continue;
                }
            }
            out += s[i];
        }
#ifdef _WIN32
        if (out.size() >= 3 && out[0] == '/' && std::isalpha(static_cast<unsigned char>(out[1])) && out[2] == ':')
            out.erase(out.begin());
#endif
        return out;
    }

    // =========================================================================
    // LspClient
    // =========================================================================

    bool LspClient::start(const LanguageConfig &cfg, const std::string &rootPath)
    {
        shutdown();
        if (cfg.lsp.command.empty())
            return false;

        languageId_ = cfg.id;
        rootPath_ = rootPath;
        initialized_ = false;

        transport_.setNotificationHandler([this](const std::string &m, const xell::json::Value &p) {
            handleNotification(m, p);
        });
        transport_.setServerRequestHandler([this](const xell::json::Value &id,
                                                  const std::string &m,
                                                  const xell::json::Value &p) {
            handleServerRequest(id, m, p);
        });

        if (!transport_.start(cfg.lsp.command, rootPath))
            return false;

        xell::json::Value initParams;
#ifdef _WIN32
        initParams["processId"] = static_cast<int64_t>(_getpid());
#else
        initParams["processId"] = static_cast<int64_t>(::getpid());
#endif
        if (!rootPath.empty())
            initParams["rootUri"] = pathToFileUri(rootPath);
        else
            initParams["rootUri"] = xell::json::Value();

        xell::json::Value caps;
        xell::json::Value textDoc;
        textDoc["synchronization"]["didSave"] = true;
        textDoc["publishDiagnostics"]["relatedInformation"] = true;
        textDoc["completion"]["completionItem"]["snippetSupport"] = true;
        textDoc["hover"]["contentFormat"] = xell::json::Value(xell::json::Array{
            xell::json::Value(std::string("markdown")),
            xell::json::Value(std::string("plaintext"))});
        textDoc["definition"]["linkSupport"] = false;
        textDoc["inlayHint"]["dynamicRegistration"] = false;
        textDoc["signatureHelp"]["signatureInformation"]["documentationFormat"] = xell::json::Value(xell::json::Array{
            xell::json::Value(std::string("plaintext"))});
        caps["textDocument"] = std::move(textDoc);
        initParams["capabilities"] = std::move(caps);

        if (!cfg.lsp.initializationOptions.isNull())
            initParams["initializationOptions"] = cfg.lsp.initializationOptions;

        transport_.sendRequest("initialize", initParams,
                               [this](const xell::json::Value & /*res*/, const xell::json::Value &err)
                               {
                                   if (!err.isNull())
                                       return;
                                   transport_.sendNotification("initialized", xell::json::Value(xell::json::Object{}));
                                   initialized_ = true;
                                   auto queued = std::move(preInitQueue_);
                                   preInitQueue_.clear();
                                   for (auto &fn : queued)
                                   {
                                       if (fn)
                                           fn();
                                   }
                               });
        return true;
    }

    void LspClient::shutdown()
    {
        if (transport_.isRunning())
        {
            transport_.sendRequest("shutdown", xell::json::Value(), nullptr);
            transport_.sendNotification("exit", xell::json::Value());
            transport_.stop();
        }
        initialized_ = false;
        preInitQueue_.clear();
    }

    void LspClient::sendOrQueue(std::function<void()> fn)
    {
        if (initialized_)
            fn();
        else
            preInitQueue_.push_back(std::move(fn));
    }

    void LspClient::didOpen(const std::string &uri, const std::string &langId, int version, const std::string &text)
    {
        sendOrQueue([this, uri, langId, version, text]() {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["textDocument"]["languageId"] = langId;
            params["textDocument"]["version"] = static_cast<int64_t>(version);
            params["textDocument"]["text"] = text;
            transport_.sendNotification("textDocument/didOpen", params);
        });
    }

    void LspClient::didOpen(const std::string &uri, const std::string &langId, int version, const TextSnapshot &snapshot)
    {
        sendOrQueue([this, uri, langId, version, snapshot]() {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["textDocument"]["languageId"] = langId;
            params["textDocument"]["version"] = static_cast<int64_t>(version);
            params["textDocument"]["text"] = snapshot.getText();
            transport_.sendNotification("textDocument/didOpen", params);
        });
    }

    void LspClient::didChange(const std::string &uri, int version, const std::string &fullText)
    {
        sendOrQueue([this, uri, version, fullText]() {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["textDocument"]["version"] = static_cast<int64_t>(version);
            xell::json::Value change;
            change["text"] = fullText;
            params["contentChanges"] = xell::json::Value(xell::json::Array{std::move(change)});
            transport_.sendNotification("textDocument/didChange", params);
        });
    }

    void LspClient::didChange(const std::string &uri, int version, const TextSnapshot &snapshot)
    {
        sendOrQueue([this, uri, version, snapshot]() {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["textDocument"]["version"] = static_cast<int64_t>(version);
            xell::json::Value change;
            change["text"] = snapshot.getText();
            params["contentChanges"] = xell::json::Value(xell::json::Array{std::move(change)});
            transport_.sendNotification("textDocument/didChange", params);
        });
    }

    void LspClient::didSave(const std::string &uri, const std::string &text)
    {
        sendOrQueue([this, uri, text]() {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["text"] = text;
            transport_.sendNotification("textDocument/didSave", params);
        });
    }

    void LspClient::didSave(const std::string &uri, const TextSnapshot &snapshot)
    {
        sendOrQueue([this, uri, snapshot]() {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["text"] = snapshot.getText();
            transport_.sendNotification("textDocument/didSave", params);
        });
    }

    void LspClient::didClose(const std::string &uri)
    {
        sendOrQueue([this, uri]() {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            transport_.sendNotification("textDocument/didClose", params);
        });
    }

    void LspClient::requestCompletion(const std::string &uri, int line, int character, CompletionCallback cb)
    {
        sendOrQueue([this, uri, line, character, cb = std::move(cb)]() mutable {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["position"]["line"] = static_cast<int64_t>(line);
            params["position"]["character"] = static_cast<int64_t>(character);
            transport_.sendRequest("textDocument/completion", params,
                                   [cb = std::move(cb)](const xell::json::Value &res, const xell::json::Value &err)
                                   {
                                       std::vector<LspCompletionItem> items;
                                       if (!err.isNull() || res.isNull())
                                       {
                                           if (cb) cb(items);
                                           return;
                                       }
                                       const xell::json::Value *arr = nullptr;
                                       if (res.isArray())
                                           arr = &res;
                                       else if (res.isObject() && res.has("items") && res["items"].isArray())
                                           arr = &res["items"];

                                       if (arr)
                                       {
                                           for (const auto &v : arr->asArray())
                                           {
                                               if (!v.isObject())
                                                   continue;
                                               LspCompletionItem item;
                                               item.label = v.getString("label");
                                               item.kind = static_cast<int>(v.getInt("kind", 1));
                                               item.detail = v.getString("detail");
                                               item.insertText = v.getString("insertText", item.label);
                                               item.isSnippet = (v.getInt("insertTextFormat", 1) == 2);
                                               if (!item.label.empty())
                                                   items.push_back(std::move(item));
                                           }
                                       }
                                       if (cb) cb(items);
                                   });
        });
    }

    void LspClient::requestDefinition(const std::string &uri, int line, int character, LocationsCallback cb)
    {
        sendOrQueue([this, uri, line, character, cb = std::move(cb)]() mutable {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["position"]["line"] = static_cast<int64_t>(line);
            params["position"]["character"] = static_cast<int64_t>(character);
            transport_.sendRequest("textDocument/definition", params,
                                   [cb = std::move(cb)](const xell::json::Value &res, const xell::json::Value &err)
                                   {
                                       if (!err.isNull() || res.isNull())
                                       {
                                           if (cb) cb({});
                                           return;
                                       }
                                       if (cb) cb(parseLocations(res));
                                   });
        });
    }

    void LspClient::requestReferences(const std::string &uri, int line, int character, LocationsCallback cb)
    {
        sendOrQueue([this, uri, line, character, cb = std::move(cb)]() mutable {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["position"]["line"] = static_cast<int64_t>(line);
            params["position"]["character"] = static_cast<int64_t>(character);
            params["context"]["includeDeclaration"] = true;
            transport_.sendRequest("textDocument/references", params,
                                   [cb = std::move(cb)](const xell::json::Value &res, const xell::json::Value &err)
                                   {
                                       if (!err.isNull() || res.isNull())
                                       {
                                           if (cb) cb({});
                                           return;
                                       }
                                       if (cb) cb(parseLocations(res));
                                   });
        });
    }

    void LspClient::requestHover(const std::string &uri, int line, int character, HoverCallback cb)
    {
        sendOrQueue([this, uri, line, character, cb = std::move(cb)]() mutable {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["position"]["line"] = static_cast<int64_t>(line);
            params["position"]["character"] = static_cast<int64_t>(character);
            transport_.sendRequest("textDocument/hover", params,
                                   [cb = std::move(cb)](const xell::json::Value &res, const xell::json::Value &err)
                                   {
                                       LspHoverResult hover;
                                       if (!err.isNull() && res.isObject() && res.has("contents"))
                                       {
                                           // fallthrough
                                       }
                                       if (err.isNull() && res.isObject() && res.has("contents"))
                                       {
                                           const auto &c = res["contents"];
                                           if (c.isString())
                                               hover.contents = c.asString();
                                           else if (c.isObject() && c.has("value"))
                                               hover.contents = c.getString("value");
                                           else if (c.isArray())
                                           {
                                               for (const auto &part : c.asArray())
                                               {
                                                   if (part.isString())
                                                       hover.contents += part.asString() + "\n";
                                                   else if (part.isObject() && part.has("value"))
                                                       hover.contents += part.getString("value") + "\n";
                                               }
                                           }
                                           if (res.has("range") && res["range"].isObject())
                                               hover.range = parseRange(res["range"]);
                                           hover.valid = !hover.contents.empty();
                                       }
                                       if (cb) cb(hover);
                                   });
        });
    }

    void LspClient::requestRename(const std::string &uri, int line, int character,
                                  const std::string &newName, RenameCallback cb)
    {
        sendOrQueue([this, uri, line, character, newName, cb = std::move(cb)]() mutable {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["position"]["line"] = static_cast<int64_t>(line);
            params["position"]["character"] = static_cast<int64_t>(character);
            params["newName"] = newName;
            transport_.sendRequest("textDocument/rename", params,
                                   [cb = std::move(cb)](const xell::json::Value &res, const xell::json::Value &err)
                                   {
                                       LspWorkspaceEdits edits;
                                       if (err.isNull() && res.isObject() && res.has("changes") && res["changes"].isObject())
                                       {
                                           for (const auto &[docUri, arr] : res["changes"].asObject())
                                           {
                                               if (!arr.isArray())
                                                   continue;
                                               for (const auto &e : arr.asArray())
                                               {
                                                   if (!e.isObject())
                                                       continue;
                                                   LspTextEdit te;
                                                   te.range = parseRange(e["range"]);
                                                   te.newText = e.getString("newText");
                                                   edits[docUri].push_back(std::move(te));
                                               }
                                           }
                                       }
                                       if (cb) cb(edits);
                                   });
        });
    }

    void LspClient::requestInlayHints(const std::string &uri, int startLine, int endLine, InlayHintsCallback cb)
    {
        sendOrQueue([this, uri, startLine, endLine, cb = std::move(cb)]() mutable {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["range"]["start"]["line"] = static_cast<int64_t>(std::max(0, startLine));
            params["range"]["start"]["character"] = static_cast<int64_t>(0);
            params["range"]["end"]["line"] = static_cast<int64_t>(std::max(0, endLine));
            params["range"]["end"]["character"] = static_cast<int64_t>(0);
            transport_.sendRequest("textDocument/inlayHint", params,
                                   [cb = std::move(cb)](const xell::json::Value &res, const xell::json::Value &err)
                                   {
                                       std::vector<LspInlayHint> hints;
                                       if (err.isNull() && res.isArray())
                                       {
                                           for (const auto &h : res.asArray())
                                           {
                                               if (!h.isObject() || !h.has("position"))
                                                   continue;
                                               LspInlayHint item;
                                               item.position.line = static_cast<int>(h["position"].getInt("line", 0));
                                               item.position.character = static_cast<int>(h["position"].getInt("character", 0));
                                               item.kind = static_cast<int>(h.getInt("kind", 1));
                                               const auto &lbl = h["label"];
                                               if (lbl.isString())
                                                   item.label = lbl.asString();
                                               else if (lbl.isArray())
                                               {
                                                   for (const auto &part : lbl.asArray())
                                                       if (part.isObject())
                                                           item.label += part.getString("value");
                                               }
                                               if (!item.label.empty())
                                                   hints.push_back(std::move(item));
                                           }
                                       }
                                       if (cb) cb(hints);
                                   });
        });
    }

    void LspClient::requestSignatureHelp(const std::string &uri, int line, int character, SignatureHelpCallback cb)
    {
        sendOrQueue([this, uri, line, character, cb = std::move(cb)]() mutable {
            xell::json::Value params;
            params["textDocument"]["uri"] = uri;
            params["position"]["line"] = static_cast<int64_t>(line);
            params["position"]["character"] = static_cast<int64_t>(character);
            transport_.sendRequest("textDocument/signatureHelp", params,
                                   [cb = std::move(cb)](const xell::json::Value &res, const xell::json::Value &err)
                                   {
                                       std::string sig;
                                       if (err.isNull() && res.isObject() &&
                                           res.has("signatures") && res["signatures"].isArray() &&
                                           !res["signatures"].asArray().empty())
                                       {
                                           int idx = static_cast<int>(res.getInt("activeSignature", 0));
                                           const auto &arr = res["signatures"].asArray();
                                           if (idx < 0 || idx >= static_cast<int>(arr.size()))
                                               idx = 0;
                                           if (arr[idx].isObject())
                                               sig = arr[idx].getString("label");
                                       }
                                       if (cb) cb(sig);
                                   });
        });
    }

    void LspClient::handleNotification(const std::string &method, const xell::json::Value &params)
    {
        if (method == "textDocument/publishDiagnostics" && params.isObject())
        {
            std::string uri = params.getString("uri");
            std::vector<LspDiagnostic> diags;
            if (params.has("diagnostics") && params["diagnostics"].isArray())
            {
                for (const auto &d : params["diagnostics"].asArray())
                {
                    if (!d.isObject())
                        continue;
                    LspDiagnostic item;
                    item.range = parseRange(d["range"]);
                    item.severity = static_cast<int>(d.getInt("severity", 1));
                    item.message = d.getString("message");
                    item.source = d.getString("source");
                    diags.push_back(std::move(item));
                }
            }
            if (onDiagnostics_)
                onDiagnostics_(uri, diags);
        }
    }

    void LspClient::handleServerRequest(const xell::json::Value &id,
                                        const std::string &method,
                                        const xell::json::Value & /*params*/)
    {
        if (method == "workspace/configuration")
            transport_.sendResponse(id, xell::json::Value(xell::json::Array{}));
        else
            transport_.sendResponse(id, xell::json::Value());
    }

    LspRange LspClient::parseRange(const xell::json::Value &v)
    {
        LspRange r;
        if (!v.isObject())
            return r;
        if (v.has("start") && v["start"].isObject())
        {
            r.start.line = static_cast<int>(v["start"].getInt("line", 0));
            r.start.character = static_cast<int>(v["start"].getInt("character", 0));
        }
        if (v.has("end") && v["end"].isObject())
        {
            r.end.line = static_cast<int>(v["end"].getInt("line", 0));
            r.end.character = static_cast<int>(v["end"].getInt("character", 0));
        }
        return r;
    }

    std::vector<LspLocation> LspClient::parseLocations(const xell::json::Value &result)
    {
        std::vector<LspLocation> locs;
        auto pushLoc = [&](const xell::json::Value &v)
        {
            if (!v.isObject())
                return;
            if (v.has("targetUri"))
            {
                LspLocation l;
                l.uri = v.getString("targetUri");
                l.range = parseRange(v["targetSelectionRange"].isObject()
                                         ? v["targetSelectionRange"]
                                         : v["targetRange"]);
                if (!l.uri.empty())
                    locs.push_back(std::move(l));
            }
            else if (v.has("uri"))
            {
                LspLocation l;
                l.uri = v.getString("uri");
                l.range = parseRange(v["range"]);
                if (!l.uri.empty())
                    locs.push_back(std::move(l));
            }
        };

        if (result.isObject())
            pushLoc(result);
        else if (result.isArray())
            for (const auto &v : result.asArray())
                pushLoc(v);
        return locs;
    }

    // =========================================================================
    // LspManager
    // =========================================================================

    std::string LspManager::resolveRootPath(const LanguageConfig &lang,
                                            const std::string &filePath,
                                            const std::string &workspaceRoot)
    {
        std::error_code ec;
        if (!filePath.empty())
        {
            fs::path cur = fs::path(filePath).parent_path();
            while (!cur.empty())
            {
                for (const auto &marker : lang.lsp.rootMarkers)
                {
                    if (fs::exists(cur / marker, ec))
                        return cur.string();
                }
                fs::path parent = cur.parent_path();
                if (parent == cur)
                    break;
                cur = parent;
            }
        }
        if (!workspaceRoot.empty())
            return workspaceRoot;
        if (!filePath.empty())
            return fs::path(filePath).parent_path().string();
        return ".";
    }

    LspClient *LspManager::findClientForFile(const LanguageConfig &lang,
                                             const std::string &filePath,
                                             const std::string &workspaceRoot) const
    {
        std::string root = resolveRootPath(lang, filePath, workspaceRoot);
        auto it = clients_.find(makeKey(lang.id, root));
        return (it != clients_.end()) ? it->second.get() : nullptr;
    }

    LspClient *LspManager::clientForFile(const LanguageConfig &lang,
                                         const std::string &filePath,
                                         const std::string &workspaceRoot)
    {
        if (lang.lsp.command.empty())
            return nullptr;
        std::string root = resolveRootPath(lang, filePath, workspaceRoot);
        std::string key = makeKey(lang.id, root);

        auto it = clients_.find(key);
        if (it != clients_.end() && it->second->isRunning())
            return it->second.get();

        auto client = std::make_unique<LspClient>();
        if (onDiagnostics_)
            client->setDiagnosticsHandler(onDiagnostics_);
        if (!client->start(lang, root))
            return nullptr;

        LspClient *ptr = client.get();
        clients_[key] = std::move(client);
        return ptr;
    }

    size_t LspManager::pollAll()
    {
        size_t count = 0;
        for (auto &[key, client] : clients_)
        {
            if (client)
                count += client->poll();
        }
        return count;
    }

    void LspManager::shutdownAll()
    {
        for (auto &[key, client] : clients_)
        {
            if (client)
                client->shutdown();
        }
        clients_.clear();
    }

} // namespace xterm
