#include "dap_client.hpp"

#include <memory>

namespace xterm
{

    bool DapClient::start(const LanguageConfig &cfg,
                          const std::string &programPath,
                          const std::string &cwd,
                          const std::string &sourceFilePath,
                          const std::vector<int> &initialBreakpoints1Based)
    {
        stop();
        if (cfg.dap.adapter.empty())
            return false;

        adapterType_ = cfg.dap.type;
        programPath_ = programPath;
        cwd_ = cwd;
        sourceFilePath_ = sourceFilePath;
        initialBreakpoints_ = initialBreakpoints1Based;
        configDoneSent_ = false;

        transport_.setRawMessageHandler([this](const xell::json::Value &msg) {
            handleRawMessage(msg);
        });
        transport_.setDisconnectHandler([this]() {
            if (onTerminated_)
                onTerminated_();
        });

        if (!transport_.start(cfg.dap.adapter, cwd))
            return false;

        xell::json::Value initArgs;
        initArgs["clientID"] = std::string("xell-terminal");
        initArgs["adapterID"] = adapterType_.empty() ? cfg.id : adapterType_;
        initArgs["linesStartAt1"] = true;
        initArgs["columnsStartAt1"] = true;
        initArgs["pathFormat"] = std::string("path");
        initArgs["supportsVariableType"] = true;

        sendDapRequest("initialize", initArgs,
                       [this, cfg](bool ok, const xell::json::Value & /*body*/)
                       {
                           if (!ok)
                               return;
                           xell::json::Value launchArgs;
                           launchArgs["program"] = programPath_;
                           if (!cwd_.empty())
                               launchArgs["cwd"] = cwd_;
                           launchArgs["stopOnEntry"] = true;
                           sendDapRequest(cfg.dap.request.empty() ? "launch" : cfg.dap.request,
                                          launchArgs, nullptr);
                       });

        return true;
    }

    void DapClient::stop()
    {
        if (transport_.isRunning())
        {
            xell::json::Value args;
            args["terminateDebuggee"] = true;
            sendDapRequest("disconnect", args, nullptr);
            transport_.stop();
        }
        pending_.clear();
        configDoneSent_ = false;
    }

    int64_t DapClient::sendDapRequest(const std::string &command,
                                      const xell::json::Value &arguments,
                                      ResponseCb cb)
    {
        int64_t s = seq_.fetch_add(1);
        xell::json::Value req;
        req["seq"] = s;
        req["type"] = std::string("request");
        req["command"] = command;
        if (!arguments.isNull())
            req["arguments"] = arguments;

        if (cb)
            pending_[s] = std::move(cb);

        if (!transport_.sendRaw(req))
        {
            pending_.erase(s);
            return -1;
        }
        return s;
    }

    void DapClient::setBreakpoints(const std::string &filePath, const std::vector<int> &lines1Based)
    {
        if (!transport_.isRunning() || filePath.empty())
            return;
        xell::json::Value args;
        args["source"]["path"] = filePath;
        xell::json::Array bps;
        for (int line : lines1Based)
        {
            xell::json::Value bp;
            bp["line"] = static_cast<int64_t>(line);
            bps.push_back(std::move(bp));
        }
        args["breakpoints"] = xell::json::Value(std::move(bps));
        sendDapRequest("setBreakpoints", args, nullptr);
    }

    void DapClient::sendContinue()
    {
        xell::json::Value args;
        args["threadId"] = activeThreadId_;
        sendDapRequest("continue", args, nullptr);
    }

    void DapClient::sendStepOver()
    {
        xell::json::Value args;
        args["threadId"] = activeThreadId_;
        sendDapRequest("next", args, nullptr);
    }

    void DapClient::sendStepInto()
    {
        xell::json::Value args;
        args["threadId"] = activeThreadId_;
        sendDapRequest("stepIn", args, nullptr);
    }

    void DapClient::sendStepOut()
    {
        xell::json::Value args;
        args["threadId"] = activeThreadId_;
        sendDapRequest("stepOut", args, nullptr);
    }

    void DapClient::handleRawMessage(const xell::json::Value &msg)
    {
        std::string type = msg.getString("type");
        if (type == "response")
        {
            int64_t reqSeq = msg.getInt("request_seq", -1);
            bool success = msg.getBool("success", false);
            auto it = pending_.find(reqSeq);
            if (it != pending_.end())
            {
                ResponseCb cb = std::move(it->second);
                pending_.erase(it);
                if (cb)
                    cb(success, msg["body"]);
            }
        }
        else if (type == "event")
        {
            handleEvent(msg.getString("event"), msg["body"]);
        }
    }

    void DapClient::handleEvent(const std::string &event, const xell::json::Value &body)
    {
        if (event == "initialized")
        {
            if (!sourceFilePath_.empty())
                setBreakpoints(sourceFilePath_, initialBreakpoints_);
            if (!configDoneSent_)
            {
                configDoneSent_ = true;
                sendDapRequest("configurationDone", xell::json::Value(xell::json::Object{}), nullptr);
            }
        }
        else if (event == "stopped" && body.isObject())
        {
            std::string reason = body.getString("reason", "pause");
            int64_t tid = body.getInt("threadId", activeThreadId_);
            activeThreadId_ = tid;
            fetchStoppedDetails(reason, tid);
        }
        else if (event == "output" && body.isObject())
        {
            if (onOutput_)
                onOutput_(body.getString("category", "console"), body.getString("output"));
        }
        else if (event == "terminated" || event == "exited")
        {
            if (onTerminated_)
                onTerminated_();
        }
    }

    void DapClient::fetchStoppedDetails(const std::string &reason, int64_t threadId)
    {
        auto state = std::make_shared<DapStoppedState>();
        state->reason = reason;
        state->threadId = threadId;

        xell::json::Value stackArgs;
        stackArgs["threadId"] = threadId;
        stackArgs["startFrame"] = static_cast<int64_t>(0);
        stackArgs["levels"] = static_cast<int64_t>(20);

        sendDapRequest("stackTrace", stackArgs,
                       [this, state](bool ok, const xell::json::Value &body)
                       {
                           if (ok && body.isObject() && body.has("stackFrames") && body["stackFrames"].isArray())
                           {
                               for (const auto &f : body["stackFrames"].asArray())
                               {
                                   if (!f.isObject())
                                       continue;
                                   DapStackFrame sf;
                                   sf.id = f.getInt("id", 0);
                                   sf.name = f.getString("name");
                                   sf.line = static_cast<int>(f.getInt("line", 0));
                                   sf.column = static_cast<int>(f.getInt("column", 0));
                                   if (f.has("source") && f["source"].isObject())
                                       sf.sourcePath = f["source"].getString("path");
                                   state->frames.push_back(std::move(sf));
                               }
                           }

                           if (state->frames.empty())
                           {
                               if (onStopped_)
                                   onStopped_(*state);
                               return;
                           }

                           state->filePath = state->frames[0].sourcePath;
                           state->line = state->frames[0].line;

                           xell::json::Value scopeArgs;
                           scopeArgs["frameId"] = state->frames[0].id;
                           sendDapRequest("scopes", scopeArgs,
                                          [this, state](bool ok2, const xell::json::Value &sBody)
                                          {
                                              if (!ok2 || !sBody.isObject() || !sBody.has("scopes") || !sBody["scopes"].isArray() ||
                                                  sBody["scopes"].asArray().empty())
                                              {
                                                  if (onStopped_)
                                                      onStopped_(*state);
                                                  return;
                                              }

                                              const auto &scopesArr = sBody["scopes"].asArray();
                                              auto remaining = std::make_shared<size_t>(0);
                                              for (const auto &sc : scopesArr)
                                              {
                                                  if (sc.isObject() && sc.getInt("variablesReference", 0) > 0)
                                                      (*remaining)++;
                                              }
                                              if (*remaining == 0)
                                              {
                                                  if (onStopped_)
                                                      onStopped_(*state);
                                                  return;
                                              }

                                              for (const auto &sc : scopesArr)
                                              {
                                                  if (!sc.isObject())
                                                      continue;
                                                  int64_t vref = sc.getInt("variablesReference", 0);
                                                  if (vref <= 0)
                                                      continue;
                                                  std::string scopeName = sc.getString("name", "Locals");

                                                  xell::json::Value varArgs;
                                                  varArgs["variablesReference"] = vref;
                                                  sendDapRequest("variables", varArgs,
                                                                 [this, state, scopeName, remaining](bool ok3, const xell::json::Value &vBody)
                                                                 {
                                                                     if (ok3 && vBody.isObject() && vBody.has("variables") && vBody["variables"].isArray())
                                                                     {
                                                                         for (const auto &v : vBody["variables"].asArray())
                                                                         {
                                                                             if (!v.isObject())
                                                                                 continue;
                                                                             DapVariable dv;
                                                                             dv.name = v.getString("name");
                                                                             dv.value = v.getString("value");
                                                                             dv.type = v.getString("type");
                                                                             dv.scope = scopeName;
                                                                             dv.variablesReference = v.getInt("variablesReference", 0);
                                                                             state->variables.push_back(std::move(dv));
                                                                         }
                                                                     }
                                                                     if (--(*remaining) == 0 && onStopped_)
                                                                         onStopped_(*state);
                                                                 });
                                              }
                                          });
                       });
    }

} // namespace xterm
