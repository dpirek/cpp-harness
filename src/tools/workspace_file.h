#pragma once
#include <filesystem>
#include <nlohmann/json.hpp>

namespace chat {
nlohmann::json WorkspaceFileDefinition();
bool IsWorkspaceFile(const std::filesystem::path& workspace,const std::wstring& relativePath);
nlohmann::json RunWorkspaceFile(const std::filesystem::path& workspace,const nlohmann::json& arguments);
}
