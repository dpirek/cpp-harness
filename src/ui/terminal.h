#pragma once
#include <windows.h>
#include <filesystem>
#include <vector>

namespace chat {
HWND CreateTerminalView(HWND parent,HINSTANCE instance);
void OpenTerminalSession(HWND view,const std::filesystem::path& directory);
void InsertTerminalPaths(HWND view,const std::vector<std::filesystem::path>& paths);
}
