#pragma once
#include "client/chat_client.h"

namespace chat {
enum class UpdateKind { Delta, Status, SegmentEnd, StepStart, ModelEnd, Tool, Diagnostic };
struct AgentUpdate { UpdateKind kind; std::wstring text, summary; CallMetrics metrics; };
struct AgentResult { Reply reply; std::vector<Message> history; };
using OnAgentUpdate = std::function<void(AgentUpdate)>;
AgentResult RunAgent(const Config& config, std::vector<Message> history,
    const std::filesystem::path& directory, const Cancellation& cancel,
    const Endpoint& endpoint = {}, const OnAgentUpdate& onUpdate = {}, const std::filesystem::path& workspace = {});
}
