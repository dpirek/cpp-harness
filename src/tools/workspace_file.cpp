#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "tools/workspace_file.h"
#include "common/attachments.h"
#include <winternl.h>
#include <wincrypt.h>
#include <objbase.h>
#include <cstddef>
#include <cstring>
#include <string_view>
#include <utility>
#pragma comment(lib,"crypt32.lib")
#pragma comment(lib,"ole32.lib")

namespace chat {
namespace {
using Json=nlohmann::json;
constexpr DWORD FileLimit=256*1024;
struct Handle {
    HANDLE value=nullptr;
    explicit Handle(HANDLE handle=nullptr):value(handle==INVALID_HANDLE_VALUE?nullptr:handle){}
    Handle(Handle&& other)noexcept:value(std::exchange(other.value,nullptr)){}
    Handle(const Handle&)=delete;
    ~Handle(){Close();}
    void Close(){if(value)CloseHandle(std::exchange(value,nullptr));}
};
void Require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
bool EqualName(const std::wstring& a,const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
void ValidateName(const std::wstring& name) {
    Require(!name.empty()&&name.size()<=255&&name!=L"."&&name!=L".."&&
        name.back()!=L'.'&&name.back()!=L' '&&name.find_first_of(L"\\/:*?\"<>|")==name.npos&&
        std::none_of(name.begin(),name.end(),[](wchar_t ch){return ch<32;}),
        "Use a workspace-relative path without traversal, device names, or alternate streams.");
    auto device=name.substr(0,name.find(L'.'));
    while(!device.empty()&&device.back()==L' ')device.pop_back();
    for(auto reserved:{L"CON",L"PRN",L"AUX",L"NUL",L"CONIN$",L"CONOUT$"})
        Require(!EqualName(device,reserved),"Reserved device names are not allowed.");
    if(device.size()==4&&(EqualName(device.substr(0,3),L"COM")||EqualName(device.substr(0,3),L"LPT")))
        Require(std::wstring_view(L"0123456789\u00b9\u00b2\u00b3").find(device.back())==std::wstring_view::npos,
            "Reserved device names are not allowed.");
}
std::vector<std::wstring> SplitPath(const std::wstring& path) {
    Require(!path.empty()&&path.size()<=32760,"Enter a workspace-relative file path.");
    std::vector<std::wstring> names;
    for(size_t start=0;;) {
        auto end=path.find_first_of(L"/\\",start);
        auto name=path.substr(start,end==path.npos?end:end-start);
        if(!(start==0&&name==L"."&&end!=path.npos)){ValidateName(name);names.push_back(std::move(name));}
        if(end==path.npos)break;
        start=end+1;
    }
    return names;
}
Handle OpenRelative(HANDLE folder,const std::wstring& name,ACCESS_MASK access,ULONG disposition,bool directory,
    bool allowMissing=false,ULONG share=FILE_SHARE_READ|FILE_SHARE_WRITE) {
    using OpenFn=decltype(&NtCreateFile);
    static auto open=reinterpret_cast<OpenFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtCreateFile"));
    Require(open!=nullptr,"Workspace file access is unavailable.");
    UNICODE_STRING relative{static_cast<USHORT>(name.size()*sizeof(wchar_t)),
        static_cast<USHORT>(name.size()*sizeof(wchar_t)),const_cast<wchar_t*>(name.c_str())};
    OBJECT_ATTRIBUTES attributes{};
    InitializeObjectAttributes(&attributes,&relative,OBJ_CASE_INSENSITIVE|OBJ_DONT_REPARSE,folder,nullptr);
    IO_STATUS_BLOCK io{};
    HANDLE handle=nullptr;
    constexpr ULONG synchronous=0x20,openReparsePoint=0x00200000,directoryFile=1,nonDirectoryFile=0x40;
    auto status=open(&handle,access|FILE_READ_ATTRIBUTES|SYNCHRONIZE,&attributes,&io,nullptr,FILE_ATTRIBUTE_NORMAL,
        share,disposition,synchronous|openReparsePoint|(directory?directoryFile:nonDirectoryFile),nullptr,0);
    if(allowMissing&&static_cast<ULONG>(status)==0xc0000034UL)return Handle{};
    Require(status>=0&&handle,"Could not open the workspace item.");
    return Handle(handle);
}
void Inspect(const Handle& file,bool directory) {
    BY_HANDLE_FILE_INFORMATION info{};
    Require(GetFileType(file.value)==FILE_TYPE_DISK&&GetFileInformationByHandle(file.value,&info),
        "Could not verify the workspace item.");
    Require(!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),"Workspace links and reparse points are not allowed.");
    Require(((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0)==directory,"Expected a regular workspace file.");
    if(!directory)Require(info.nNumberOfLinks==1,"Files with hard links are not allowed.");
}
std::vector<Handle> OpenWorkspaceParents(const std::filesystem::path& workspace,const std::vector<std::wstring>& path) {
    Require(workspace.is_absolute(),"No active workspace is available.");
    auto root=workspace.root_path();
    Handle volume(CreateFileW(root.c_str(),FILE_TRAVERSE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
        OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    Require(volume.value!=nullptr,"Could not open the workspace volume.");
    Inspect(volume,true);
    std::vector<Handle> parents;
    parents.push_back(std::move(volume));
    auto append=[&](const std::wstring& name) {
        ValidateName(name);
        auto directory=OpenRelative(parents.back().value,name,FILE_TRAVERSE,FILE_OPEN,true);
        Inspect(directory,true);parents.push_back(std::move(directory));
    };
    for(const auto& component:workspace.lexically_normal().relative_path())if(!component.empty())append(component.native());
    for(size_t i=0;i+1<path.size();++i)append(path[i]);
    return parents;
}
std::string ReadFileBytes(HANDLE file) {
    LARGE_INTEGER size{};
    Require(GetFileSizeEx(file,&size)&&size.QuadPart>=0&&size.QuadPart<=FileLimit,"Files must be 256 KiB or smaller to read.");
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read=0;
    Require(bytes.empty()||(ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)&&read==bytes.size()),
        "Could not read the complete file.");
    char extra;Require(ReadFile(file,&extra,1,&read,nullptr)&&!read,"File changed during read.");
    return bytes;
}
std::string DecodeContent(const std::string& content,const std::string& encoding) {
    if(encoding=="utf8") {
        Require(content.size()<=FileLimit,"File content exceeds 256 KiB.");return content;
    }
    if(content.empty())return {};
    Require(content.size()<=((FileLimit+2)/3)*4,"File content exceeds 256 KiB.");
    DWORD count=0;
    constexpr DWORD flags=CRYPT_STRING_BASE64|CRYPT_STRING_STRICT;
    Require(CryptStringToBinaryA(content.data(),static_cast<DWORD>(content.size()),flags,nullptr,&count,nullptr,nullptr)&&count<=FileLimit,
        "Invalid Base64 or file content exceeds 256 KiB.");
    std::string bytes(count,'\0');
    Require(CryptStringToBinaryA(content.data(),static_cast<DWORD>(content.size()),flags,
        reinterpret_cast<BYTE*>(bytes.data()),&count,nullptr,nullptr)!=FALSE,"Invalid Base64 content.");
    return bytes;
}
void WriteWorkspaceFile(HANDLE folder,const std::wstring& name,const std::string& bytes) {
    auto previous=OpenRelative(folder,name,0,FILE_OPEN,false,true,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE);
    if(previous.value)Inspect(previous,false);
    GUID id{};wchar_t suffix[40]{};
    Require(SUCCEEDED(CoCreateGuid(&id))&&StringFromGUID2(id,suffix,40)>0,"Could not create a temporary file name.");
    auto tempName=L".harness-write-"+std::wstring(suffix);
    auto temp=OpenRelative(folder,tempName,FILE_WRITE_DATA|DELETE,FILE_CREATE,false,false,0);
    try {
        DWORD written=0;
        Require(WriteFile(temp.value,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)&&
            written==bytes.size()&&FlushFileBuffers(temp.value),"Could not write workspace file contents.");
        const auto nameSize=static_cast<DWORD>(name.size()*sizeof(wchar_t));
        std::vector<unsigned char> buffer(sizeof(FILE_RENAME_INFO)+nameSize+sizeof(wchar_t));
        auto rename=reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
        rename->ReplaceIfExists=previous.value!=nullptr;
        rename->RootDirectory=folder;
        rename->FileNameLength=nameSize;
        memcpy(rename->FileName,name.c_str(),nameSize);
        previous.Close();
        using RenameFn=NTSTATUS (NTAPI*)(HANDLE,PIO_STATUS_BLOCK,PVOID,ULONG,FILE_INFORMATION_CLASS);
        static auto setInfo=reinterpret_cast<RenameFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtSetInformationFile"));
        constexpr auto renameInformation=static_cast<FILE_INFORMATION_CLASS>(10); // FileRenameInformation
        IO_STATUS_BLOCK io{};
        if(!setInfo)throw std::runtime_error("Workspace file rename is unavailable.");
        auto status=setInfo(temp.value,&io,rename,static_cast<ULONG>(buffer.size()),renameInformation);
        if(status<0)throw std::runtime_error("Could not replace the workspace file (status "+std::to_string(static_cast<ULONG>(status))+").");
    }catch(...) {
        FILE_DISPOSITION_INFO remove{TRUE};
        SetFileInformationByHandle(temp.value,FileDispositionInfo,&remove,sizeof(remove));
        throw;
    }
}
}

bool IsWorkspaceFile(const std::filesystem::path& workspace,const std::wstring& relativePath) {
    if(workspace.empty())return false;
    try {
        auto parts=SplitPath(relativePath);
        auto parents=OpenWorkspaceParents(workspace,parts);
        auto file=OpenRelative(parents.back().value,parts.back(),0,FILE_OPEN,false);
        Inspect(file,false);
        return true;
    }catch(const std::runtime_error&){return false;}
}

nlohmann::json WorkspaceFileDefinition() {
    return Json::parse(R"json({
        "type":"function","function":{"name":"workspace_file",
        "description":"Read, write (create or replace), or delete a file in the current chat workspace. Use workspace-relative paths to regular files; existing parent directories are required. Reads and writes support up to 256 KiB. Specify base64 for binary files.",
        "parameters":{"type":"object","properties":{
            "operation":{"type":"string","enum":["read","write","delete"]},
            "path":{"type":"string","description":"File path relative to the workspace root."},
            "content":{"type":"string","description":"Required for write. The complete new file contents."},
            "encoding":{"type":"string","enum":["utf8","base64"],"description":"Read or write encoding. Defaults to utf8."}
        },"required":["operation","path"],"additionalProperties":false}}})json");
}
nlohmann::json RunWorkspaceFile(const std::filesystem::path& workspace,const nlohmann::json& arguments) {
    try {
        Require(arguments.is_object()&&arguments.contains("operation")&&arguments["operation"].is_string()&&
            arguments.contains("path")&&arguments["path"].is_string(),"Expected operation and a workspace-relative path.");
        for(const auto& field:arguments.items())Require(field.key()=="operation"||field.key()=="path"||
            field.key()=="content"||field.key()=="encoding","Unknown workspace file argument.");
        auto operation=arguments["operation"].get<std::string>();
        Require(operation=="read"||operation=="write"||operation=="delete","Operation must be read, write, or delete.");
        Require((operation=="write")==arguments.contains("content")&&
            (!arguments.contains("content")||arguments["content"].is_string()),"Only write requires a string content argument.");
        Require(!arguments.contains("encoding")||(operation!="delete"&&arguments["encoding"].is_string()),
            "Encoding is only supported for read and write.");
        auto encoding=arguments.value("encoding",std::string("utf8"));
        Require(encoding=="utf8"||encoding=="base64","Encoding must be utf8 or base64.");
        auto path=arguments["path"].get<std::string>();
        auto parts=SplitPath(Wide(path));
        auto parents=OpenWorkspaceParents(workspace,parts);
        auto folder=parents.back().value;
        if(operation=="write") {
            auto bytes=DecodeContent(arguments["content"].get<std::string>(),encoding);
            WriteWorkspaceFile(folder,parts.back(),bytes);
            return {{"path",path},{"bytes",bytes.size()},{"written",true}};
        }
        const bool read=operation=="read";
        auto file=OpenRelative(folder,parts.back(),read?FILE_READ_DATA:DELETE,FILE_OPEN,false,false,FILE_SHARE_READ);
        Inspect(file,false);
        if(!read) {
            FILE_DISPOSITION_INFO remove{TRUE};
            Require(SetFileInformationByHandle(file.value,FileDispositionInfo,&remove,sizeof(remove))!=FALSE,
                "Could not delete the workspace file.");
            return {{"path",path},{"deleted",true}};
        }
        auto bytes=ReadFileBytes(file.value);
        auto size=bytes.size();
        if(encoding=="base64")bytes=AttachmentBase64(bytes);
        else try{Wide(bytes);}catch(...){throw std::runtime_error("File is not UTF-8. Read it with base64 encoding.");}
        return {{"path",path},{"encoding",encoding},{"bytes",size},{"content",std::move(bytes)}};
    }catch(const std::exception& error){return {{"error",error.what()}};}
}
}
