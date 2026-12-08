#pragma once
#include <windows.h>
#include <filesystem>
#include <vector>

namespace chat {
HWND CreateTerminalView(HWND parent,HINSTANCE instance);
void OpenTerminalSession(HWND view,const std::filesystem::path& directory,const std::filesystem::path& settingsDirectory);
void SetTerminalFontSize(HWND view,int size);
void InsertTerminalPaths(HWND view,const std::vector<std::filesystem::path>& paths);
}
