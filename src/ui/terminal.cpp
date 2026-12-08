#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "ui/terminal.h"
#include "config/terminal_settings.h"
#include "common/text_encoding.h"
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace chat {
namespace {
constexpr COLORREF Back=RGB(24,24,24), Fore=RGB(224,224,224), Border=RGB(48,48,48);
constexpr UINT_PTR PollTimer=1;
constexpr size_t OutputLimit=1024*1024, InputLimit=64*1024;
struct Handle {
    HANDLE value=nullptr;
    ~Handle(){Close();}
    void Close(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=nullptr;}
};
class Process {
    HPCON console_=nullptr;
    Handle input_,output_,process_;
    std::thread reader_,writer_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::string inputQueue_,outputQueue_;
    bool stopping_=false,ended_=false;
public:
    ~Process(){Stop();}
    void Start(COORD size,const std::filesystem::path& directory,std::vector<wchar_t>& environment) {
        Handle readInput,writeOutput;
        if(!CreatePipe(&readInput.value,&input_.value,nullptr,0)||!CreatePipe(&output_.value,&writeOutput.value,nullptr,0)||
            FAILED(CreatePseudoConsole(size,readInput.value,writeOutput.value,0,&console_)))
            throw std::runtime_error("Could not create the Windows terminal session.");
        readInput.Close();writeOutput.Close();
        reader_=std::thread([this]{
            char data[4096];DWORD count{};
            while(ReadFile(output_.value,data,sizeof(data),&count,nullptr)&&count) {
                std::lock_guard lock(mutex_);
                if(outputQueue_.size()+count>OutputLimit)outputQueue_.erase(0,outputQueue_.size()+count-OutputLimit);
                outputQueue_.append(data,count);
            }
            std::lock_guard lock(mutex_);ended_=true;
        });
        SIZE_T bytes=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        std::vector<unsigned char> attributes(bytes);
        auto list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
        if(!InitializeProcThreadAttributeList(list,1,0,&bytes))throw std::runtime_error("Could not configure the terminal process.");
        struct Attributes {LPPROC_THREAD_ATTRIBUTE_LIST value;~Attributes(){DeleteProcThreadAttributeList(value);}} guard{list};
        if(!UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,console_,sizeof(console_),nullptr,nullptr))
            throw std::runtime_error("Could not attach PowerShell to the terminal.");
        wchar_t system[MAX_PATH]{};
        auto length=GetSystemDirectoryW(system,MAX_PATH);
        if(!length||length>=MAX_PATH)throw std::runtime_error("Could not locate Windows PowerShell.");
        auto shell=std::filesystem::path(system)/L"WindowsPowerShell"/L"v1.0"/L"powershell.exe";
        auto command=L"\""+shell.wstring()+L"\" -NoLogo -NoProfile -NoExit -Command "
            L"\"if (Get-Command Set-PSReadLineOption -ErrorAction SilentlyContinue) "
            L"{ Set-PSReadLineOption -HistorySaveStyle SaveNothing }; "
            L"function global:prompt { "
            L"$location = Get-Location; $path = if ($location.Provider.Name -eq 'FileSystem') { $location.ProviderPath } else { '' }; "
            L"$Host.UI.RawUI.WindowTitle = 'ChatTerminalCwd:' + $path; "
            L"'PS ' + $location + ('>' * ($NestedPromptLevel + 1)) + ' ' }\"";
        STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.lpAttributeList=list;
        PROCESS_INFORMATION info{};
        if(!CreateProcessW(shell.c_str(),command.data(),nullptr,nullptr,FALSE,EXTENDED_STARTUPINFO_PRESENT|CREATE_UNICODE_ENVIRONMENT,
            environment.data(),directory.c_str(),&startup.StartupInfo,&info))
            throw std::runtime_error("Could not start Windows PowerShell in this workspace.");
        process_.value=info.hProcess;CloseHandle(info.hThread);
        writer_=std::thread([this]{
            for(;;) {
                std::string pending;
                {
                    std::unique_lock lock(mutex_);
                    wake_.wait(lock,[&]{return stopping_||!inputQueue_.empty();});
                    if(stopping_)return;
                    pending.swap(inputQueue_);
                }
                DWORD count{};
                if(!WriteFile(input_.value,pending.data(),static_cast<DWORD>(pending.size()),&count,nullptr))return;
            }
        });
    }
    void Stop() {
        {std::lock_guard lock(mutex_);stopping_=true;}
        wake_.notify_all();
        if(writer_.joinable())CancelSynchronousIo(writer_.native_handle());
        // Keep draining output until the pseudoconsole has shut down.
        if(!reader_.joinable())output_.Close();
        if(console_){ClosePseudoConsole(console_);console_=nullptr;}
        if(writer_.joinable())writer_.join();
        if(reader_.joinable())reader_.join();
    }
    void Resize(COORD size){if(console_)ResizePseudoConsole(console_,size);}
    void Feed(std::string bytes) {
        std::lock_guard lock(mutex_);
        if(!stopping_&&!ended_&&inputQueue_.size()+bytes.size()<=InputLimit){inputQueue_+=bytes;wake_.notify_one();}
    }
    std::string Take(bool& exited) {
        std::lock_guard lock(mutex_);
        exited=ended_||(process_.value&&WaitForSingleObject(process_.value,0)==WAIT_OBJECT_0);
        std::string data;data.swap(outputQueue_);return data;
    }
};

struct Cell {wchar_t value=L' ';COLORREF foreground=Fore,background=Back;};
using Row=std::vector<Cell>;
class Screen {
    enum class Parse {Text,Escape,Csi,Osc,OscEscape,Charset};
    Parse parse_=Parse::Text;
    std::wstring sequence_,osc_;
    std::string utf8_;
    COLORREF foreground_=Fore,background_=Back;
    bool reverse_=false,wrap_=false;
    int x_=0,y_=0,savedX_=0,savedY_=0,top_=0,bottom_=23;
    int columns_=80,rows_=24;
    std::vector<Row> screen_=std::vector<Row>(24,Row(80)),normal_;
    std::deque<Row> history_;
    static COLORREF Color(int index) {
        constexpr COLORREF colors[]={RGB(25,25,25),RGB(205,80,80),RGB(100,182,108),RGB(211,177,87),
            RGB(91,146,214),RGB(183,126,201),RGB(101,192,194),RGB(220,220,220),
            RGB(114,114,114),RGB(241,110,110),RGB(138,216,143),RGB(246,215,136),
            RGB(131,178,240),RGB(215,158,232),RGB(153,226,228),RGB(246,246,246)};
        if(index<16)return colors[std::clamp(index,0,15)];
        if(index>=232){int gray=8+10*(std::min(index,255)-232);return RGB(gray,gray,gray);}
        auto component=[](int value){return value?55+40*value:0;};
        index-=16;return RGB(component(index/36),component(index/6%6),component(index%6));
    }
    Cell Blank()const{return {L' ',reverse_?background_:foreground_,reverse_?foreground_:background_};}
    Row Empty()const{return Row(columns_,Blank());}
    void Move(int x,int y){x_=std::clamp(x,0,columns_-1);y_=std::clamp(y,0,rows_-1);wrap_=false;}
    void ScrollUp(int count) {
        count=std::clamp(count,0,bottom_-top_+1);
        if(top_==0&&bottom_==rows_-1&&normal_.empty())
            for(int row=0;row<count;++row){history_.push_back(screen_[row]);if(history_.size()>1800)history_.pop_front();}
        std::move(screen_.begin()+top_+count,screen_.begin()+bottom_+1,screen_.begin()+top_);
        for(int row=bottom_-count+1;row<=bottom_;++row)screen_[row]=Empty();
    }
    void ScrollDown(int count) {
        count=std::clamp(count,0,bottom_-top_+1);
        std::move_backward(screen_.begin()+top_,screen_.begin()+bottom_+1-count,screen_.begin()+bottom_+1);
        for(int row=top_;row<top_+count;++row)screen_[row]=Empty();
    }
    void NewLine(){wrap_=false;if(y_==bottom_)ScrollUp(1);else y_=std::min(y_+1,rows_-1);}
    void Write(wchar_t value) {
        if(wrap_){x_=0;NewLine();}
        auto cell=Blank();cell.value=value;screen_[y_][x_]=cell;
        if(x_==columns_-1)wrap_=true;else ++x_;
    }
    void EraseLine(int first,int last){std::fill(screen_[y_].begin()+first,screen_[y_].begin()+last,Blank());}
    void Sgr(const std::vector<int>& parts) {
        for(size_t i=0;i<parts.size();++i) {
            int code=parts[i];
            if(code==0){foreground_=Fore;background_=Back;reverse_=false;}
            else if(code==7||code==27)reverse_=code==7;
            else if(code==39)foreground_=Fore;
            else if(code==49)background_=Back;
            else if(code>=30&&code<=37)foreground_=Color(code-30);
            else if(code>=90&&code<=97)foreground_=Color(code-82);
            else if(code>=40&&code<=47)background_=Color(code-40);
            else if(code>=100&&code<=107)background_=Color(code-92);
            else if((code==38||code==48)&&i+1<parts.size()) {
                auto& color=code==38?foreground_:background_;
                if(parts[i+1]==5&&i+2<parts.size()){color=Color(parts[i+2]);i+=2;}
                else if(parts[i+1]==2&&i+4<parts.size()){
                    color=RGB(std::clamp(parts[i+2],0,255),std::clamp(parts[i+3],0,255),std::clamp(parts[i+4],0,255));i+=4;
                }
            }
        }
    }
    void Csi(wchar_t command) {
        bool mode=!sequence_.empty()&&sequence_[0]==L'?';
        std::vector<int> parts(1);
        for(auto ch:sequence_) {
            if(ch>=L'0'&&ch<=L'9')parts.back()=std::min(10000,parts.back()*10+ch-L'0');
            else if(ch==L';')parts.push_back(0);
        }
        int arg=parts[0],step=std::max(1,arg),end=parts.size()>1?parts[1]:0;
        switch(command) {
        case L'm':Sgr(parts);break;
        case L'H':case L'f':Move(std::max(1,end)-1,step-1);break;
        case L'A':Move(x_,y_-step);break;case L'B':case L'e':Move(x_,y_+step);break;
        case L'C':case L'a':Move(x_+step,y_);break;case L'D':Move(x_-step,y_);break;
        case L'E':Move(0,y_+step);break;case L'F':Move(0,y_-step);break;
        case L'G':case L'`':Move(step-1,y_);break;case L'd':Move(x_,step-1);break;
        case L'K':if(arg<=2)EraseLine(arg?0:x_,arg==1?x_+1:columns_);wrap_=false;break;
        case L'J':
            if(arg==3){history_.clear();scroll=0;break;}
            if(arg==0){EraseLine(x_,columns_);for(int row=y_+1;row<rows_;++row)screen_[row]=Empty();}
            if(arg==1){EraseLine(0,x_+1);for(int row=0;row<y_;++row)screen_[row]=Empty();}
            if(arg==2)screen_.assign(rows_,Empty());
            wrap_=false;break;
        case L'S':ScrollUp(step);break;case L'T':ScrollDown(step);break;
        case L'L':case L'M':if(y_>=top_&&y_<=bottom_) {
            auto previous=top_;top_=y_;if(command==L'L')ScrollDown(step);else ScrollUp(step);top_=previous;
            break;
        }break;
        case L'@':case L'P':case L'X': {
            auto& row=screen_[y_];auto count=std::min(step,columns_-x_);
            if(command==L'@'){std::move_backward(row.begin()+x_,row.end()-count,row.end());EraseLine(x_,x_+count);}
            else if(command==L'P'){std::move(row.begin()+x_+count,row.end(),row.begin()+x_);EraseLine(columns_-count,columns_);}
            else EraseLine(x_,x_+count);
            wrap_=false;break;
        }
        case L'r':top_=std::clamp(step-1,0,rows_-1);bottom_=std::clamp(end?end-1:rows_-1,top_,rows_-1);Move(0,0);break;
        case L's':savedX_=x_;savedY_=y_;break;case L'u':Move(savedX_,savedY_);break;
        case L'h':case L'l':
            if(mode)for(int part:parts) {
                bool enabled=command==L'h';
                if(part==25)cursor=enabled;
                if(part==1)applicationKeys=enabled;
                if(part==2004)bracketedPaste=enabled;
                if(part==1049&&enabled&&normal_.empty()){
                    normal_=std::move(screen_);savedX_=x_;savedY_=y_;screen_.assign(rows_,Empty());Move(0,0);
                }
                if(part==1049&&!enabled&&!normal_.empty()){
                    screen_=std::move(normal_);normal_.clear();Move(savedX_,savedY_);
                }
            }
            break;
        }
    }
    void Decode(wchar_t ch) {
        if(parse_==Parse::Osc) {
            if(ch==7||ch==0x9c){FinishOsc();return;}
            if(ch==27)parse_=Parse::OscEscape;
            else if(osc_.size()<32768)osc_+=ch;
            return;
        }
        if(parse_==Parse::OscEscape){if(ch==L'\\')FinishOsc();else parse_=Parse::Osc;return;}
        if(ch==27){parse_=Parse::Escape;return;}
        if(ch==0x9b){sequence_.clear();parse_=Parse::Csi;return;}
        if(ch==0x9d){osc_.clear();parse_=Parse::Osc;return;}
        if(parse_==Parse::Charset){parse_=Parse::Text;return;}
        if(parse_==Parse::Csi) {
            if(ch>=0x40&&ch<=0x7e){Csi(ch);parse_=Parse::Text;}
            else if(sequence_.size()<96)sequence_+=ch;
            else parse_=Parse::Text;
            return;
        }
        if(parse_==Parse::Escape) {
            parse_=Parse::Text;
            if(ch==L'['){sequence_.clear();parse_=Parse::Csi;}
            else if(ch==L']'||ch==L'P'||ch==L'^'||ch==L'_'){osc_.clear();parse_=Parse::Osc;}
            else if(ch==L'('||ch==L')')parse_=Parse::Charset;
            else if(ch==L'7'){savedX_=x_;savedY_=y_;}
            else if(ch==L'8')Move(savedX_,savedY_);
            else if(ch==L'D')NewLine();
            else if(ch==L'M'){if(y_==top_)ScrollDown(1);else Move(x_,y_-1);}
            return;
        }
        if(ch==L'\r')Move(0,y_);
        else if(ch==L'\n'||ch==L'\v'||ch==L'\f')NewLine();
        else if(ch==L'\b')Move(x_-1,y_);
        else if(ch==L'\t')Move((x_/8+1)*8,y_);
        else if(ch>=32&&ch!=127)Write(ch);
    }
    void FinishOsc() {
        constexpr std::wstring_view marker=L"ChatTerminalCwd:";
        if(osc_.compare(0,2,L"0;")==0||osc_.compare(0,2,L"2;")==0) {
            auto title=std::wstring_view(osc_).substr(2);
            if(title.substr(0,marker.size())==marker)directory=std::filesystem::path(title.substr(marker.size()));
        }
        osc_.clear();parse_=Parse::Text;
    }
public:
    std::filesystem::path directory;
    bool cursor=true,applicationKeys=false,bracketedPaste=false;
    size_t scroll=0;
    int Columns()const{return columns_;}
    int Rows()const{return rows_;}
    POINT Cursor()const{return {x_,y_};}
    size_t History()const{return normal_.empty()?history_.size():0;}
    const Row& Line(int index)const {
        size_t row=History()-std::min(History(),scroll)+static_cast<size_t>(index);
        return row<History()?history_[row]:screen_[row-History()];
    }
    void Resize(int columns,int rows) {
        if(columns==columns_&&rows==rows_)return;
        if(rows<rows_&&y_>=rows) {
            int remove=y_-rows+1;
            if(normal_.empty())for(int row=0;row<remove;++row){history_.push_back(screen_[row]);if(history_.size()>1800)history_.pop_front();}
            screen_.erase(screen_.begin(),screen_.begin()+remove);y_-=remove;
        }
        columns_=columns;rows_=rows;
        auto resize=[&](std::vector<Row>& lines){lines.resize(rows_);for(auto& row:lines)row.resize(columns_);};
        resize(screen_);if(!normal_.empty())resize(normal_);
        top_=0;bottom_=rows_-1;Move(x_,y_);
    }
    void Feed(const std::string& bytes) {
        if(bytes.empty())return;
        utf8_+=bytes;
        size_t complete=utf8_.size(),start=complete-1;
        while(start>0&&complete-start<4&&(static_cast<unsigned char>(utf8_[start])&0xc0)==0x80)--start;
        auto lead=static_cast<unsigned char>(utf8_[start]);
        size_t length=lead>=0xf0?4:lead>=0xe0?3:lead>=0xc0?2:1;
        if(complete-start<length)complete=start;
        if(!complete)return;
        int count=MultiByteToWideChar(CP_UTF8,0,utf8_.data(),static_cast<int>(complete),nullptr,0);
        std::wstring text(count,L'\0');
        MultiByteToWideChar(CP_UTF8,0,utf8_.data(),static_cast<int>(complete),text.data(),count);
        utf8_.erase(0,complete);
        for(auto ch:text)Decode(ch);
        scroll=std::min(scroll,History());
    }
    std::wstring Text()const {
        std::wstring text;
        auto append=[&](const Row& row){
            auto last=std::find_if(row.rbegin(),row.rend(),[](const Cell& cell){return cell.value!=L' ';}).base();
            for(auto it=row.begin();it!=last;++it)text+=it->value;
            text+=L"\r\n";
        };
        if(normal_.empty())for(const auto& row:history_)append(row);
        for(const auto& row:screen_)append(row);
        return text;
    }
};

struct View {
    std::filesystem::path directory;
    std::filesystem::path settingsDirectory;
    std::unique_ptr<Process> process;
    Screen screen;
    HFONT font=nullptr,heading=nullptr;
    int dpi=96,cellWidth=8,lineHeight=16,padding=12,header=42;
    int fontSize=DefaultTerminalFontSize,renderedFontSize=0;
    wchar_t highSurrogate=0;
    bool exited=false,skipChar=false;
    ~View(){if(font)DeleteObject(font);if(heading)DeleteObject(heading);}
    int Px(int value)const{return MulDiv(value,dpi,96);}
    int OutputTop()const{return header+padding;}
    void Resize(HWND window) {
        auto nextDpi=GetDpiForWindow(window);
        if(!font||static_cast<UINT>(dpi)!=nextDpi||fontSize!=renderedFontSize) {
            dpi=nextDpi?static_cast<int>(nextDpi):96;
            if(font)DeleteObject(font);if(heading)DeleteObject(heading);
            font=CreateFontW(-Px(fontSize),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,
                CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
            heading=CreateFontW(-Px(14),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,
                CLEARTYPE_QUALITY,0,L"Segoe UI");
            auto dc=GetDC(window);auto previous=SelectObject(dc,font);
            TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);
            cellWidth=std::max(1L,metrics.tmAveCharWidth);lineHeight=std::max(1L,metrics.tmHeight)+Px(2);
            SelectObject(dc,previous);ReleaseDC(window,dc);
            padding=Px(12);header=Px(42);
            renderedFontSize=fontSize;
        }
        RECT rect{};GetClientRect(window,&rect);
        int columns=std::clamp(static_cast<int>(rect.right-2*padding)/cellWidth,2,512);
        int rows=std::clamp(static_cast<int>(rect.bottom-OutputTop()-padding)/lineHeight,2,200);
        if(columns==screen.Columns()&&rows==screen.Rows())return;
        screen.Resize(columns,rows);
        if(process&&!exited)process->Resize({static_cast<SHORT>(columns),static_cast<SHORT>(rows)});
    }
    void Start(HWND window,const std::filesystem::path& root) {
        if(process&&!exited&&directory==root)return;
        process.reset();directory=root;exited=false;screen=Screen{};
        screen.directory=root;
        Resize(window);
        try {
            auto session=std::make_unique<Process>();
            auto settings=LoadTerminalSettings(settingsDirectory);
            fontSize=settings.fontSize;Resize(window);
            auto environment=TerminalEnvironmentBlock(ParseTerminalEnvironment(settings.environment));
            session->Start({static_cast<SHORT>(screen.Columns()),static_cast<SHORT>(screen.Rows())},directory,environment);
            process=std::move(session);SetTimer(window,PollTimer,30,nullptr);
        }catch(const std::exception& error) {
            exited=true;screen.Feed(std::string(error.what())+"\r\nPress Enter to try again.");
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    void Send(HWND window,std::string bytes) {
        if(exited) {if(bytes=="\r")Start(window,directory);return;}
        if(process)process->Feed(std::move(bytes));
        if(screen.scroll){screen.scroll=0;InvalidateRect(window,nullptr,FALSE);}
    }
    void Poll(HWND window) {
        if(!process||exited)return;
        bool done=false;auto bytes=process->Take(done);
        if(!bytes.empty())screen.Feed(bytes);
        if(done) {
            process->Stop();screen.Feed(process->Take(done));process.reset();
            exited=true;KillTimer(window,PollTimer);
            screen.Feed("\r\nPowerShell exited. Press Enter to start a new session.");
        }
        if(done||!bytes.empty())InvalidateRect(window,nullptr,FALSE);
    }
    void Scroll(HWND window,int delta) {
        auto offset=std::clamp(static_cast<int>(screen.scroll)+delta,0,static_cast<int>(screen.History()));
        screen.scroll=static_cast<size_t>(offset);InvalidateRect(window,nullptr,FALSE);
    }
    void Paint(HWND window) {
        PAINTSTRUCT paint{};auto target=BeginPaint(window,&paint);
        RECT rect{};GetClientRect(window,&rect);
        if(rect.right>0&&rect.bottom>0) {
            auto dc=CreateCompatibleDC(target);auto bitmap=CreateCompatibleBitmap(target,rect.right,rect.bottom);
            auto oldBitmap=SelectObject(dc,bitmap);
            SetDCBrushColor(dc,Back);FillRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            auto oldFont=SelectObject(dc,heading);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,Fore);
            RECT title{padding,0,rect.right-padding,header};
            DrawTextW(dc,L"Windows PowerShell",-1,&title,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
            RECT divider{0,header-1,rect.right,header};
            SetDCBrushColor(dc,Border);FillRect(dc,&divider,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            SelectObject(dc,font);
            for(int line=0;line<screen.Rows();++line) {
                auto y=OutputTop()+line*lineHeight;
                if(y>=rect.bottom)break;
                const auto& row=screen.Line(line);
                for(size_t start=0;start<row.size();) {
                    size_t end=start+1;
                    while(end<row.size()&&row[end].foreground==row[start].foreground&&row[end].background==row[start].background)++end;
                    std::wstring text;
                    for(size_t i=start;i<end;++i)text+=row[i].value;
                    int x=padding+static_cast<int>(start)*cellWidth;
                    RECT run{x,y,padding+static_cast<int>(end)*cellWidth,y+lineHeight};
                    SetTextColor(dc,row[start].foreground);SetBkColor(dc,row[start].background);
                    ExtTextOutW(dc,x,y,ETO_CLIPPED|ETO_OPAQUE,&run,text.data(),static_cast<UINT>(text.size()),nullptr);
                    start=end;
                }
            }
            if(!exited&&!screen.scroll&&screen.cursor&&GetFocus()==window) {
                auto cursor=screen.Cursor();int x=padding+cursor.x*cellWidth,y=OutputTop()+cursor.y*lineHeight;
                RECT caret{x,y,x+Px(2),y+lineHeight-Px(2)};
                SetDCBrushColor(dc,Fore);FillRect(dc,&caret,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            }
            BitBlt(target,0,0,rect.right,rect.bottom,dc,0,0,SRCCOPY);
            SelectObject(dc,oldFont);SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);
        }
        EndPaint(window,&paint);
    }
};
void CopyScreen(HWND window,const Screen& screen) {
    if(!OpenClipboard(window))return;
    auto text=screen.Text();
    auto buffer=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t));
    if(buffer) {
        auto data=static_cast<wchar_t*>(GlobalLock(buffer));
        if(data) {
            std::copy(text.c_str(),text.c_str()+text.size()+1,data);GlobalUnlock(buffer);
            EmptyClipboard();if(!SetClipboardData(CF_UNICODETEXT,buffer))GlobalFree(buffer);
        }else GlobalFree(buffer);
    }
    CloseClipboard();
}
void Paste(HWND window,View& view) {
    if(!OpenClipboard(window))return;
    std::wstring text;
    if(auto buffer=GetClipboardData(CF_UNICODETEXT))if(auto data=static_cast<const wchar_t*>(GlobalLock(buffer))){
        text=data;GlobalUnlock(buffer);
    }
    CloseClipboard();
    if(text.empty())return;
    std::wstring normalized;
    for(size_t i=0;i<text.size();++i){
        if(text[i]==L'\r'&&i+1<text.size()&&text[i+1]==L'\n')++i;
        normalized+=text[i]==L'\n'?L'\r':text[i];
    }
    try {
        auto bytes=Utf8(normalized);
        if(view.screen.bracketedPaste)bytes="\x1b[200~"+bytes+"\x1b[201~";
        view.Send(window,std::move(bytes));
    }catch(const std::runtime_error&){}
}
std::wstring RelativeArgument(const std::filesystem::path& input,const std::filesystem::path& workingDirectory) {
    auto file=input.lexically_normal().make_preferred();
    auto base=workingDirectory.lexically_normal().make_preferred();
    auto equal=[](const std::filesystem::path& first,const std::filesystem::path& second) {
        return CompareStringOrdinal(first.c_str(),-1,second.c_str(),-1,TRUE)==CSTR_EQUAL;
    };
    std::filesystem::path argument=file;
    if(base.is_absolute()&&file.is_absolute()&&equal(base.root_name(),file.root_name())) {
        auto parent=base.relative_path(),target=file.relative_path();
        auto from=parent.begin(),to=target.begin();
        while(from!=parent.end()&&to!=target.end()&&equal(*from,*to)){++from;++to;}
        argument.clear();
        for(;from!=parent.end();++from)if(!from->empty())argument/=L"..";
        if(argument.empty())argument=L".";
        for(;to!=target.end();++to)argument/=*to;
    }
    auto text=argument.native();
    if(text.empty()||std::any_of(text.begin(),text.end(),[](wchar_t ch){return ch<32||(ch>=127&&ch<=159);}))return {};
    constexpr std::wstring_view ordinary=L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._\\-:";
    if(text.find_first_not_of(ordinary)==text.npos)return text;
    std::wstring quoted=L"'";
    for(auto ch:text){if(ch==L'\''||(ch>=0x2018&&ch<=0x201b))quoted+=ch;quoted+=ch;}
    return quoted+L"'";
}
void DropTerminalFiles(HWND window,HDROP drop) {
    struct Drop {HDROP value;~Drop(){DragFinish(value);}} guard{drop};
    std::vector<std::filesystem::path> paths;
    const auto count=DragQueryFileW(drop,0xffffffff,nullptr,0);
    for(UINT index=0;index<count;++index) {
        const auto length=DragQueryFileW(drop,index,nullptr,0);
        std::wstring path(static_cast<size_t>(length)+1,L'\0');
        if(DragQueryFileW(drop,index,path.data(),length+1)){path.resize(length);paths.emplace_back(std::move(path));}
    }
    InsertTerminalPaths(window,paths);
}
LRESULT CALLBACK TerminalProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    auto view=reinterpret_cast<View*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_CREATE) {
        auto state=std::make_unique<View>();state->Resize(window);
        DragAcceptFiles(window,TRUE);
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state.release()));return 0;
    }
    if(!view)return DefWindowProcW(window,message,wParam,lParam);
    switch(message) {
    case WM_TIMER:if(wParam==PollTimer){view->Poll(window);return 0;}break;
    case WM_SIZE:case WM_DPICHANGED_AFTERPARENT:view->Resize(window);InvalidateRect(window,nullptr,FALSE);return 0;
    case WM_PAINT:view->Paint(window);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_LBUTTONDOWN:SetFocus(window);return 0;
    case WM_SETFOCUS:case WM_KILLFOCUS:InvalidateRect(window,nullptr,FALSE);return 0;
    case WM_MOUSEWHEEL:view->Scroll(window,GET_WHEEL_DELTA_WPARAM(wParam)*3/WHEEL_DELTA);return 0;
    case WM_DROPFILES:DropTerminalFiles(window,reinterpret_cast<HDROP>(wParam));return 0;
    case WM_GETDLGCODE:return DLGC_WANTALLKEYS|DLGC_WANTCHARS;
    case WM_KEYDOWN: {
        view->skipChar=false;
        const bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0,ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
        if(ctrl&&shift&&wParam=='C'){CopyScreen(window,view->screen);view->skipChar=true;return 0;}
        if((ctrl&&wParam=='V')||(shift&&wParam==VK_INSERT)){Paste(window,*view);view->skipChar=true;return 0;}
        if(shift&&(wParam==VK_PRIOR||wParam==VK_NEXT)){
            view->Scroll(window,(wParam==VK_PRIOR?1:-1)*view->screen.Rows());return 0;
        }
        const char* sequence=nullptr;
        const bool application=view->screen.applicationKeys;
        switch(wParam) {
        case VK_UP:sequence=application?"\x1bOA":"\x1b[A";break;case VK_DOWN:sequence=application?"\x1bOB":"\x1b[B";break;
        case VK_RIGHT:sequence=application?"\x1bOC":"\x1b[C";break;case VK_LEFT:sequence=application?"\x1bOD":"\x1b[D";break;
        case VK_HOME:sequence="\x1b[H";break;case VK_END:sequence="\x1b[F";break;
        case VK_INSERT:sequence="\x1b[2~";break;case VK_DELETE:sequence="\x1b[3~";break;
        case VK_PRIOR:sequence="\x1b[5~";break;case VK_NEXT:sequence="\x1b[6~";break;
        case VK_TAB:if(shift){sequence="\x1b[Z";view->skipChar=true;}break;
        }
        if(sequence){view->Send(window,sequence);return 0;}
        break;
    }
    case WM_CHAR: {
        if(view->skipChar){view->skipChar=false;return 0;}
        auto ch=static_cast<wchar_t>(wParam);
        if(ch==L'\b')ch=127;
        if(ch>=0xd800&&ch<=0xdbff){view->highSurrogate=ch;return 0;}
        std::wstring text;
        if(view->highSurrogate&&ch>=0xdc00&&ch<=0xdfff)text+=view->highSurrogate;
        view->highSurrogate=0;text+=ch;
        try{view->Send(window,Utf8(text));}catch(const std::runtime_error&){}
        return 0;
    }
    case WM_GETTEXTLENGTH:return static_cast<LRESULT>(view->screen.Text().size());
    case WM_GETTEXT: {
        if(!wParam||!lParam)return 0;
        auto text=view->screen.Text();size_t count=std::min(static_cast<size_t>(wParam-1),text.size());
        auto data=reinterpret_cast<wchar_t*>(lParam);
        std::copy_n(text.data(),count,data);data[count]=0;return static_cast<LRESULT>(count);
    }
    case WM_DESTROY:
        KillTimer(window,PollTimer);SetWindowLongPtrW(window,GWLP_USERDATA,0);delete view;return 0;
    }
    return DefWindowProcW(window,message,wParam,lParam);
}
}
HWND CreateTerminalView(HWND parent,HINSTANCE instance) {
    WNDCLASSW cls{};cls.lpfnWndProc=TerminalProc;cls.lpszClassName=L"ChatPowerShellTerminal";
    cls.hInstance=instance;cls.hCursor=LoadCursorW(nullptr,IDC_IBEAM);RegisterClassW(&cls);
    return CreateWindowW(cls.lpszClassName,L"",WS_CHILD|WS_TABSTOP|WS_CLIPSIBLINGS,
        0,0,0,0,parent,reinterpret_cast<HMENU>(26),instance,nullptr);
}
void OpenTerminalSession(HWND view,const std::filesystem::path& directory,const std::filesystem::path& settingsDirectory) {
    auto state=reinterpret_cast<View*>(GetWindowLongPtrW(view,GWLP_USERDATA));
    if(state){state->settingsDirectory=settingsDirectory;state->Start(view,directory);}
}
void SetTerminalFontSize(HWND view,int size) {
    if(!view)return;
    auto state=reinterpret_cast<View*>(GetWindowLongPtrW(view,GWLP_USERDATA));
    if(state&&state->fontSize!=size){state->fontSize=size;state->Resize(view);InvalidateRect(view,nullptr,FALSE);}
}
void InsertTerminalPaths(HWND view,const std::vector<std::filesystem::path>& paths) {
    if(!view)return;
    auto state=reinterpret_cast<View*>(GetWindowLongPtrW(view,GWLP_USERDATA));
    if(!state||!state->process||state->exited)return;
    state->Poll(view);
    if(state->exited)return;
    std::wstring text;
    for(const auto& path:paths) {
        auto argument=RelativeArgument(path,state->screen.directory);
        if(argument.empty())continue;
        if(!text.empty())text+=L' ';
        text+=argument;
    }
    if(text.empty())return;
    try {
        auto bytes=Utf8(text);
        if(state->screen.bracketedPaste)bytes="\x1b[200~"+bytes+"\x1b[201~";
        state->Send(view,std::move(bytes));SetFocus(view);
    }catch(const std::runtime_error&){}
}
}
