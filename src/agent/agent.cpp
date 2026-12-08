#include "agent/agent.h"
#include "tools/computer_tool.h"
#include <algorithm>
#include "tools/powershell_tool.h"
#include "tools/workspace_file.h"
#include "common/text_encoding.h"
#include <nlohmann/json.hpp>
#include "tools/mcp_client.h"
#include "common/tool_format.h"

namespace chat {
namespace {
void Redact(std::wstring& value,const std::wstring& key) {
    if(key.empty())return;
    size_t position=0;
    while((position=value.find(key,position))!=value.npos){value.replace(position,key.size(),L"[redacted]");position+=10;}
}
std::wstring McpDisplay(const nlohmann::json& result) {
    std::wstring text;
    if(result.contains("content")&&result["content"].is_array())for(const auto& item:result["content"]) {
        if(!item.is_object())continue;
        if(item.contains("text")&&item["text"].is_string())text+=ToolOutput(Wide(item["text"].get<std::string>()))+L"\n";
        else if(item.contains("resource")&&item["resource"].is_object()&&item["resource"].contains("text")&&item["resource"]["text"].is_string())text+=ToolOutput(Wide(item["resource"]["text"].get<std::string>()))+L"\n";
        else if(item.contains("uri")&&item["uri"].is_string())text+=Wide(item["uri"].get<std::string>())+L"\n";
        else if(item.contains("note")&&item["note"].is_string())text+=Wide(item["note"].get<std::string>())+L"\n";
    }
    if(result.contains("structuredContent")) {
        bool duplicate=false;
        if(result.contains("content")&&result["content"].is_array())for(const auto& item:result["content"])
            if(item.is_object()&&item.contains("text")&&item["text"].is_string()) {
                auto parsed=nlohmann::json::parse(item["text"].get<std::string>(),nullptr,false);
                if(!parsed.is_discarded()&&parsed==result["structuredContent"])duplicate=true;
            }
        if(!duplicate)text+=ToolOutput(Wide(result["structuredContent"].dump(2)))+L"\n";
    }
    if(text.empty())text=ToolOutput(Wide(result.dump(2)));
    return text;
}
}
AgentResult RunAgent(const Config& config,std::vector<Message> history,const std::filesystem::path& directory,
    const Cancellation& cancel,const Endpoint& endpoint,const OnAgentUpdate& onUpdate,const std::filesystem::path& workspace) {
    ValidateConfig(config);
    AgentResult result;int totalTools=0;
    CallMetrics metrics;metrics.model=Wide(config.model);auto started=GetTickCount64();
    auto key=Wide(config.key);
    auto emit=[&](UpdateKind kind,std::wstring text,std::wstring summary={},CallMetrics usage={}){
        if(onUpdate&&!cancel.IsCancelled()){
            Redact(text,key);Redact(summary,key);
            onUpdate({kind,std::move(text),std::move(summary),std::move(usage)});
        }
    };
    auto status=[&](const std::wstring& state){auto current=metrics;current.elapsedMs=GetTickCount64()-started;emit(UpdateKind::Status,CallActivity(current,state));};
    std::unique_ptr<McpClient> mcp;
    Config requestConfig=config;
    requestConfig.workspaceFilesAvailable=!workspace.empty();
    if(!config.watchMode&&config.toolAccess.workspaceFiles&&requestConfig.workspaceFilesAvailable)
        requestConfig.systemPrompt+="\nUse workspace_file for direct reads, writes, and deletes in this chat's workspace. Pass paths relative to the workspace root. When mentioning created files, use Markdown links with workspace-relative destinations, for example [report.md](<reports/report.md>).";
    const auto& workingDirectory=workspace.empty()?directory:workspace;
    if(!config.watchMode&&config.toolAccess.mcp)try {
        mcp=std::make_unique<McpClient>(LoadMcpConfig(directory),workingDirectory,cancel,[&](const std::wstring& text){emit(UpdateKind::Diagnostic,text);});
        requestConfig.extraTools=mcp->Definitions();
    }catch(const std::exception& error){emit(UpdateKind::Diagnostic,Wide(error.what()),L"MCP setup failed");}
    for(int round=0;config.watchMode||round<config.maxModelTurns;++round) {
        if(cancel.IsCancelled()){result.reply.cancelled=true;break;}
        bool lastTurn=!config.watchMode&&round==config.maxModelTurns-1;
        auto modelLabel=L"LLM call "+std::to_wstring(round+1);
        emit(UpdateKind::StepStart,L"Model: "+metrics.model,modelLabel+L" \u00b7 Waiting for response \u00b7 tokens pending");
        auto active=metrics;++active.calls;active.elapsedMs=GetTickCount64()-started;emit(UpdateKind::Status,CallActivity(active,L"Waiting for response"));
        bool firstDelta=true;auto callStarted=GetTickCount64();
        auto reply=Complete(requestConfig,history,cancel,endpoint,[&](const std::wstring& delta){
            if(firstDelta){firstDelta=false;active.llmMs=metrics.llmMs+GetTickCount64()-callStarted;active.elapsedMs=GetTickCount64()-started;emit(UpdateKind::Status,CallActivity(active,L"Streaming"));}
            emit(UpdateKind::Delta,delta);
        });
        metrics.Add(reply.metrics);status(reply.ok?L"Response received":L"Failed");
        Redact(reply.text,key);
        reply.metrics.model=metrics.model;
        reply.metrics.elapsedMs=GetTickCount64()-callStarted;
        std::wstring modelOutcome=reply.ok?L"":L"Failed";
        auto detail=CallActivity(reply.metrics,modelOutcome);
        if(!reply.ok)detail+=L"\n\n"+reply.text;
        emit(UpdateKind::ModelEnd,std::move(detail),modelLabel+(reply.ok?L"":L" \u00b7 Failed")+L" \u00b7 "+TotalTokens(reply.metrics),reply.metrics);
        if(!reply.ok){result.reply=std::move(reply);break;}
        Message assistant{L"assistant",reply.text};assistant.toolCalls=reply.toolCalls;
        history.push_back(std::move(assistant));
        if(reply.toolCalls.empty()){result.reply=std::move(reply);break;}
        // Close commentary before displaying tool activity and the next model turn.
        emit(UpdateKind::SegmentEnd,reply.text);
        std::vector<Attachment> screenshots;
        for(auto& call:reply.toolCalls) {
            if(cancel.IsCancelled()){result.reply.cancelled=true;break;}
            nlohmann::json output;
            std::wstring label=call.name=="powershell"?L"PowerShell":call.name=="computer"?L"Computer":L"Tool \u00b7 "+Wide(call.name);
            if(call.name=="workspace_file")label=L"Workspace file";
            if(mcp&&mcp->HasTool(call.name))label=L"MCP \u00b7 "+Wide(mcp->Label(call.name));
            emit(UpdateKind::StepStart,L"Arguments\n\n"+ToolOutput(Wide(call.arguments)),label+L" \u00b7 Running \u00b7 0 tokens");
            std::wstring display,outcome;
            const bool canRun=!lastTurn&&totalTools<config.maxToolCalls;
            if(config.watchMode&&canRun)++totalTools;
            if(!canRun) {
                output={{"error",config.watchMode?"This action was deferred to the next Watch cycle.":"Agent step limit reached; this command was not run."}};
            } else if(config.watchMode&&call.name!="computer") {
                output={{"error","Watch mode only supports the computer tool."}};
            } else if((call.name=="computer"&&!config.toolAccess.computer)||(call.name=="powershell"&&!config.toolAccess.powershell)||
                (!config.toolAccess.mcp&&call.name.rfind("mcp_",0)==0)) {
                ++totalTools;
                output={{"error","This tool is disabled in Settings > Tool Access."}};
            } else if(call.name=="workspace_file") {
                ++totalTools;
                if(!config.toolAccess.workspaceFiles||!requestConfig.workspaceFilesAvailable)
                    output={{"error","Workspace file access is disabled or there is no active workspace."}};
                else output=RunWorkspaceFile(workspace,nlohmann::json::parse(call.arguments,nullptr,false));
                auto text=Wide(output.dump());Redact(text,key);output=nlohmann::json::parse(Utf8(text));
            } else if(mcp&&mcp->HasTool(call.name)) {
                auto args=nlohmann::json::parse(call.arguments,nullptr,false);
                if(!args.is_object())output={{"error","MCP tool arguments must be a JSON object."}};
                else {
                    ++totalTools;status(label+L" running");
                    output=mcp->Call(call.name,args);
                    if(cancel.IsCancelled()){result.reply.cancelled=true;break;}
                    auto text=Wide(output.dump());Redact(text,key);output=nlohmann::json::parse(Utf8(text));
                    display=McpDisplay(output);
                }
            } else if(call.name=="computer") {
                if(!config.watchMode)++totalTools;
                auto args=nlohmann::json::parse(call.arguments,nullptr,false);
                status(L"Computer running");
                auto computer=RunComputer(args,cancel);
                output=std::move(computer.output);
                if(!computer.screenshot.data.empty())screenshots.push_back(std::move(computer.screenshot));
            } else if(call.name!="powershell") {
                output={{"error","Unknown tool. Use one of the tools listed in this request."}};
            } else {
                auto args=nlohmann::json::parse(call.arguments,nullptr,false);
                bool valid=args.is_object()&&args.contains("command")&&args["command"].is_string();
                if(valid)for(auto& item:args.items())if(item.key()!="command"&&item.key()!="timeout_seconds")valid=false;
                if(valid&&args.contains("timeout_seconds")&&!args["timeout_seconds"].is_number_integer())valid=false;
                int timeout=valid?args.value("timeout_seconds",30):0;
                if(!valid||timeout<1||timeout>120) {
                    output={{"error","Invalid arguments: command must be a string and timeout_seconds an integer from 1 to 120."}};
                } else {
                    ++totalTools;
                    auto command=Wide(args["command"].get<std::string>());
                    status(L"PowerShell running \u00b7 Command "+std::to_wstring(totalTools));
                    auto tool=RunPowerShell(command,workingDirectory,cancel,static_cast<unsigned>(timeout));
                    if(tool.cancelled){result.reply.cancelled=true;break;}
                    Redact(tool.output,key);
                    output={{"output",Utf8(tool.output)},{"exit_code",tool.exitCode},{"timed_out",tool.timedOut},{"truncated",tool.truncated}};
                    display=tool.output;
                    if(tool.truncated)display+=L"\n[output truncated]";
                    if(display.empty())display=L"(no output)";
                    display=ToolOutput(display);
                    outcome=tool.timedOut?L"Timed out":L"Exit "+std::to_wstring(tool.exitCode);
                }
            }
            if(display.empty())display=ToolOutput(Wide(output.dump()));
            if(outcome.empty()&&(output.contains("error")||(output.contains("isError")&&output["isError"]==true)))outcome=L"Failed";
            emit(UpdateKind::Tool,L"Result\n\n"+display,label+(outcome.empty()?L"":L" \u00b7 "+outcome)+L" \u00b7 0 tokens");
            Message toolMessage{L"tool",Wide(output.dump())};toolMessage.toolCallId=call.id;
            history.push_back(std::move(toolMessage));
        }
        if(!screenshots.empty()) {
            // Images follow all matching tool results for Chat Completions compatibility.
            for(auto& message:history)message.attachments.erase(std::remove_if(message.attachments.begin(),message.attachments.end(),[](const Attachment& a){return a.name==L"Desktop screenshot";}),message.attachments.end());
            Message image{L"user",L"Computer screenshot from the preceding tool call. Use the tool's desktop bounds for coordinates."};
            image.attachments=std::move(screenshots);history.push_back(std::move(image));
        }
        if(result.reply.cancelled)break;
        if(lastTurn||totalTools>=config.maxToolCalls) {
            if(config.watchMode) {
                result.reply.ok=true;
                result.reply.text=L"Continuing after the next screenshot.";
            }else result.reply.text=L"Stopped at the agent step limit. Send a follow-up to continue.";
            break;
        }
    }
    metrics.elapsedMs=GetTickCount64()-started;result.reply.metrics=metrics;
    result.history=std::move(history);return result;
}
}
