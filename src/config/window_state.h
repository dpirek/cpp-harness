#pragma once
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <optional>
#include <algorithm>
#include <set>
#include <nlohmann/json.hpp>

namespace chat {
struct WorkspaceView {
    bool visible=false;
    int width=252;
    std::filesystem::path root;
    std::set<std::filesystem::path> expanded;
};
struct WindowState {
    RECT normal;
    bool maximized=false;
    bool sidebarExpanded=true;
    int settingsTab=105;
    WorkspaceView workspace;
};
inline RECT VisibleWindowRect(RECT rect,UINT dpi=96) {
    MONITORINFO monitor{sizeof(monitor)};
    if(!GetMonitorInfoW(MonitorFromRect(&rect,MONITOR_DEFAULTTONEAREST),&monitor))return rect;
    auto work=monitor.rcWork;
    LONG width=std::clamp(rect.right-rect.left,std::min<LONG>(MulDiv(360,dpi,96),work.right-work.left),work.right-work.left);
    LONG height=std::clamp(rect.bottom-rect.top,std::min<LONG>(MulDiv(540,dpi,96),work.bottom-work.top),work.bottom-work.top);
    rect.left=std::clamp(rect.left,work.left,work.right-width);rect.top=std::clamp(rect.top,work.top,work.bottom-height);
    rect.right=rect.left+width;rect.bottom=rect.top+height;return rect;
}
inline std::optional<WindowState> LoadWindowState(const std::filesystem::path& directory) {
    try {
        auto path=directory/L"window-state.json";
        if(!std::filesystem::exists(path)||std::filesystem::file_size(path)>4*1024*1024)return {};
        std::ifstream file(path,std::ios::binary);auto json=nlohmann::json::parse(file);
        if(json.at("version")!=1)return {};
        auto coordinate=[&](const char* name){const auto& value=json.at(name);if(!value.is_number_integer()||value < -1000000||value > 1000000)throw std::runtime_error("Invalid window bounds.");return value.get<LONG>();};
        RECT rect{coordinate("left"),coordinate("top"),coordinate("right"),coordinate("bottom")};
        if(rect.right<=rect.left||rect.bottom<=rect.top)return {};
        WindowState state{rect,json.at("maximized").get<bool>(),json.value("sidebar_expanded",true),json.value("settings_tab",105)};
        const auto workspace=json.find("workspace_view");
        if(workspace!=json.end()&&workspace->is_object()) {
            const auto visible=workspace->find("visible");
            if(visible!=workspace->end()&&visible->is_boolean())state.workspace.visible=visible->get<bool>();
            const auto width=workspace->find("width");
            if(width!=workspace->end()&&width->is_number_integer()&&*width>=180&&*width<=640)
                state.workspace.width=width->get<int>();
            const auto root=workspace->find("root");
            if(root!=workspace->end()&&root->is_string())
                state.workspace.root=std::filesystem::u8path(root->get<std::string>());
            const auto expanded=workspace->find("expanded");
            if(expanded!=workspace->end()&&expanded->is_array())
                for(const auto& entry:*expanded)if(entry.is_string())
                    state.workspace.expanded.insert(std::filesystem::u8path(entry.get<std::string>()));
        }
        return state;
    }catch(...){return {};}
}
inline void SaveWindowState(const std::filesystem::path& directory,HWND window,bool sidebarExpanded,int settingsTab,const WorkspaceView& workspace) {
    WINDOWPLACEMENT placement{sizeof(placement)};
    if(!GetWindowPlacement(window,&placement))throw std::runtime_error("Could not read window position.");
    const bool minimized=IsIconic(window)!=FALSE,zoomed=IsZoomed(window)!=FALSE;
    RECT rect{};
    if(!minimized&&!zoomed) {
        if(!GetWindowRect(window,&rect))throw std::runtime_error("Could not read window bounds.");
    }else {
        rect=placement.rcNormalPosition;
        // WINDOWPLACEMENT uses workspace coordinates; persist screen coordinates.
        MONITORINFO monitor{sizeof(monitor)};
        if(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor))
            OffsetRect(&rect,monitor.rcWork.left-monitor.rcMonitor.left,monitor.rcWork.top-monitor.rcMonitor.top);
    }
    bool maximized=zoomed||(minimized&&(placement.flags&WPF_RESTORETOMAXIMIZED));
    auto json=nlohmann::json{{"version",1},{"left",rect.left},{"top",rect.top},{"right",rect.right},{"bottom",rect.bottom},{"maximized",maximized},
        {"sidebar_expanded",sidebarExpanded},{"settings_tab",settingsTab}};
    auto expanded=nlohmann::json::array();
    for(const auto& path:workspace.expanded)expanded.push_back(path.u8string());
    json["workspace_view"]={{"visible",workspace.visible},{"width",workspace.width},{"root",workspace.root.u8string()},{"expanded",std::move(expanded)}};
    auto temporary=directory/L"window-state.json.tmp",destination=directory/L"window-state.json";
    {std::ofstream file(temporary,std::ios::binary|std::ios::trunc);file<<json.dump(2);file.flush();if(!file)throw std::runtime_error("Could not save window position.");}
    if(!MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Could not replace window position settings.");
}
}
