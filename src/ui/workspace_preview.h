#pragma once
#include "common/text_encoding.h"
#include "ui/code_format.h"
#include "ui/markdown.h"
#include <filesystem>
#include <fstream>

namespace chat {
inline std::wstring PreviewLanguage(const std::wstring& extension) {
    if(extension==L".c")return L"c";
    if(extension==L".cpp"||extension==L".cc"||extension==L".cxx"||
        extension==L".h"||extension==L".hpp"||extension==L".hh"||extension==L".hxx")return L"cpp";
    if(extension==L".jsx"||extension==L".mjs"||extension==L".cjs")return L"js";
    if(extension==L".tsx")return L"ts";
    if(extension==L".psm1"||extension==L".psd1")return L"ps1";
    if(extension==L".svg"||extension==L".xhtml")return L"xml";
    if(extension==L".htm")return L"html";
    if(extension==L".rs")return L"rust";
    if(std::wstring_view(L" .cs .js .ts .java .go .py .sh .bash .zsh .json .jsonc .html .xml .css .ps1 ")
        .find(L" "+extension+L" ")!=std::wstring_view::npos)return extension.substr(1);
    return {};
}

constexpr size_t WorkspaceTextLimit=512*1024;
enum class WorkspaceEncoding { Utf8, Utf8Bom, Utf16LE, Utf16BE };
struct WorkspaceText {
    std::wstring text;
    std::string bytes;
    WorkspaceEncoding encoding=WorkspaceEncoding::Utf8;
    std::wstring newline=L"\n";
};
inline std::string ReadWorkspaceBytes(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary);
    if(!input)throw std::runtime_error("Could not open this file.");
    std::string bytes(WorkspaceTextLimit+1,'\0');
    input.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    if(input.bad())throw std::runtime_error("Could not read this file.");
    bytes.resize(static_cast<size_t>(input.gcount()));
    if(bytes.size()>WorkspaceTextLimit)throw std::runtime_error("The editor supports text files up to 512 KiB.");
    return bytes;
}
inline WorkspaceText ReadPreviewText(const std::filesystem::path& path) {
    WorkspaceText file;
    file.bytes=ReadWorkspaceBytes(path);
    const auto& bytes=file.bytes;
    auto& text=file.text;
    const bool little=bytes.compare(0,2,"\xff\xfe")==0,big=bytes.compare(0,2,"\xfe\xff")==0;
    if(little||big) {
        file.encoding=little?WorkspaceEncoding::Utf16LE:WorkspaceEncoding::Utf16BE;
        if(bytes.size()%2!=0)throw std::runtime_error("Invalid UTF-16 text.");
        for(size_t i=2;i<bytes.size();i+=2) {
            auto low=static_cast<unsigned char>(bytes[i+(big?1:0)]);
            auto high=static_cast<unsigned char>(bytes[i+(big?0:1)]);
            text+=static_cast<wchar_t>(low|(high<<8));
        }
    }else {
        if(bytes.compare(0,3,"\xef\xbb\xbf")==0)file.encoding=WorkspaceEncoding::Utf8Bom;
        try {text=Wide(file.encoding==WorkspaceEncoding::Utf8Bom?bytes.substr(3):bytes);}
        catch(const std::runtime_error&) {throw std::runtime_error("Preview is available for UTF-8 or UTF-16 text and supported images.");}
    }
    if(std::any_of(text.begin(),text.end(),[](wchar_t c){return c<32&&c!=L'\r'&&c!=L'\n'&&c!=L'\t';}))
        throw std::runtime_error("This file is not a supported text or image format.");
    if(text.find(L"\r\n")!=text.npos)file.newline=L"\r\n";
    else if(text.find(L'\n')==text.npos&&text.find(L'\r')!=text.npos)file.newline=L"\r";
    return file;
}
inline void SavePreviewText(const std::filesystem::path& path,WorkspaceText& file,const std::wstring& text) {
    if(text.size()>WorkspaceTextLimit)throw std::runtime_error("The editor supports text files up to 512 KiB.");
    std::wstring formatted;
    formatted.reserve(text.size());
    for(wchar_t c:text) {
        if(c==L'\n')formatted+=file.newline;else formatted+=c;
    }
    std::string bytes;
    if(file.encoding==WorkspaceEncoding::Utf16LE||file.encoding==WorkspaceEncoding::Utf16BE) {
        const bool big=file.encoding==WorkspaceEncoding::Utf16BE;
        bytes=big?"\xfe\xff":"\xff\xfe";
        for(wchar_t c:formatted) {
            auto low=static_cast<char>(c&255),high=static_cast<char>(c>>8);
            bytes+=big?high:low;bytes+=big?low:high;
        }
    }else {
        if(file.encoding==WorkspaceEncoding::Utf8Bom)bytes="\xef\xbb\xbf";
        bytes+=Utf8(formatted);
    }
    if(bytes.size()>WorkspaceTextLimit)throw std::runtime_error("The editor supports text files up to 512 KiB.");
    if(bytes!=file.bytes) {
        if(ReadWorkspaceBytes(path)!=file.bytes)throw std::runtime_error("This file changed on disk. Copy your edits before reopening the file.");
        auto temporary=path.parent_path()/(L".workspace-save-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".tmp");
        auto handle=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Could not create a temporary file in this folder.");
        DWORD written=0;
        bool ok=WriteFile(handle,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(handle);
        CloseHandle(handle);
        if(ok&&!ReplaceFileW(path.c_str(),temporary.c_str(),nullptr,0,nullptr,nullptr))
            ok=GetLastError()==ERROR_ACCESS_DENIED&&
                MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
        if(!ok) {
            DeleteFileW(temporary.c_str());
            throw std::runtime_error("Could not save this file.");
        }
        file.bytes=std::move(bytes);
    }
    file.text=text;
}

inline void AppendPreviewText(std::string& rtf,std::wstring_view text) {
    for(wchar_t c:text) {
        if(c==L'\r')continue;
        if(c==L'\n')rtf+="\\par\n";
        else if(c==L'\t')rtf+="\\tab ";
        else if(c>=32&&c<=126) {
            if(c==L'{'||c==L'}'||c==L'\\')rtf+='\\';
            rtf+=static_cast<char>(c);
        }else rtf+="\\u"+std::to_string(static_cast<short>(c))+"?";
    }
}

inline void AppendPreviewCode(std::string& rtf,const std::wstring& text,const std::wstring& language) {
    const auto colors=Highlight(text,language);
    rtf+="{\\f1 ";
    for(size_t start=0;start<colors.size();) {
        size_t end=start+1;
        while(end<colors.size()&&colors[end]==colors[start])++end;
        rtf+="\\cf"+std::to_string(1+static_cast<int>(colors[start]))+" ";
        AppendPreviewText(rtf,std::wstring_view(text).substr(start,end-start));
        start=end;
    }
    rtf+='}';
}

inline std::string WorkspacePreviewRtf(const std::wstring& text,const std::wstring& language,bool markdown) {
    std::string rtf=R"({\rtf1\ansi\deff0{\fonttbl{\f0 Segoe UI;}{\f1 Consolas;}}{\colortbl;\red240\green240\blue240;\red206\green145\blue120;\red106\green153\blue85;\red197\green134\blue192;\red156\green220\blue254;\red86\green156\blue214;\red181\green206\blue168;}\fs23\cf1 )";
    if(!markdown) {
        if(language.empty())AppendPreviewText(rtf,text);
        else AppendPreviewCode(rtf,text,language);
    } else {
        auto appendRuns=[&](const std::vector<MdRun>& runs) {
            for(const auto& run:runs) {
                rtf+="{";
                const auto controls=rtf.size();
                if(run.style&MdBold)rtf+="\\b";
                if(run.style&MdItalic)rtf+="\\i";
                if(run.style&MdStrike)rtf+="\\strike";
                if(run.style&MdCode)rtf+="\\f1";
                if(run.style&MdLink)rtf+="\\ul\\cf5";
                if(rtf.size()!=controls)rtf+=' ';
                AppendPreviewText(rtf,run.text);
                rtf+='}';
            }
        };
        for(const auto& block:ParseMarkdown(text)) {
            rtf+="{\\pard\\sa140 ";
            if(block.kind==MdKind::Heading)rtf+="\\b\\fs"+std::to_string(39-std::clamp(block.heading,1,6)*2)+" ";
            if(block.kind==MdKind::Code)AppendPreviewCode(rtf,block.text,block.language);
            else if(block.kind==MdKind::Rule)rtf+=R"(\brdrb\brdrs\brdrw12 )";
            else if(block.kind==MdKind::Table) {
                for(const auto& row:block.rows) {
                    for(size_t cell=0;cell<row.size();++cell) {
                        if(cell)rtf+=" | ";
                        if(row[cell].header)rtf+="{\\b ";
                        appendRuns(row[cell].runs);
                        if(row[cell].header)rtf+='}';
                    }
                    rtf+="\\line ";
                }
            }else {
                if(block.indent||block.quote)rtf+="\\li"+std::to_string((block.indent+block.quote)*240)+" ";
                if(block.quote)rtf+="\\i ";
                if(!block.marker.empty()){AppendPreviewText(rtf,block.marker);rtf+=' ';}
                appendRuns(block.runs);
            }
            rtf+="\\par}";
        }
    }
    return rtf+'}';
}
}
