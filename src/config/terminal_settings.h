#pragma once
#include "common/text_encoding.h"
#include <filesystem>
#include <fstream>
#include <map>
#include <vector>
#include <nlohmann/json.hpp>

namespace chat {
struct EnvironmentNameLess {
    bool operator()(const std::wstring& a,const std::wstring& b) const {
        return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;
    }
};
using TerminalEnvironment=std::map<std::wstring,std::wstring,EnvironmentNameLess>;
inline TerminalEnvironment ParseTerminalEnvironment(const std::wstring& text) {
    TerminalEnvironment result;
    size_t start=0,line=0;
    while(start<text.size()) {
        ++line;
        auto end=text.find_first_of(L"\r\n",start);
        if(end==text.npos)end=text.size();
        auto entry=text.substr(start,end-start);
        start=end+(end<text.size()&&text.compare(end,2,L"\r\n")==0?2:1);
        auto first=entry.find_first_not_of(L" \t");
        if(first==entry.npos)continue;
        auto equals=entry.find(L'=');
        auto last=equals==entry.npos?entry.npos:entry.find_last_not_of(L" \t",equals?equals-1:0);
        auto error=[&](const char* detail){throw std::runtime_error("Terminal environment, line "+std::to_string(line)+": "+detail);};
        if(equals==entry.npos||equals<=first||last==entry.npos||entry.find(L'\0')!=entry.npos)error("Use NAME=value.");
        auto name=entry.substr(first,last-first+1);
        if(name.find_first_of(L" \t")!=name.npos)error("Variable names cannot contain spaces.");
        if(!result.emplace(std::move(name),entry.substr(equals+1)).second)error("Variable name is already defined.");
    }
    return result;
}
constexpr int DefaultTerminalFontSize=14,MinTerminalFontSize=8,MaxTerminalFontSize=32;
struct TerminalSettings {
    std::wstring environment;
    int fontSize=DefaultTerminalFontSize;
};
inline TerminalSettings LoadTerminalSettings(const std::filesystem::path& directory) {
    auto path=directory/L"terminal-settings.json";
    if(!std::filesystem::exists(path))return {};
    if(std::filesystem::file_size(path)>1024*1024)throw std::runtime_error("Terminal settings file is too large.");
    std::ifstream file(path,std::ios::binary);
    auto data=nlohmann::json::parse(file);
    TerminalSettings settings{Wide(data.at("environment").get<std::string>())};
    auto size=data.find("font_size");
    if(size!=data.end()&&size->is_number_integer()&&*size>=MinTerminalFontSize&&*size<=MaxTerminalFontSize)
        settings.fontSize=size->get<int>();
    return settings;
}
inline void SaveTerminalSettings(const std::filesystem::path& directory,const TerminalSettings& settings) {
    auto temporary=directory/L"terminal-settings.json.tmp",destination=directory/L"terminal-settings.json";
    auto data=nlohmann::json{{"environment",Utf8(settings.environment)},{"font_size",settings.fontSize}}.dump(2);
    {std::ofstream file(temporary,std::ios::binary|std::ios::trunc);file<<data;file.flush();
        if(!file)throw std::runtime_error("Could not save terminal settings.");}
    if(!MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Could not replace terminal settings.");
}
inline std::vector<wchar_t> TerminalEnvironmentBlock(TerminalEnvironment overrides) {
    auto raw=GetEnvironmentStringsW();
    if(!raw)throw std::runtime_error("Could not read the terminal environment.");
    struct Environment {wchar_t* value;~Environment(){FreeEnvironmentStringsW(value);}} guard{raw};
    TerminalEnvironment inherited;
    for(auto entry=raw;*entry;entry+=wcslen(entry)+1) {
        auto equals=wcschr(entry+(*entry==L'='?1:0),L'=');
        if(equals)inherited.emplace(std::wstring(entry,equals),equals+1);
    }
    for(auto& pair:overrides)inherited.insert_or_assign(pair.first,std::move(pair.second));
    std::vector<wchar_t> block;
    for(const auto& [name,value]:inherited) {
        block.insert(block.end(),name.begin(),name.end());block.push_back(L'=');
        block.insert(block.end(),value.begin(),value.end());block.push_back(L'\0');
    }
    if(block.empty())block.push_back(L'\0');
    block.push_back(L'\0');return block;
}
}
