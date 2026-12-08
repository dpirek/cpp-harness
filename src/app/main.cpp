#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <commctrl.h>
#include <richedit.h>
#include <uxtheme.h>
#pragma comment(lib,"uxtheme.lib")
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <future>
#include <map>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include "ui/markdown.h"
#include "ui/chat_images.h"
#include "ui/workspace_preview.h"
#include "ui/terminal.h"
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"comctl32.lib")
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#pragma comment(lib,"ole32.lib")
#include "app/chat_worker.h"
#include "ui/code_format.h"
#include "common/text_encoding.h"
#include "tools/mcp_client.h"
#include "tools/computer_tool.h"
#include "tools/workspace_file.h"
#include "config/chat_history.h"
#include "config/window_state.h"
#include "config/terminal_settings.h"

namespace {
constexpr UINT_PTR WindowPlacementTimer=12;
constexpr UINT_PTR WatchTimer=13;
constexpr UINT_PTR KeepAwakeTimer=14;
constexpr int KeepAwakeControl=405;
constexpr ULONGLONG MouseIdleMs=20000;
constexpr int WatchStopHotkey=1;
constexpr int ChatListControl=7;
constexpr int WatchPanelInterval=27,WatchPanelCondition=28,WatchPanelAction=29,WatchPanelRepeat=30,WatchPanelStart=31;
constexpr COLORREF Background=RGB(24,24,24), Panel=RGB(31,31,31), Surface=RGB(36,36,36);
constexpr COLORREF ModalHeader=RGB(44,44,44), ModalBody=RGB(40,40,40);
constexpr COLORREF Ink=RGB(240,240,240), Muted=RGB(148,148,148), Border=RGB(48,48,48);
constexpr int Header=48, Space=24, MaxPromptLines=6;
HWND conversationScroll,workspaceButton,historyButton,watchButton,chatList;
HWND workspaceTree,workspacePicker,workspaceScroll,workspaceHorizontalScroll;
HWND terminalButton,terminalWindow;
HWND watchIntervalInput,watchConditionInput,watchActionInput,watchRepeatButton,watchStartButton;
bool terminalActive=false;
HWND previewWindow,previewEdit,previewVerticalScroll,previewHorizontalScroll;
HWND previewSave,previewSource;
std::shared_ptr<chat::ChatImage> previewImage;
bool previewActive=false;
bool loadingPreviewText=false;
std::wstring previewTitle;
struct PreviewDocument {
    std::filesystem::path path;
    chat::WorkspaceText file;
    std::wstring language;
    bool markdown=false,source=false;
};
std::optional<PreviewDocument> previewDocument;
HWND app,input,newButton,settingsButton,sendButton,clearAttachmentsButton,navTooltips,minButton,maxButton,closeButton;
HFONT bodyFont,labelFont,smallFont,stepFont,codeFont,navIconFont,captionIconFont;
HANDLE iconFontResource=nullptr;
std::map<std::pair<int,unsigned>,HFONT> markdownFonts;
struct ResponseLink {RECT rect;std::wstring href;bool workspace=false;};
std::vector<ResponseLink> responseLinks;
using TextPosition=std::pair<size_t,size_t>;
struct TextGlyph {RECT rect;std::wstring text;TextPosition position;};
std::vector<TextGlyph> textGlyphs;
TextPosition textAnchor{},textEnd{};
size_t textMessage=0,textOffset=0;
bool captureText=false,dragText=false;
HBRUSH surfaceBrush,composerBackdropBrush;
WNDPROC oldInputProc,oldButtonProc;
UINT dpi=96;
bool busy=false;
bool keepAwakeEnabled=false;
POINT lastMousePosition{};
ULONGLONG lastMouseActivity=0;
LONG mouseNudgeDirection=1;
bool watchEnabled=false;
bool watchPanelVisible=false,watchOnly=false,watchRepeat=false;
int watchPanelRight=0;
bool chatsVisible=false,chatsOnly=false;
int chatsRight=0;
int leftPanelRight=0;
UINT watchIntervalMs=15000;
std::wstring watchGoal;
chat::WorkspaceView workspaceView;
bool workspaceOnly=false;
bool resizingLeftPanel=false;
int leftPanelDragOffset=0;
int workspaceRight=0;
constexpr int WorkspaceFolderIcon=0,WorkspaceFileIcon=1;
HIMAGELIST workspaceIcons;
std::filesystem::path workspaceTreeRoot;
struct WorkspaceNode {std::filesystem::path path;bool loaded=false;};
std::map<HTREEITEM,WorkspaceNode> workspaceNodes;
int settingsLastTab=105;
std::optional<size_t> streamingMessage;
std::optional<size_t> currentPrompt;
std::optional<size_t> activeStep;
chat::CallMetrics promptUsage;
uint64_t promptRunStarted=0;
struct StepHit { RECT rect; size_t index; };
std::vector<StepHit> stepHits;
std::optional<size_t> pressedStep;
std::optional<size_t> recalledPrompt;
std::wstring promptRecallDraft;
DWORD promptDraftSelection=0;
bool recallingPrompt=false;
int scroll=0,sideWidth=72;
int conversationExtent=0,conversationPage=1;
bool scrollDragging=false,scrollHovered=false;
int scrollDragOffset=0,scrollRepeatDirection=0;
unsigned generation=0;
std::filesystem::path configDirectory;
std::vector<chat::Message> messages;
std::vector<chat::Message> apiHistory;
std::vector<chat::Attachment> pendingAttachments;
std::unique_ptr<chat::ChatWorker> worker;
chat::ChatHistory savedHistory;
chat::ChatImageCache chatImages;
bool historyWritable=true,restoringChat=false;
std::wstring historyError;
void StopAgent();
void PromptActivity(const std::wstring& state);
void StopWatch(bool log=true);
void RefreshWorkspaceTree(bool reload=false);
int SettingsFieldPadding(HWND window);
void PadMultilineEdit(HWND window);
void UpdateWorkspaceScrollbar();
void UpdatePreviewScrollbars();
bool SavePreviewDocument();
LRESULT CALLBACK PreviewEditProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
constexpr wchar_t DarkScrollbarClass[]=L"ChatDarkScrollbar";
void ConfigureKeepAwake(HWND window,bool enabled) {
    if(keepAwakeEnabled==enabled)return;
    keepAwakeEnabled=enabled;
    if(enabled) {
        RAWINPUTDEVICE mouse{1,2,RIDEV_INPUTSINK,window};
        RegisterRawInputDevices(&mouse,1,sizeof(mouse));
        GetCursorPos(&lastMousePosition);
        lastMouseActivity=GetTickCount64();
        SetTimer(window,KeepAwakeTimer,250,nullptr);
    }else {
        RAWINPUTDEVICE mouse{1,2,RIDEV_REMOVE,nullptr};
        RegisterRawInputDevices(&mouse,1,sizeof(mouse));
        KillTimer(window,KeepAwakeTimer);
    }
}
void CheckIdleMouse() {
    if(!keepAwakeEnabled)return;
    POINT position{};
    if(!GetCursorPos(&position))return;
    auto now=GetTickCount64();
    if(position.x!=lastMousePosition.x||position.y!=lastMousePosition.y) {
        lastMousePosition=position;
        lastMouseActivity=now;
        return;
    }
    if(busy||now-lastMouseActivity<MouseIdleMs)return;
    lastMouseActivity=now;
    chat::NudgeIdlePointer(position,mouseNudgeDirection);
    GetCursorPos(&lastMousePosition);
}
int ShowModalMessage(HWND,const wchar_t*,const wchar_t*,UINT);
struct LayoutRects { RECT client{},column{},conversation{},composer{}; } layout;
int Px(int value) { return MulDiv(value,static_cast<int>(dpi),96); }
void Fill(HDC dc,RECT rect,COLORREF color) { auto brush=CreateSolidBrush(color);FillRect(dc,&rect,brush);DeleteObject(brush); }
void Line(HDC dc,int x,int y,int endX,int endY,COLORREF color=Border,int width=1) {
    auto pen=CreatePen(PS_SOLID,width,color);auto previous=SelectObject(dc,pen);
    MoveToEx(dc,x,y,nullptr);LineTo(dc,endX,endY);SelectObject(dc,previous);DeleteObject(pen);
}
bool HasTextSelection(){return textAnchor!=textEnd;}
void RecordGlyphs(HDC dc,const std::wstring& value,int x,int y) {
    if(!captureText)return;
    TEXTMETRICW tm{};GetTextMetricsW(dc,&tm);int previous=0;
    for(size_t i=0;i<value.size();) {
        size_t count=(value[i]>=0xd800&&value[i]<=0xdbff&&i+1<value.size())?2:1;
        SIZE size{};GetTextExtentPoint32W(dc,value.data(),static_cast<int>(i+count),&size);
        textGlyphs.push_back({{x+previous,y,x+size.cx,y+tm.tmHeight},value.substr(i,count),{textMessage,textOffset++}});
        previous=size.cx;i+=count;
    }
}
TextPosition HitChatText(POINT point) {
    long long best=0x7fffffffffffffffLL;TextPosition result{};
    for(const auto& glyph:textGlyphs) {
        const auto& r=glyph.rect;
        if(r.bottom<layout.conversation.top||r.top>=layout.conversation.bottom)continue;
        long long dy=point.y<r.top?r.top-point.y:point.y>=r.bottom?point.y-r.bottom+1:0;
        long long dx=point.x<r.left?r.left-point.x:point.x>r.right?point.x-r.right:0;
        auto distance=dy*dy*1000000+dx*dx;
        if(distance<best){best=distance;result=glyph.position;if(point.x>(r.left+r.right)/2)++result.second;}
    }
    return result;
}
void CopyChatSelection() {
    std::wstring value;const TextGlyph* previous=nullptr;
    auto first=std::min(textAnchor,textEnd),last=std::max(textAnchor,textEnd);
    for(const auto& glyph:textGlyphs)if(glyph.position>=first&&glyph.position<last) {
        if(previous) {
            if(previous->position.first!=glyph.position.first)value+=L"\r\n\r\n";
            else if(glyph.rect.top>=previous->rect.bottom)value+=L"\r\n";
        }
        value+=glyph.text;previous=&glyph;
    }
    if(value.empty()||!OpenClipboard(app))return;
    auto memory=GlobalAlloc(GMEM_MOVEABLE,(value.size()+1)*sizeof(wchar_t));
    if(memory) {
        auto data=GlobalLock(memory);
        if(data){memcpy(data,value.c_str(),(value.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);EmptyClipboard();if(!SetClipboardData(CF_UNICODETEXT,memory))GlobalFree(memory);}
        else GlobalFree(memory);
    }
    CloseClipboard();
}
void Text(HDC dc,const std::wstring& value,RECT rect,HFONT font,COLORREF color=Ink,UINT flags=DT_LEFT|DT_WORDBREAK|DT_NOPREFIX) {
    SelectObject(dc,font);SetTextColor(dc,color);SetBkMode(dc,TRANSPARENT);
    DrawTextW(dc,value.c_str(),-1,&rect,flags);
    if(captureText) {
        TEXTMETRICW tm{};GetTextMetricsW(dc,&tm);int y=rect.top;size_t start=0;
        while(start<value.size()) {
            auto end=value.find_first_of(L"\r\n",start);if(end==value.npos)end=value.size();
            int fit=0;SIZE size{};GetTextExtentExPointW(dc,value.data()+start,static_cast<int>(end-start),std::max(1L,rect.right-rect.left),&fit,nullptr,&size);
            size_t take=(flags&DT_SINGLELINE)?end-start:std::min(end-start,static_cast<size_t>(std::max(1,fit)));
            if(start+take<end){auto space=value.find_last_of(L" \t",start+take);if(space!=value.npos&&space>start)take=space-start+1;}
            RecordGlyphs(dc,value.substr(start,take),rect.left,y);y+=tm.tmHeight;start+=take;
            if(start==end&&end<value.size()){++start;if(value[end]==L'\r'&&start<value.size()&&value[start]==L'\n')++start;}
        }
    }
}
void Round(HDC dc,RECT rect,COLORREF color,int radius) {
    auto brush=CreateSolidBrush(color);auto oldBrush=SelectObject(dc,brush);auto oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
    RoundRect(dc,rect.left,rect.top,rect.right,rect.bottom,radius,radius);
    SelectObject(dc,oldPen);SelectObject(dc,oldBrush);DeleteObject(brush);
}
void CreateFonts() {
    for(const auto& font:markdownFonts)DeleteObject(font.second);markdownFonts.clear();
    for(auto font:{bodyFont,labelFont,smallFont,stepFont,codeFont,navIconFont,captionIconFont})if(font)DeleteObject(font);
    auto make=[](int size,int weight){return CreateFontW(-Px(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");};
    bodyFont=make(16,FW_NORMAL);labelFont=make(14,FW_SEMIBOLD);smallFont=make(13,FW_NORMAL);
    stepFont=make(13,FW_SEMIBOLD);
    codeFont=CreateFontW(-Px(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
    auto icon=[](int size){return CreateFontW(-Px(size),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"bootstrap-icons");};
    navIconFont=icon(18);captionIconFont=icon(14);
    if(input)SendMessageW(input,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);
}
int PromptLines(HDC dc,int width) {
    int length=GetWindowTextLengthW(input);std::wstring value(length+1,L'\0');GetWindowTextW(input,value.data(),length+1);value.resize(length);
    int lines=0;size_t paragraph=0;
    do {
        auto end=value.find_first_of(L"\r\n",paragraph);if(end==value.npos)end=value.size();
        size_t position=paragraph;
        if(position==end)++lines;
        while(position<end&&lines<MaxPromptLines) {
            int fit=0;SIZE extent{};
            GetTextExtentExPointW(dc,value.data()+position,static_cast<int>(end-position),width,&fit,nullptr,&extent);
            ++lines;if(fit>=static_cast<int>(end-position))break;
            size_t take=static_cast<size_t>(std::max(1,fit));
            auto space=value.find_last_of(L" \t",position+take-1);
            if(space!=value.npos&&space>=position)take=space-position+1;
            position+=take;
            while(position<end&&(value[position]==L' '||value[position]==L'\t'))++position;
        }
        if(end==value.size()||lines>=MaxPromptLines)break;
        paragraph=end+1;if(value[end]==L'\r'&&paragraph<value.size()&&value[paragraph]==L'\n')++paragraph;
    }while(paragraph<=value.size());
    return std::max(1,lines);
}
int MaxLeftPanelWidth(int clientWidth) {
    return std::clamp(MulDiv(clientWidth,96,dpi)-72-268,180,640);
}
void Layout(bool promptOnly=false) {
    auto previousComposer=layout.composer;auto previousColumn=layout.column;
    GetClientRect(app,&layout.client);
    int width=layout.client.right,height=layout.client.bottom;
    if(width<=0||height<=0)return;
    const bool auxiliaryView=previewActive||terminalActive;
    const bool workspaceShown=workspaceView.visible&&!watchPanelVisible&&!chatsVisible;
    sideWidth=Px(72);
    workspaceOnly=workspaceShown&&width<Px(520);
    watchOnly=watchPanelVisible&&width<Px(520);
    chatsOnly=chatsVisible&&width<Px(520);
    const bool panelOnly=workspaceOnly||watchOnly||chatsOnly;
    const bool panelVisible=workspaceShown||watchPanelVisible||chatsVisible;
    leftPanelRight=panelVisible?(panelOnly?width:sideWidth+Px(std::min(workspaceView.width,MaxLeftPanelWidth(width)))):sideWidth;
    workspaceRight=workspaceShown?leftPanelRight:sideWidth;
    watchPanelRight=watchPanelVisible?leftPanelRight:sideWidth;
    chatsRight=chatsVisible?leftPanelRight:sideWidth;
    int contentLeft=panelOnly?sideWidth:leftPanelRight;
    int available=width-contentLeft-2*Px(Space);
    int columnWidth=std::min(Px(880),available);
    int left=contentLeft+(width-contentLeft-columnWidth)/2;
    // Measure the text independently of the edit's current one-line viewport.
    int inputWidth=columnWidth-Px(88);
    RECT previousInput{};GetClientRect(input,&previousInput);
    HDC dc=GetDC(input);auto oldFont=SelectObject(dc,bodyFont);TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);
    int measuredLines=PromptLines(dc,inputWidth);SelectObject(dc,oldFont);ReleaseDC(input,dc);
    int lineHeight=std::max(1L,metrics.tmHeight);
    int maxLines=std::clamp((height-Px(Header+Space*4+80))/lineHeight,1,MaxPromptLines);
    int lines=std::clamp(measuredLines,1,maxLines);
    int inputHeight=lines*lineHeight;
    int attachmentHeight=pendingAttachments.empty()?0:Px(40);
    int bodyHeight=std::max(inputHeight+Px(32),Px(64));
    int composerHeight=bodyHeight+attachmentHeight;
    layout.column={left,Px(Header),left+columnWidth,height-Px(Space)};
    layout.composer={left,height-Px(Space)-composerHeight,left+columnWidth,height-Px(Space)};
    layout.conversation={left,Px(Header),left+columnWidth,height};
    if(promptOnly&&!resizingLeftPanel&&EqualRect(&previousComposer,&layout.composer)&&EqualRect(&previousColumn,&layout.column))return;
    const UINT layoutFlags=SWP_NOZORDER|SWP_NOACTIVATE|(resizingLeftPanel?SWP_NOCOPYBITS:0);
    if(workspaceShown&&(!promptOnly||resizingLeftPanel)) {
        SetWindowPos(workspacePicker,nullptr,workspaceRight-Px(44),Px(Header+6),Px(36),Px(36),layoutFlags);
        SetWindowPos(workspaceTree,nullptr,sideWidth+Px(4),Px(Header+48),workspaceRight-sideWidth-Px(8),
            std::max(1,height-Px(Header+48)),layoutFlags);
        if(!promptOnly)RefreshWorkspaceTree();
    }
    if(chatsVisible&&(!promptOnly||resizingLeftPanel)) {
        SetWindowPos(chatList,nullptr,sideWidth+Px(4),Px(Header+48),chatsRight-sideWidth-Px(8),
            std::max(1,height-Px(Header+48)),layoutFlags);
        if(!promptOnly)SendMessageW(chatList,LB_SETITEMHEIGHT,0,Px(32));
    }
    const HWND watchControls[]{watchIntervalInput,watchConditionInput,watchActionInput,watchRepeatButton,watchStartButton};
    const int watchY[]{86,154,260,346,392};
    const int watchHeights[]{34,72,72,34,34};
    if(watchPanelVisible&&(!promptOnly||resizingLeftPanel)) {
        for(size_t index=0;index<std::size(watchControls);++index) {
            if(!promptOnly)SendMessageW(watchControls[index],WM_SETFONT,reinterpret_cast<WPARAM>(smallFont),FALSE);
            SetWindowPos(watchControls[index],nullptr,sideWidth+Px(12),Px(Header+watchY[index]),
                index==0?Px(96):watchPanelRight-sideWidth-Px(24),Px(watchHeights[index]),layoutFlags|(!promptOnly&&index==0?SWP_FRAMECHANGED:0));
            if(!promptOnly&&index==0) {
                const auto padding=SettingsFieldPadding(watchControls[index]);
                SendMessageW(watchControls[index],EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(padding,padding));
            }else if(!promptOnly&&index<=2)PadMultilineEdit(watchControls[index]);
        }
    }
    if(!promptOnly) {
    MoveWindow(historyButton,0,Px(Header+56),sideWidth,Px(56),TRUE);
    ShowWindow(chatList,chatsVisible?SW_SHOW:SW_HIDE);
    const bool showTree=workspaceShown&&!(workspaceOnly&&auxiliaryView);
    ShowWindow(workspaceTree,showTree?SW_SHOW:SW_HIDE);
    ShowWindow(workspacePicker,showTree?SW_SHOW:SW_HIDE);
    ShowWindow(input,panelOnly||auxiliaryView?SW_HIDE:SW_SHOW);
    ShowWindow(sendButton,panelOnly||auxiliaryView?SW_HIDE:SW_SHOW);
    if(panelOnly||auxiliaryView)ShowWindow(conversationScroll,SW_HIDE);
    SetWindowTextW(historyButton,chatsVisible?L"Close chats":L"Chats");
    for(auto control:watchControls)ShowWindow(control,watchPanelVisible?SW_SHOW:SW_HIDE);
    MoveWindow(workspaceButton,0,Px(Header+56*2),sideWidth,Px(56),TRUE);
    MoveWindow(terminalButton,0,Px(Header+56*3),sideWidth,Px(56),TRUE);
    MoveWindow(watchButton,0,Px(Header+56*4),sideWidth,Px(56),TRUE);
    MoveWindow(newButton,0,Px(Header),sideWidth,Px(56),TRUE);
    MoveWindow(settingsButton,0,height-Px(56),sideWidth,Px(56),TRUE);
    }
    SetWindowPos(conversationScroll,nullptr,layout.client.right-Px(18),layout.conversation.top,Px(16),
        std::max(1L,layout.conversation.bottom-layout.conversation.top),layoutFlags);
    int inputTop=layout.composer.top+attachmentHeight+(bodyHeight-inputHeight)/2;
    SetWindowPos(input,nullptr,left+Px(24),inputTop,inputWidth,inputHeight,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW);
    SetWindowPos(clearAttachmentsButton,nullptr,layout.composer.right-Px(48),layout.composer.top+Px(8),Px(32),Px(32),layoutFlags);
    ShowWindow(clearAttachmentsButton,pendingAttachments.empty()||panelOnly||auxiliaryView?SW_HIDE:SW_SHOW);
    SetWindowPos(sendButton,nullptr,layout.composer.right-Px(48),layout.composer.bottom-Px(48),Px(32),Px(32),layoutFlags);
    if(previewWindow) {
        if(previewActive)SetWindowPos(previewWindow,nullptr,contentLeft,Px(Header),width-contentLeft,height-Px(Header),layoutFlags);
        ShowWindow(previewWindow,previewActive&&!watchOnly?SW_SHOW:SW_HIDE);
    }
    if(terminalWindow) {
        int terminalLeft=contentLeft+(contentLeft==sideWidth?1:0);
        if(terminalActive)SetWindowPos(terminalWindow,nullptr,terminalLeft,Px(Header),width-terminalLeft,height-Px(Header),layoutFlags);
        ShowWindow(terminalWindow,terminalActive&&!watchOnly?SW_SHOW:SW_HIDE);
    }
    if(previousInput.right!=inputWidth||previousInput.bottom!=inputHeight) {
        RECT formatting{0,0,inputWidth,inputHeight};SendMessageW(input,EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&formatting));
        SendMessageW(input,EM_SCROLLCARET,0,0);
    }
    RedrawWindow(input,nullptr,nullptr,RDW_INVALIDATE|RDW_NOERASE);
    if(!promptOnly) {
    int size=Px(Header);
    auto positions=BeginDeferWindowPos(3);
    for(auto control:{minButton,maxButton,closeButton}) {
        int offset=control==minButton?3:control==maxButton?2:1;
        if(positions)positions=DeferWindowPos(positions,control,nullptr,width-size*offset,0,size,size,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS);
    }
    if(positions)EndDeferWindowPos(positions);
    else for(auto control:{minButton,maxButton,closeButton}){int offset=control==minButton?3:control==maxButton?2:1;SetWindowPos(control,nullptr,width-size*offset,0,size,size,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS);}
    const wchar_t* caption=IsZoomed(app)?L"Restore":L"Maximize";wchar_t previousCaption[32]{};GetWindowTextW(maxButton,previousCaption,32);
    if(std::wstring(previousCaption)!=caption)SetWindowTextW(maxButton,caption);
    for(auto control:{minButton,maxButton,closeButton})RedrawWindow(control,nullptr,nullptr,RDW_INVALIDATE|RDW_NOERASE|RDW_UPDATENOW);
    }
    UpdateWorkspaceScrollbar();
    InvalidateRect(app,nullptr,FALSE);
}
bool HitLeftPanelDivider(POINT point) {
    return leftPanelRight>sideWidth&&!workspaceOnly&&!watchOnly&&!chatsOnly&&MaxLeftPanelWidth(layout.client.right)>180&&
        point.y>=Px(Header)&&point.y<layout.client.bottom&&std::abs(point.x-leftPanelRight)<=Px(4);
}
void ResizeLeftPanel(int x) {
    int width=std::clamp(MulDiv(x-sideWidth-leftPanelDragOffset,96,dpi),180,MaxLeftPanelWidth(layout.client.right));
    if(Px(width)==leftPanelRight-sideWidth)return;
    workspaceView.width=width;
    Layout(true);
    RECT affected{sideWidth,Px(Header),layout.client.right,layout.client.bottom};
    RedrawWindow(app,&affected,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_NOERASE|RDW_UPDATENOW);
}
chat::SavedChat* ActiveChat() {
    auto item=std::find_if(savedHistory.chats.begin(),savedHistory.chats.end(),[](const auto& chat){return chat.id==savedHistory.activeId;});
    return item==savedHistory.chats.end()?nullptr:&*item;
}
void StyleWorkspaceTree() {
    constexpr COLORREF mask=RGB(255,0,255);
    int size=Px(18);
    auto icons=ImageList_Create(size,size,ILC_COLOR24|ILC_MASK,2,0);
    if(icons) {
        auto screen=GetDC(workspaceTree);auto dc=CreateCompatibleDC(screen);
        auto bitmap=CreateCompatibleBitmap(screen,size,size);
        if(dc&&bitmap) {
            auto font=CreateFontW(-Px(16),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,
                DEFAULT_CHARSET,0,0,NONANTIALIASED_QUALITY,0,L"bootstrap-icons");
            // The transparent folder slot keeps the native tree's layout consistent.
            for(int i=0;font&&i<2;++i) {
                auto previous=SelectObject(dc,bitmap);
                Fill(dc,{0,0,size,size},mask);
                if(i==WorkspaceFileIcon)Text(dc,L"\uf392",{0,0,size,size},font,RGB(160,174,188),
                    DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
                SelectObject(dc,previous);
                ImageList_AddMasked(icons,bitmap,mask);
            }
            if(font)DeleteObject(font);
        }
        if(bitmap)DeleteObject(bitmap);
        if(dc)DeleteDC(dc);
        ReleaseDC(workspaceTree,screen);
        if(ImageList_GetImageCount(icons)==2) {
            TreeView_SetImageList(workspaceTree,icons,TVSIL_NORMAL);
            if(workspaceIcons)ImageList_Destroy(workspaceIcons);
            workspaceIcons=icons;
        }else ImageList_Destroy(icons);
    }
    SendMessageW(workspaceTree,WM_SETFONT,reinterpret_cast<WPARAM>(smallFont),FALSE);
    TreeView_SetIndent(workspaceTree,Px(12));
    TreeView_SetItemHeight(workspaceTree,Px(24));
}
const wchar_t* DisclosureChevron(bool expanded) {return expanded?L"\uf282":L"\uf285";}
int WorkspaceRowStart(const RECT& label) {
    return label.left-(workspaceIcons?Px(18):0)-static_cast<int>(TreeView_GetIndent(workspaceTree));
}
bool WorkspaceFileHit(HTREEITEM item,const TVHITTESTINFO& hit) {
    if(hit.flags&(TVHT_ONITEM|TVHT_ONITEMRIGHT))return true;
    if(!item||!(hit.flags&TVHT_ONITEMINDENT))return false;
    TVITEMW data{};data.hItem=item;data.mask=TVIF_IMAGE;
    RECT label{};
    return TreeView_GetItem(workspaceTree,&data)&&data.iImage==WorkspaceFileIcon&&
        TreeView_GetItemRect(workspaceTree,item,&label,TRUE)&&hit.pt.x>=WorkspaceRowStart(label);
}
LRESULT DrawWorkspaceTree(NMTVCUSTOMDRAW& draw) {
    if(draw.nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;
    if(draw.nmcd.dwDrawStage!=CDDS_ITEMPREPAINT)return CDRF_DODEFAULT;
    auto item=reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec);
    RECT label{};
    if(!TreeView_GetItemRect(workspaceTree,item,&label,TRUE))return CDRF_DODEFAULT;
    wchar_t name[1024]{};
    TVITEMW data{};data.hItem=item;data.mask=TVIF_TEXT|TVIF_IMAGE|TVIF_CHILDREN|TVIF_STATE;
    data.pszText=name;data.cchTextMax=static_cast<int>(std::size(name));data.stateMask=TVIS_EXPANDED;
    if(!TreeView_GetItem(workspaceTree,&data))return CDRF_DODEFAULT;
    auto dc=draw.nmcd.hdc;
    RECT client{};GetClientRect(workspaceTree,&client);
    const bool selected=item==TreeView_GetSelection(workspaceTree);
    Fill(dc,{0,label.top,client.right,label.bottom},selected?RGB(48,59,69):Background);
    const int centerY=(label.top+label.bottom)/2,iconWidth=workspaceIcons?Px(18):0;
    const int rowStart=WorkspaceRowStart(label);
    const bool file=data.iImage==WorkspaceFileIcon;
    const int iconLeft=rowStart-Px(2);
    if(file&&workspaceIcons)ImageList_Draw(workspaceIcons,data.iImage,dc,iconLeft,centerY-Px(9),ILD_TRANSPARENT);
    if(data.cChildren) {
        int x=rowStart+Px(7);
        Text(dc,DisclosureChevron((data.state&TVIS_EXPANDED)!=0),
            {x-Px(7),label.top,x+Px(7),label.bottom},captionIconFont,Muted,
            DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    }
    const int textLeft=(file?iconLeft+iconWidth+Px(1):std::max(rowStart+Px(16),static_cast<int>(label.left)-iconWidth))+Px(3);
    Text(dc,name,{textLeft,label.top,client.right-Px(5),label.bottom},smallFont,Ink,
        DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    return CDRF_SKIPDEFAULT;
}
HTREEITEM AddWorkspaceItem(HTREEITEM parent,const std::wstring& label,int icon,bool expandable) {
    TVINSERTSTRUCTW entry{};
    entry.hParent=parent;entry.hInsertAfter=TVI_LAST;
    entry.item.mask=TVIF_TEXT|TVIF_CHILDREN|TVIF_IMAGE|TVIF_SELECTEDIMAGE;
    entry.item.pszText=const_cast<wchar_t*>(label.c_str());
    entry.item.iImage=entry.item.iSelectedImage=icon;
    entry.item.cChildren=expandable?1:0;
    return TreeView_InsertItem(workspaceTree,&entry);
}
void LoadWorkspaceChildren(HTREEITEM parent) {
    auto node=workspaceNodes.find(parent);
    if(node==workspaceNodes.end()||node->second.loaded)return;
    node->second.loaded=true;
    struct Entry {std::filesystem::path path;std::wstring name;bool folder,expandable;};
    std::vector<Entry> entries;
    std::error_code error;
    std::filesystem::directory_iterator it(node->second.path,error),end;
    for(;!error&&it!=end;it.increment(error)) {
        auto path=it->path();
        auto attributes=GetFileAttributesW(path.c_str());
        bool folder=attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY);
        entries.push_back({path,path.filename().wstring(),folder,folder&&!(attributes&FILE_ATTRIBUTE_REPARSE_POINT)});
    }
    std::sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){
        if(a.folder!=b.folder)return a.folder;
        return CompareStringOrdinal(a.name.c_str(),-1,b.name.c_str(),-1,TRUE)==CSTR_LESS_THAN;
    });
    for(const auto& entry:entries) {
        auto item=AddWorkspaceItem(parent,entry.name,entry.folder?WorkspaceFolderIcon:WorkspaceFileIcon,entry.expandable);
        if(item)workspaceNodes.emplace(item,WorkspaceNode{entry.path,!entry.expandable});
    }
    if(error)AddWorkspaceItem(parent,L"Folder unavailable",WorkspaceFileIcon,false);
    else if(entries.empty()) {
        if(!TreeView_GetParent(workspaceTree,parent))AddWorkspaceItem(parent,L"Empty folder",WorkspaceFileIcon,false);
        else {
            TVITEMW item{};item.hItem=parent;item.mask=TVIF_CHILDREN;item.cChildren=0;
            TreeView_SetItem(workspaceTree,&item);
        }
    }
}
void RestoreWorkspaceExpansion(HTREEITEM item) {
    auto node=workspaceNodes.find(item);
    if(node!=workspaceNodes.end()&&workspaceView.expanded.count(node->second.path))
        TreeView_Expand(workspaceTree,item,TVE_EXPAND);
}
void CaptureWorkspaceExpansion() {
    if(workspaceTreeRoot!=workspaceView.root)return;
    for(const auto& node:workspaceNodes) {
        if(TreeView_GetItemState(workspaceTree,node.first,TVIS_EXPANDED)&TVIS_EXPANDED)workspaceView.expanded.insert(node.second.path);
        else workspaceView.expanded.erase(node.second.path);
    }
}
void SaveInterfaceState(HWND window) {
    CaptureWorkspaceExpansion();
    chat::SaveWindowState(configDirectory,window,settingsLastTab,workspaceView);
}
void RefreshWorkspaceTree(bool reload) {
    if(!workspaceView.visible||!workspaceTree)return;
    auto chat=ActiveChat();
    std::filesystem::path root;
    if(chat)root=chat->workspace.empty()?configDirectory/L".workspace"/chat->id:chat->workspace;
    if(!reload&&root==workspaceTreeRoot&&TreeView_GetRoot(workspaceTree))return;
    std::filesystem::path selected;
    if(root==workspaceTreeRoot) {
        CaptureWorkspaceExpansion();
        auto selection=workspaceNodes.find(TreeView_GetSelection(workspaceTree));
        if(selection!=workspaceNodes.end())selected=selection->second.path;
    }
    if(root!=workspaceView.root) {
        workspaceView.root=root;
        workspaceView.expanded.clear();
        if(!root.empty())workspaceView.expanded.insert(root);
        SetTimer(app,WindowPlacementTimer,350,nullptr);
    }
    workspaceTreeRoot=root;
    SendMessageW(workspaceTree,WM_SETREDRAW,FALSE,0);
    TreeView_DeleteAllItems(workspaceTree);
    workspaceNodes.clear();
    if(!root.empty()) {
        auto label=root.filename().wstring();
        if(label.empty())label=root.wstring();
        auto item=AddWorkspaceItem(TVI_ROOT,label,WorkspaceFolderIcon,true);
        if(item) {
            workspaceNodes.emplace(item,WorkspaceNode{root});
            RestoreWorkspaceExpansion(item);
            auto selection=std::find_if(workspaceNodes.begin(),workspaceNodes.end(),[&](const auto& node){return node.second.path==selected;});
            TreeView_SelectItem(workspaceTree,selection!=workspaceNodes.end()?selection->first:item);
        }
    }
    SendMessageW(workspaceTree,WM_SETREDRAW,TRUE,0);
    InvalidateRect(workspaceTree,nullptr,TRUE);
}
void ShowWorkspace(bool visible) {
    watchPanelVisible=false;
    chatsVisible=false;
    workspaceView.visible=visible;
    if(visible)RefreshWorkspaceTree(true);
    Layout();
    SetTimer(app,WindowPlacementTimer,350,nullptr);
    SetFocus(visible?workspaceTree:workspaceButton);
}
bool PreviewHasEdits() {
    return previewDocument&&previewEdit&&!loadingPreviewText&&SendMessageW(previewEdit,EM_GETMODIFY,0,0)!=0;
}
bool ConfirmPreviewChanges() {
    if(!PreviewHasEdits())return true;
    auto prompt=L"Save changes to "+previewTitle+L"?";
    auto choice=ShowModalMessage(app,prompt.c_str(),L"Unsaved changes",MB_YESNOCANCEL);
    return choice==IDNO||(choice==IDYES&&SavePreviewDocument());
}
bool CloseWorkspacePreview() {
    if(!ConfirmPreviewChanges())return false;
    previewActive=false;
    previewImage.reset();
    previewDocument.reset();
    return true;
}
void ShowTerminal(HWND owner) {
    if(!CloseWorkspacePreview())return;
    if(!terminalWindow)terminalWindow=chat::CreateTerminalView(owner,GetModuleHandleW(nullptr));
    if(!terminalWindow){ShowModalMessage(owner,L"Could not open the terminal.",L"Terminal",MB_OK|MB_ICONERROR);return;}
    try {
        auto directory=configDirectory;
        if(const auto item=ActiveChat())directory=item->workspace.empty()?chat::ChatWorkspace(configDirectory,item->id):item->workspace;
        chatsVisible=false;watchPanelVisible=false;terminalActive=true;Layout();chat::OpenTerminalSession(terminalWindow,directory,configDirectory);SetFocus(terminalWindow);
    }catch(const std::exception& error){ShowModalMessage(owner,chat::Wide(error.what()).c_str(),L"Terminal",MB_OK|MB_ICONERROR);}
}
void ChooseWorkspace(HWND owner) {
    StopWatch();
    try {
        if(!historyWritable)throw std::runtime_error("Chat history is unavailable, so a workspace choice cannot be saved.");
        auto item=ActiveChat();
        if(!item)throw std::runtime_error("No active chat.");
        auto id=item->id;
        auto current=item->workspace.empty()?chat::ChatWorkspace(configDirectory,id):item->workspace;
        auto check=[](HRESULT result){if(FAILED(result))throw std::runtime_error("Could not select a workspace folder.");};
        check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE));
        struct ComScope { ~ComScope(){CoUninitialize();} } com;
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        check(CoCreateInstance(__uuidof(FileOpenDialog),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)));
        FILEOPENDIALOGOPTIONS options{};
        check(dialog->GetOptions(&options));
        check(dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR));
        check(dialog->SetTitle(L"Choose chat workspace"));
        check(dialog->SetOkButtonLabel(L"Select Folder"));
        Microsoft::WRL::ComPtr<IShellItem> folder;
        if(SUCCEEDED(SHCreateItemFromParsingName(current.c_str(),nullptr,IID_PPV_ARGS(&folder))))dialog->SetFolder(folder.Get());
        auto result=dialog->Show(owner);
        if(result==HRESULT_FROM_WIN32(ERROR_CANCELLED))return;
        check(result);
        check(dialog->GetResult(folder.ReleaseAndGetAddressOf()));
        PWSTR selected=nullptr;
        check(folder->GetDisplayName(SIGDN_FILESYSPATH,&selected));
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(selected,CoTaskMemFree);
        item=ActiveChat();
        if(!item||item->id!=id)return;
        if(item->workspace!=path.get()&&!CloseWorkspacePreview())return;
        auto previous=item->workspace;
        item->workspace=path.get();
        try {chat::SaveChatHistory(configDirectory,savedHistory);}
        catch(...) {item->workspace=std::move(previous);throw;}
        Layout();
    }catch(const std::exception& error){ShowModalMessage(owner,chat::Wide(error.what()).c_str(),L"Workspace",MB_OK|MB_ICONERROR);}
}
void RefreshChatList() {
    if(!chatList||!chatsVisible)return;
    auto top=SendMessageW(chatList,LB_GETTOPINDEX,0,0);
    SendMessageW(chatList,WM_SETREDRAW,FALSE,0);
    SendMessageW(chatList,LB_RESETCONTENT,0,0);
    for(const auto& item:savedHistory.chats) {
        auto index=SendMessageW(chatList,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.title.c_str()));
        if(index>=0&&item.id==savedHistory.activeId)SendMessageW(chatList,LB_SETCURSEL,index,0);
    }
    if(top>0&&!savedHistory.chats.empty())SendMessageW(chatList,LB_SETTOPINDEX,std::min(static_cast<size_t>(top),savedHistory.chats.size()-1),0);
    SendMessageW(chatList,WM_SETREDRAW,TRUE,0);
    InvalidateRect(chatList,nullptr,TRUE);
}
void PersistChat() {
    try {
        if(savedHistory.activeId.empty()) {
            auto item=chat::NewSavedChat(configDirectory,savedHistory);savedHistory.activeId=item.id;savedHistory.chats.insert(savedHistory.chats.begin(),std::move(item));
        }
        for(auto& item:savedHistory.chats)if(item.id==savedHistory.activeId) {
            item.messages=messages;item.context=apiHistory;
            int length=GetWindowTextLengthW(input);std::wstring draft(length+1,L'\0');GetWindowTextW(input,draft.data(),length+1);draft.resize(length);item.draft=std::move(draft);
            for(const auto& m:messages)if(m.role==L"user"){item.title=m.text.substr(0,80);break;}
            std::replace(item.title.begin(),item.title.end(),L'\n',L' ');std::replace(item.title.begin(),item.title.end(),L'\r',L' ');
        }
        if(historyWritable)chat::SaveChatHistory(configDirectory,savedHistory);
        RefreshChatList();
    }catch(const std::exception& error){historyError=chat::Wide(error.what());PostMessageW(app,WM_APP+2,0,0);}
}
void OpenChat(size_t index) {
    if(index>=savedHistory.chats.size())return;
    auto id=savedHistory.chats[index].id;
    if(id==savedHistory.activeId) {
        if(chatsOnly){chatsVisible=false;workspaceView.visible=false;Layout();SetFocus(input);}
        return;
    }
    if(!CloseWorkspacePreview())return;
    terminalActive=false;
    StopWatch();
    if(busy)StopAgent();else PersistChat();
    ++generation;streamingMessage.reset();currentPrompt.reset();activeStep.reset();pendingAttachments.clear();
    for(const auto& item:savedHistory.chats)if(item.id==id) {
        messages=item.messages;apiHistory=item.context;restoringChat=true;SetWindowTextW(input,item.draft.c_str());restoringChat=false;break;
    }
    if(chatsOnly){chatsVisible=false;workspaceView.visible=false;}
    textAnchor=textEnd={};savedHistory.activeId=id;scroll=1000000;PersistChat();Layout();
    SetFocus(chatsVisible?chatList:input);
}
void DeleteChat(size_t index) {
    if(index>=savedHistory.chats.size())return;
    if(!historyWritable){ShowModalMessage(app,L"History could not be loaded. Repair chat-history.json and restart before deleting saved chats.",L"Chat history",MB_OK|MB_ICONERROR);return;}
    auto id=savedHistory.chats[index].id;bool active=id==savedHistory.activeId;
    if(active&&!CloseWorkspacePreview())return;
    if(active)StopWatch();
    if(active&&busy)StopAgent();else PersistChat();
    try {
        auto updated=savedHistory;
        updated.chats.erase(std::remove_if(updated.chats.begin(),updated.chats.end(),[&](const auto& item){return item.id==id;}),updated.chats.end());
        if(active) {
            if(updated.chats.empty())updated.chats.push_back(chat::NewSavedChat(configDirectory,updated));
            updated.activeId=updated.chats.front().id;
        }
        chat::SaveChatHistory(configDirectory,updated);
        savedHistory=std::move(updated);
        if(active) {
            ++generation;streamingMessage.reset();currentPrompt.reset();activeStep.reset();pendingAttachments.clear();
            for(const auto& item:savedHistory.chats)if(item.id==savedHistory.activeId){messages=item.messages;apiHistory=item.context;restoringChat=true;SetWindowTextW(input,item.draft.c_str());restoringChat=false;break;}
            textAnchor=textEnd={};scroll=1000000;SetFocus(chatsVisible?chatList:input);
        }
        RefreshChatList();Layout();
    }catch(const std::exception& error){ShowModalMessage(app,chat::Wide(error.what()).c_str(),L"Could not delete chat",MB_OK|MB_ICONERROR);}
}
void ToggleChatsPanel() {
    if(!CloseWorkspacePreview())return;
    terminalActive=false;
    watchPanelVisible=false;
    chatsVisible=!chatsVisible;
    Layout();
    RefreshChatList();
    SetFocus(chatsVisible?chatList:IsWindowVisible(input)?input:workspaceTree);
}
LRESULT CALLBACK ChatListProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR) {
    if(message==WM_LBUTTONUP&&chatsOnly) {
        auto result=DefSubclassProc(window,message,wParam,lParam);
        if(chatsOnly) {
            auto index=SendMessageW(window,LB_ITEMFROMPOINT,0,lParam);
            RECT row{};
            POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
            if(!HIWORD(index)&&SendMessageW(window,LB_GETITEMRECT,LOWORD(index),reinterpret_cast<LPARAM>(&row))!=LB_ERR&&PtInRect(&row,point))
                OpenChat(LOWORD(index));
        }
        return result;
    }
    if(message==WM_KEYDOWN&&(wParam==VK_DELETE||wParam==VK_RETURN)) {
        auto index=SendMessageW(window,LB_GETCURSEL,0,0);
        if(index!=LB_ERR){if(wParam==VK_DELETE)DeleteChat(index);else OpenChat(index);}
        return 0;
    }
    if(message==WM_CONTEXTMENU) {
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        LRESULT index;
        if(point.x==-1&&point.y==-1) {
            index=SendMessageW(window,LB_GETCURSEL,0,0);
            RECT row{};
            if(index==LB_ERR||SendMessageW(window,LB_GETITEMRECT,index,reinterpret_cast<LPARAM>(&row))==LB_ERR)return 0;
            point={row.left+Px(12),row.bottom};ClientToScreen(window,&point);
        }else {
            auto local=point;ScreenToClient(window,&local);
            auto hit=SendMessageW(window,LB_ITEMFROMPOINT,0,MAKELPARAM(local.x,local.y));
            if(HIWORD(hit))return 0;
            index=LOWORD(hit);
            RECT row{};
            if(SendMessageW(window,LB_GETITEMRECT,index,reinterpret_cast<LPARAM>(&row))==LB_ERR||!PtInRect(&row,local))return 0;
        }
        auto menu=CreatePopupMenu();
        AppendMenuW(menu,MF_STRING,1,L"Delete chat");
        auto choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,app,nullptr);
        DestroyMenu(menu);
        if(choice==1)DeleteChat(static_cast<size_t>(index));
        return 0;
    }
    return DefSubclassProc(window,message,wParam,lParam);
}
void Reset() {
    if(!CloseWorkspacePreview())return;
    terminalActive=false;
    watchPanelVisible=false;
    if(workspaceOnly||chatsOnly){workspaceView.visible=false;chatsVisible=false;}
    StopWatch();
    if(busy)StopAgent();else PersistChat();
    worker->Cancel();++generation;busy=false;streamingMessage.reset();currentPrompt.reset();activeStep.reset();messages.clear();apiHistory.clear();textAnchor=textEnd={};scroll=0;
    pendingAttachments.clear();
    SetWindowTextW(sendButton,L"Send message");InvalidateRect(sendButton,nullptr,TRUE);
    restoringChat=true;SetWindowTextW(input,L"");restoringChat=false;savedHistory.activeId.clear();PersistChat();Layout();SetFocus(input);
}
void InitModalChrome(HWND window,const wchar_t* title,int contentWidth,int contentHeight,bool centerOnMonitor=false);
int ShowModalMessage(HWND owner,const wchar_t* text,const wchar_t* title,UINT type);
LRESULT CALLBACK ButtonProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam);
std::wstring ControlText(HWND window,int id) {
    HWND control=GetDlgItem(window,id);int length=GetWindowTextLengthW(control);
    std::wstring value(length+1,L'\0');GetWindowTextW(control,value.data(),length+1);value.resize(length);return value;
}
std::wstring NormalizeLineBreaks(const std::wstring& text,bool windows) {
    std::wstring result;
    result.reserve(text.size());
    for(size_t index=0;index<text.size();++index) {
        wchar_t ch=text[index];
        if(ch==L'\r'||ch==L'\n') {
            if(ch==L'\r'&&index+1<text.size()&&text[index+1]==L'\n')++index;
            if(windows)result+=L'\r';
            result+=L'\n';
        }else result+=ch;
    }
    return result;
}
std::wstring EditorJson(const nlohmann::json& value) {
    return NormalizeLineBreaks(chat::Wide(value.dump(2)),true);
}
struct McpEditorState {
    std::future<std::wstring> check;
    std::shared_ptr<chat::Cancellation> cancel;
    std::map<std::string,nlohmann::json> environment;
    bool environmentChanged=false;
    ~McpEditorState(){if(cancel)cancel->Cancel();}
};
constexpr int McpEnvServer=206,McpEnvName=207,McpEnvValue=208,McpEnvSet=209,McpEnvRemove=210,McpEnvNames=211;
nlohmann::json McpDraft(HWND page) {
    auto config=nlohmann::json::parse(chat::Utf8(ControlText(page,201)),nullptr,false);
    if(config.is_discarded())throw std::runtime_error("Invalid MCP JSON. Check quotes, commas, and braces.");
    chat::ValidateMcpConfig(config);
    auto state=reinterpret_cast<McpEditorState*>(GetWindowLongPtrW(page,DWLP_USER));
    for(auto& server:config["mcpServers"].items()) {
        auto saved=state->environment.find(server.key());
        if(saved==state->environment.end())continue;
        auto env=saved->second;
        if(server.value().contains("env"))env.update(server.value()["env"]);
        server.value()["env"]=std::move(env);
    }
    chat::ValidateMcpConfig(config);
    return config;
}
void RefreshMcpEnvServers(HWND page,const McpEditorState& state,const nlohmann::json& json);
void ShowMcpDraft(HWND page,McpEditorState& state,nlohmann::json config) {
    state.environment.clear();
    for(auto& server:config["mcpServers"].items()) {
        auto& definition=server.value();
        if(definition.contains("env")) {
            state.environment.emplace(server.key(),std::move(definition["env"]));
            definition.erase("env");
        }
    }
    SetDlgItemTextW(page,201,EditorJson(config).c_str());
    RefreshMcpEnvServers(page,state,config);
}
void ShowMcpEnvNames(HWND page,const McpEditorState& state) {
    auto found=state.environment.find(chat::Utf8(ControlText(page,McpEnvServer)));
    auto combo=GetDlgItem(page,McpEnvName);
    auto previous=ControlText(page,McpEnvName);
    SendMessageW(combo,CB_RESETCONTENT,0,0);
    if(found!=state.environment.end())for(const auto& variable:found->second.items()) {
        auto name=chat::Wide(variable.key());
        SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name.c_str()));
    }
    SetWindowTextW(combo,previous.c_str());
    auto count=found==state.environment.end()?0:found->second.size();
    auto status=std::to_wstring(count)+(count==1?L" variable set. ":L" variables set. ")+L"Type a new name or select one from the list.";
    SetDlgItemTextW(page,McpEnvNames,status.c_str());
}
void RefreshMcpEnvServers(HWND page,const McpEditorState& state,const nlohmann::json& json) {
    auto combo=GetDlgItem(page,McpEnvServer);
    auto previous=ControlText(page,McpEnvServer);
    SendMessageW(combo,CB_RESETCONTENT,0,0);
    WPARAM selected=0;
    if(json.is_object()&&json.contains("mcpServers")&&json["mcpServers"].is_object()) {
        for(const auto& server:json["mcpServers"].items()) {
            if(!server.value().is_object()||server.value().contains("command")==server.value().contains("url"))continue;
            auto name=chat::Wide(server.key());
            auto index=SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name.c_str()));
            if(index>=0&&name==previous)selected=static_cast<WPARAM>(index);
        }
    }
    SendMessageW(combo,CB_SETCURSEL,selected,0);
    ShowMcpEnvNames(page,state);
}
void EditMcpEnvironment(HWND page,McpEditorState& state,bool remove) {
    const auto server=chat::Utf8(ControlText(page,McpEnvServer));
    const auto name=ControlText(page,McpEnvName);
    const auto value=ControlText(page,McpEnvValue);
    if(server.empty())throw std::runtime_error("Choose a server with a command or URL in the MCP JSON editor.");
    if(name.empty()||name.find_first_of(L"=\r\n")!=name.npos)throw std::runtime_error("Enter a valid environment variable name.");
    if(!remove&&value.empty())throw std::runtime_error("Enter the environment variable value.");
    auto config=McpDraft(page);
    auto& definition=config["mcpServers"].at(server);
    auto env=definition.value("env",nlohmann::json::object());
    bool replaced=false;
    for(auto entry=env.begin();entry!=env.end();) {
        if(_wcsicmp(chat::Wide(entry.key()).c_str(),name.c_str())==0){entry=env.erase(entry);replaced=true;}
        else ++entry;
    }
    if(remove&&!replaced)throw std::runtime_error("Choose an existing variable to remove.");
    if(!remove)env[chat::Utf8(name)]=chat::Utf8(value);
    definition["env"]=std::move(env);
    chat::ValidateMcpConfig(config);
    ShowMcpDraft(page,state,std::move(config));
    state.environmentChanged=true;
    SetDlgItemTextW(page,McpEnvName,L"");
    SetDlgItemTextW(page,McpEnvValue,L"");
    SetDlgItemTextW(page,202,remove?L"Variable removed from the draft. Click Save to keep the change.":L"Variable set for this server. Test connections or click Save to keep it.");
}
INT_PTR CALLBACK McpSettingsProc(HWND window,UINT message,WPARAM wParam,LPARAM) {
    auto state=reinterpret_cast<McpEditorState*>(GetWindowLongPtrW(window,DWLP_USER));
    if(message==WM_INITDIALOG) {
        SetWindowTextW(window,L"MCP");
        auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
        auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int id,int x,int y,int w,int h) {
            auto child=CreateWindowExW((style&WS_BORDER)?WS_EX_CLIENTEDGE:0,type,text,WS_CHILD|WS_VISIBLE|style,scale(x),scale(y),scale(w),scale(h),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(id==201?codeFont:bodyFont),TRUE);return child;
        };
        control(L"STATIC",L"Configure MCP servers as JSON. Set secrets below.\nFor HTTP headers, use references such as Bearer ${env:TOKEN}.",0,0,24,12,592,48);
        auto editor=control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|WS_VSCROLL|WS_HSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_AUTOHSCROLL|ES_WANTRETURN,201,24,64,592,164);
        SendMessageW(editor,EM_SETLIMITTEXT,256*1024,0);
        control(L"EDIT",L"Use Test connections to discover available tools.",WS_BORDER|ES_MULTILINE|ES_READONLY|WS_VSCROLL,202,24,236,592,56);
        control(L"BUTTON",L"Test connections",WS_TABSTOP,203,24,300,156,32);
        control(L"BUTTON",L"Example",WS_TABSTOP,204,192,300,100,32);
        control(L"BUTTON",L"Disable",WS_TABSTOP,205,300,300,84,32);
        control(L"STATIC",L"Environment variables",0,0,24,348,592,24);
        control(L"STATIC",L"Server",0,0,24,376,136,22);
        control(L"STATIC",L"Variable name",0,0,170,376,156,22);
        control(L"STATIC",L"Secret value",0,0,336,376,126,22);
        control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,McpEnvServer,24,400,136,160);
        auto names=control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWN|CBS_AUTOHSCROLL|WS_VSCROLL,McpEnvName,170,400,156,200);
        SendMessageW(names,CB_SETDROPPEDWIDTH,scale(250),0);
        auto secret=control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD,McpEnvValue,336,400,126,32);
        SendMessageW(secret,EM_SETPASSWORDCHAR,0x25cf,0);
        control(L"BUTTON",L"Set",WS_TABSTOP,McpEnvSet,472,400,58,32);
        control(L"BUTTON",L"Remove",WS_TABSTOP,McpEnvRemove,540,400,76,32);
        control(L"STATIC",L"Values are encrypted on save.",SS_ENDELLIPSIS,McpEnvNames,24,438,592,24);
        control(L"BUTTON",L"Save",WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,396,378,100,32);
        control(L"BUTTON",L"Cancel",WS_TABSTOP,IDCANCEL,506,378,110,32);
        nlohmann::json config={{"mcpServers",nlohmann::json::object()}};
        try{config=chat::LoadMcpConfig(configDirectory);}catch(const std::exception& error){SetDlgItemTextW(window,202,chat::Wide(error.what()).c_str());}
        state=new McpEditorState;SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
        SetDlgItemTextW(window,205,config.value("enabled",true)?L"Disable":L"Enable");
        ShowMcpDraft(window,*state,std::move(config));
        SetFocus(editor);return FALSE;
    }
    if(message==WM_COMMAND) {
        auto id=LOWORD(wParam);
        if(id==201&&HIWORD(wParam)==EN_CHANGE) {
            auto config=nlohmann::json::parse(chat::Utf8(ControlText(window,201)),nullptr,false);
            if(config.is_object()&&(!config.contains("enabled")||config["enabled"].is_boolean()))SetDlgItemTextW(window,205,config.value("enabled",true)?L"Disable":L"Enable");
            if(state)RefreshMcpEnvServers(window,*state,config);
            return TRUE;
        }
        if(id==McpEnvServer&&HIWORD(wParam)==CBN_SELCHANGE) {
            SetDlgItemTextW(window,McpEnvName,L"");
            SetDlgItemTextW(window,McpEnvValue,L"");
            ShowMcpEnvNames(window,*state);
            return TRUE;
        }
        if(id==McpEnvName&&HIWORD(wParam)==CBN_SELCHANGE) {
            SetDlgItemTextW(window,McpEnvValue,L"");
            return TRUE;
        }
        if(id==McpEnvSet||id==McpEnvRemove) {
            try{EditMcpEnvironment(window,*state,id==McpEnvRemove);}
            catch(const std::exception& error){SetDlgItemTextW(window,202,chat::Wide(error.what()).c_str());}
            return TRUE;
        }
        if(id==IDCANCEL||id==IDOK){SendMessageW(GetParent(window),WM_COMMAND,id,0);return TRUE;}
        if(id==204) {
            if(ControlText(window,201)!=L"{\r\n  \"mcpServers\": {}\r\n}"&&ControlText(window,201)!=L"{\n  \"mcpServers\": {}\n}"&&ShowModalMessage(window,L"Replace the current editor text with disabled example servers?",L"MCP example",MB_YESNO|MB_ICONQUESTION)!=IDYES)return TRUE;
            state->environment.clear();
            SetDlgItemTextW(window,201,LR"({
  "mcpServers": {
    "local-example": {
      "enabled": false,
      "command": "node.exe",
      "args": ["C:\\path\\to\\server.js"],
      "env": {},
      "cwd": "."
    },
    "remote-example": {
      "enabled": false,
      "url": "https://example.com/mcp",
      "headers": {"Authorization": "Bearer YOUR_TOKEN"}
    }
  }
})");
            RefreshMcpEnvServers(window,*state,nlohmann::json::parse(chat::Utf8(ControlText(window,201)),nullptr,false));
            return TRUE;
        }
        if(id==203||id==205) {
            try {
                auto config=McpDraft(window);
                if(id==205){bool enabled=!config.value("enabled",true);config["enabled"]=enabled;chat::SaveMcpConfig(configDirectory,config);ShowMcpDraft(window,*state,std::move(config));state->environmentChanged=false;SetDlgItemTextW(window,205,enabled?L"Disable":L"Enable");SetDlgItemTextW(window,202,enabled?L"MCP enabled for new prompts. Saved servers retained.":L"MCP disabled for new prompts. Saved servers retained.");return TRUE;}
                if(state->check.valid())return TRUE;
                state->cancel=std::make_shared<chat::Cancellation>();auto cancel=state->cancel;
                state->check=std::async(std::launch::async,[config,cancel] {
                    std::wstring result;
                    try {
                        chat::McpClient client(config,configDirectory,*cancel,[&](const std::wstring& text){result+=text+L"\r\n";});
                        for(const auto& definition:client.Definitions()) {
                            auto tool=nlohmann::json::parse(definition);result+=L"  "+chat::Wide(client.Label(tool["function"]["name"].get<std::string>()))+L"\r\n";
                        }
                        if(result.empty())result=L"No enabled MCP servers configured.";
                    }catch(const std::exception& error){result+=chat::Wide(error.what());}
                    return result;
                });
                for(int field:{203,IDOK,201,204,205,McpEnvServer,McpEnvName,McpEnvValue,McpEnvSet,McpEnvRemove})EnableWindow(GetDlgItem(window,field),FALSE);
                SetDlgItemTextW(window,202,L"Connecting to MCP servers...");SetTimer(window,1,100,nullptr);
            }catch(const std::exception& error){SetDlgItemTextW(window,202,chat::Wide(error.what()).c_str());}
            return TRUE;
        }
    }
    if(message==WM_TIMER&&state&&state->check.valid()&&state->check.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        auto result=state->check.get();SetDlgItemTextW(window,202,result.c_str());KillTimer(window,1);
        for(int id:{203,IDOK,201,204,205,McpEnvServer,McpEnvName,McpEnvValue,McpEnvSet,McpEnvRemove})EnableWindow(GetDlgItem(window,id),TRUE);return TRUE;
    }
    if(message==WM_CLOSE){SendMessageW(GetParent(window),WM_COMMAND,IDCANCEL,0);return TRUE;}
    if(message==WM_DESTROY){KillTimer(window,1);SetWindowLongPtrW(window,DWLP_USER,0);delete state;return TRUE;}
    if(message==WM_CTLCOLORDLG||message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT) {
        HDC dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,Surface);return reinterpret_cast<INT_PTR>(surfaceBrush);
    }
    return FALSE;
}
struct ModelResult {std::vector<std::string> models;std::wstring error;};
void ShowProviderError(HWND owner,const std::wstring& error);
struct SettingsState {
    std::future<ModelResult> request;
    std::shared_ptr<chat::Cancellation> cancel;
    unsigned revision=0,issued=0;
    ULONGLONG due=0;
    bool pending=false;
    bool applyingPreset=false;
    std::wstring error;
    ~SettingsState(){if(cancel)cancel->Cancel();}
};
void QueueModels(HWND window,SettingsState& state) {
    if(state.applyingPreset)return;
    state.error.clear();EnableWindow(GetDlgItem(window,116),FALSE);
    ++state.revision;if(state.cancel)state.cancel->Cancel();
    state.pending=true;state.due=GetTickCount64()+600;
    auto selected=ControlText(window,103);
    SendDlgItemMessageW(window,103,CB_RESETCONTENT,0,0);SetDlgItemTextW(window,103,selected.c_str());
    SetDlgItemTextW(window,104,L"Loading models...");SetTimer(window,1,100,nullptr);
}
INT_PTR CALLBACK ProviderSettingsProc(HWND window,UINT message,WPARAM wParam,LPARAM) {
    auto state=reinterpret_cast<SettingsState*>(GetWindowLongPtrW(window,DWLP_USER));
    if(message==WM_INITDIALOG) {
        SetWindowTextW(window,L"Provider");
        auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
        auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int id,int x,int y,int width,int height) {
            HWND child=CreateWindowExW((style&WS_BORDER)?WS_EX_CLIENTEDGE:0,type,text,WS_CHILD|WS_VISIBLE|style,scale(x),scale(y),scale(width),scale(height),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);return child;
        };
        control(L"STATIC",L"Chat completions URL",0,0,24,20,400,24);
        control(L"BUTTON",L"Provider type",WS_TABSTOP,115,440,14,176,28);
        control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,101,24,48,592,30);
        control(L"STATIC",L"API key (optional for local endpoints)",0,0,24,92,592,24);
        auto key=control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD,102,24,120,400,30);
        SendMessageW(key,EM_SETPASSWORDCHAR,0x25cf,0);
        control(L"STATIC",L"Auth header",0,0,440,92,176,24);
        auto auth=control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWN|CBS_AUTOHSCROLL|WS_VSCROLL,111,440,120,176,180);
        for(auto name:{L"auto",L"Authorization",L"api-key",L"Ocp-Apim-Subscription-Key",L"none"})SendMessageW(auth,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        control(L"STATIC",L"Models URL (optional; leave blank for automatic discovery)",0,0,24,164,592,24);
        control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,112,24,192,592,30);
        control(L"STATIC",L"Model or Azure deployment name",0,0,24,236,592,24);
        auto model=control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWN|CBS_AUTOHSCROLL|WS_VSCROLL,103,24,264,400,180);
        (void)model;
        control(L"STATIC",L"Token limit field",0,0,440,236,176,24);
        auto tokenField=control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,113,440,264,176,180);
        for(auto name:{L"max_tokens",L"max_completion_tokens",L"none"})SendMessageW(tokenField,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        control(L"BUTTON",L"Request token usage in stream (disable if unsupported)",WS_TABSTOP|BS_AUTOCHECKBOX,114,24,422,592,32);
        control(L"EDIT",L"Enter a provider URL to load available models.",ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|WS_VSCROLL,104,24,306,456,52);
        auto details=control(L"BUTTON",L"Error details",WS_TABSTOP,116,496,306,120,30);EnableWindow(details,FALSE);
        control(L"STATIC",L"Max model turns (1-100)",0,0,24,360,280,24);
        control(L"EDIT",L"8",WS_TABSTOP|WS_BORDER|ES_NUMBER,108,24,388,280,30);
        control(L"STATIC",L"Max tool calls (1-1000)",0,0,336,360,280,24);
        control(L"EDIT",L"16",WS_TABSTOP|WS_BORDER|ES_NUMBER,109,336,388,280,30);
        control(L"BUTTON",L"Save",WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,396,444,100,32);
        control(L"BUTTON",L"Cancel",WS_TABSTOP,IDCANCEL,506,444,110,32);
        chat::Config config;
        try{config=chat::LoadConfig(configDirectory,false);}catch(...){ShowModalMessage(window,L"Saved settings could not be loaded. Enter the provider details to replace them.",L"Settings",MB_OK|MB_ICONINFORMATION);}
        SetDlgItemTextW(window,101,chat::Wide(config.url).c_str());SetDlgItemTextW(window,102,chat::Wide(config.key).c_str());SetDlgItemTextW(window,103,chat::Wide(config.model).c_str());
        SetDlgItemTextW(window,111,chat::Wide(config.authHeader).c_str());SetDlgItemTextW(window,112,chat::Wide(config.modelsUrl).c_str());
        SendDlgItemMessageW(window,113,CB_SETCURSEL,config.tokenLimitField=="max_completion_tokens"?1:config.tokenLimitField=="none"?2:0,0);CheckDlgButton(window,114,config.streamUsage?BST_CHECKED:BST_UNCHECKED);
        SetDlgItemInt(window,108,config.maxModelTurns,FALSE);SetDlgItemInt(window,109,config.maxToolCalls,FALSE);
        state=new SettingsState;SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
        if(!config.url.empty())QueueModels(window,*state);
        SetFocus(GetDlgItem(window,101));return FALSE;
    }
    if(message==WM_TIMER&&wParam==1&&state) {
        if(state->request.valid()) {
            if(state->request.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return TRUE;
            auto result=state->request.get();
            if(state->issued==state->revision) {
                auto selected=ControlText(window,103);
                SendDlgItemMessageW(window,103,CB_RESETCONTENT,0,0);
                for(const auto& model:result.models){auto wide=chat::Wide(model);SendDlgItemMessageW(window,103,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(wide.c_str()));}
                if(selected.empty()&&!result.models.empty())selected=chat::Wide(result.models.front());
                auto index=SendDlgItemMessageW(window,103,CB_FINDSTRINGEXACT,static_cast<WPARAM>(-1),reinterpret_cast<LPARAM>(selected.c_str()));
                if(index!=CB_ERR)SendDlgItemMessageW(window,103,CB_SETCURSEL,index,0);else SetDlgItemTextW(window,103,selected.c_str());
                SetDlgItemTextW(window,104,result.error.empty()?L"Select an available model. Click Save to keep your selection.":result.error.c_str());
                state->error=result.error;EnableWindow(GetDlgItem(window,116),!state->error.empty());
            }
        }
        if(state->pending&&GetTickCount64()>=state->due) {
            state->pending=false;
            chat::Config config;config.url=chat::Utf8(ControlText(window,101));config.key=chat::Utf8(ControlText(window,102));config.authHeader=chat::Utf8(ControlText(window,111));config.modelsUrl=chat::Utf8(ControlText(window,112));
            state->issued=state->revision;state->cancel=std::make_shared<chat::Cancellation>();auto cancel=state->cancel;
            try {
                state->request=std::async(std::launch::async,[config,cancel] {
                    ModelResult result;try{result.models=chat::FetchModels(config,*cancel);}catch(const std::exception& error){result.error=chat::Wide(error.what());}catch(...){result.error=L"Could not load models. You can enter a model ID manually.";}return result;
                });
            }catch(...){SetDlgItemTextW(window,104,L"Could not start loading models. You can enter a model ID manually.");}
        }
        if(!state->pending&&!state->request.valid())KillTimer(window,1);
        return TRUE;
    }
    if(message==WM_COMMAND) {
        if(state&&LOWORD(wParam)==116&&HIWORD(wParam)==BN_CLICKED){ShowProviderError(window,state->error);return TRUE;}
        if(state&&LOWORD(wParam)==115&&HIWORD(wParam)==BN_CLICKED) {
            struct Preset {const wchar_t* name;const wchar_t* url;const wchar_t* example;const wchar_t* auth;const wchar_t* model;const wchar_t* hint;bool usage;};
            const Preset presets[]{
                {L"OpenRouter",L"https://openrouter.ai/api/v1/chat/completions",L"",L"Authorization",L"openrouter/auto",L"Enter your OpenRouter key to load models.",true},
                {L"OpenAI",L"https://api.openai.com/v1/chat/completions",L"",L"Authorization",L"",L"Enter your OpenAI key, then choose a model.",true},
                {L"Azure deployment",L"",L"https://RESOURCE.openai.azure.com/openai/deployments/DEPLOYMENT/chat/completions?api-version=VERSION",L"api-key",L"",L"Enter your full deployment URL, API version and deployment name. Use Authorization for an Entra token.",false},
                {L"Azure / Foundry v1",L"",L"https://RESOURCE.openai.azure.com/openai/v1",L"api-key",L"",L"Enter your Azure or Foundry v1 URL and deployment name. Use Authorization for an Entra token.",true},
                {L"Internal gateway",L"",L"https://YOUR-GATEWAY/v1",L"Authorization",L"",L"Enter your gateway URL and authentication header. Set Models URL if your catalog uses a separate endpoint.",false},
                {L"Local / compatible",L"http://localhost:8000/v1",L"",L"none",L"",L"Enter your local server URL and model ID. Choose an authentication header if the server requires a key.",false}
            };
            auto menu=CreatePopupMenu();for(unsigned i=0;i<6;++i)AppendMenuW(menu,MF_STRING,i+1,presets[i].name);
            RECT button{};GetWindowRect(GetDlgItem(window,115),&button);
            auto choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_LEFTALIGN|TPM_TOPALIGN,button.left,button.bottom,0,window,nullptr);DestroyMenu(menu);
            if(choice>=1&&choice<=6) {
                const auto& preset=presets[choice-1];state->applyingPreset=true;
                ++state->revision;if(state->cancel)state->cancel->Cancel();state->pending=false;state->error.clear();
                // A credential for the old endpoint must not be sent to a newly selected service.
                SetDlgItemTextW(window,102,L"");SetDlgItemTextW(window,101,preset.url);SetDlgItemTextW(window,112,L"");
                SendDlgItemMessageW(window,101,EM_SETCUEBANNER,FALSE,reinterpret_cast<LPARAM>(preset.example));
                SetDlgItemTextW(window,111,preset.auth);SendDlgItemMessageW(window,103,CB_RESETCONTENT,0,0);SetDlgItemTextW(window,103,preset.model);
                SendDlgItemMessageW(window,113,CB_SETCURSEL,0,0);CheckDlgButton(window,114,preset.usage?BST_CHECKED:BST_UNCHECKED);
                SetDlgItemTextW(window,115,preset.name);SetDlgItemTextW(window,104,preset.hint);EnableWindow(GetDlgItem(window,116),FALSE);
                state->applyingPreset=false;SetFocus(GetDlgItem(window,*preset.url?102:101));
            }
            return TRUE;
        }
        if(state&&state->applyingPreset)return TRUE;
        if(state&&LOWORD(wParam)==111&&(HIWORD(wParam)==CBN_EDITCHANGE||HIWORD(wParam)==CBN_SELCHANGE)){QueueModels(window,*state);return TRUE;}
        if(state&&HIWORD(wParam)==EN_CHANGE&&(LOWORD(wParam)==101||LOWORD(wParam)==102||LOWORD(wParam)==112)) {
            auto selected=ControlText(window,103);QueueModels(window,*state);SetDlgItemTextW(window,103,selected.c_str());return TRUE;
        }
        if(LOWORD(wParam)==IDCANCEL||LOWORD(wParam)==IDOK){SendMessageW(GetParent(window),WM_COMMAND,LOWORD(wParam),0);return TRUE;}
    }
    if(message==WM_CLOSE){SendMessageW(GetParent(window),WM_COMMAND,IDCANCEL,0);return TRUE;}
    if(message==WM_DESTROY){KillTimer(window,1);SetWindowLongPtrW(window,DWLP_USER,0);delete state;return TRUE;}
    if(message==WM_CTLCOLORDLG||message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT||message==WM_CTLCOLORLISTBOX) {
        HDC dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,Surface);return reinterpret_cast<INT_PTR>(surfaceBrush);
    }
    return FALSE;
}
struct MouseCircleTest { POINT origin{},center{}; int radius=0,step=0; };
// Exercise the production tool against a local field and verify input delivery.
INT_PTR CALLBACK ComputerSettingsProc(HWND window,UINT message,WPARAM wParam,LPARAM) {
    if(message==WM_INITDIALOG) {
        auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
        auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int id,int x,int y,int width,int height){
            auto child=CreateWindowW(type,text,WS_CHILD|WS_VISIBLE|style,scale(x),scale(y),scale(width),scale(height),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);return child;
        };
        control(L"STATIC",L"Computer control",0,0,24,20,592,28);
        control(L"STATIC",L"Test mouse clicks, keyboard input, and screenshot access. The test clicks and types in the field below.",0,0,24,60,592,52);
        control(L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL|WS_TABSTOP,402,24,128,592,32);
        control(L"BUTTON",L"Test access",WS_TABSTOP,401,24,180,160,32);
        control(L"BUTTON",L"Test mouse circle",WS_TABSTOP,404,200,180,220,32);
        control(L"STATIC",L"Not tested. Keep the desktop unlocked. Elevated apps and secure Windows screens can block control.",0,403,24,230,592,120);
        control(L"BUTTON",L"Keep awake",WS_TABSTOP|BS_AUTOCHECKBOX,KeepAwakeControl,24,362,592,32);
        CheckDlgButton(window,KeepAwakeControl,keepAwakeEnabled?BST_CHECKED:BST_UNCHECKED);
        control(L"STATIC",L"Move the pointer one pixel after 20 seconds without mouse activity.",0,0,24,402,592,32);
        control(L"BUTTON",L"Save",WS_TABSTOP,IDOK,396,378,100,32);
        control(L"BUTTON",L"Cancel",WS_TABSTOP,IDCANCEL,506,378,110,32);
        return TRUE;
    }
    if(message==WM_COMMAND&&LOWORD(wParam)==404&&HIWORD(wParam)==BN_CLICKED) {
        if(GetForegroundWindow()!=GetAncestor(window,GA_ROOT))return TRUE;
        auto state=new MouseCircleTest;
        if(!GetCursorPos(&state->origin)){delete state;SetDlgItemTextW(window,403,L"Could not read the mouse position.");return TRUE;}
        RECT rect{};GetWindowRect(window,&rect);
        state->center={(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
        state->radius=MulDiv(80,GetDpiForWindow(window),96);
        SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
        EnableWindow(GetDlgItem(window,401),FALSE);EnableWindow(GetDlgItem(window,404),FALSE);
        SetDlgItemTextW(window,403,L"Moving the mouse in a circle for three seconds. No clicks are sent.");
        SetTimer(window,5,25,nullptr);return TRUE;
    }
    if(message==WM_TIMER&&wParam==5) {
        auto state=reinterpret_cast<MouseCircleTest*>(GetWindowLongPtrW(window,DWLP_USER));
        if(!state)return TRUE;
        bool active=IsWindowVisible(window)&&GetForegroundWindow()==GetAncestor(window,GA_ROOT);
        double angle=state->step*6.283185307179586/120;
        POINT target{state->center.x+static_cast<LONG>(std::lround(state->radius*std::cos(angle))),state->center.y+static_cast<LONG>(std::lround(state->radius*std::sin(angle)))};
        chat::Cancellation cancel;
        auto result=active?chat::RunComputer({{"action","move"},{"x",target.x},{"y",target.y}},cancel,false):chat::ComputerResult{};
        bool failed=result.output.contains("error");
        if(!active||failed||++state->step>120) {
            KillTimer(window,5);
            auto status=!active?std::wstring(L"Mouse circle stopped because Settings lost focus."):failed?L"Mouse movement failed: "+chat::Wide(result.output["error"].get<std::string>()):std::wstring(L"Mouse circle passed: pointer positions verified throughout the circle.");
            if(active)chat::RunComputer({{"action","move"},{"x",state->origin.x},{"y",state->origin.y}},cancel,false);
            SetDlgItemTextW(window,403,status.c_str());
            SetWindowLongPtrW(window,DWLP_USER,0);delete state;
            EnableWindow(GetDlgItem(window,401),TRUE);EnableWindow(GetDlgItem(window,404),TRUE);
        }
        return TRUE;
    }
    if(message==WM_COMMAND&&LOWORD(wParam)==401&&HIWORD(wParam)==BN_CLICKED) {
        if(GetForegroundWindow()!=GetAncestor(window,GA_ROOT)) {
            SetDlgItemTextW(window,403,L"Keep Settings in the foreground, then test again.");return TRUE;
        }
        SetDlgItemTextW(window,402,L"");EnableWindow(GetDlgItem(window,401),FALSE);EnableWindow(GetDlgItem(window,404),FALSE);
        SetDlgItemTextW(window,403,L"Testing mouse and keyboard delivery...");
        RECT rect{};GetWindowRect(GetDlgItem(window,402),&rect);
        chat::Cancellation cancel;
        auto result=chat::RunComputer({{"action","click"},{"x",(rect.left+rect.right)/2},{"y",(rect.top+rect.bottom)/2}},cancel);
        if(result.output.contains("error")) {
            SetDlgItemTextW(window,403,chat::Wide(result.output["error"].get<std::string>()).c_str());EnableWindow(GetDlgItem(window,401),TRUE);EnableWindow(GetDlgItem(window,404),TRUE);
        } else SetTimer(window,3,150,nullptr);
        return TRUE;
    }
    if(message==WM_TIMER&&wParam==3) {
        KillTimer(window,3);
        if(!IsWindowVisible(window)||GetForegroundWindow()!=GetAncestor(window,GA_ROOT)||GetFocus()!=GetDlgItem(window,402)) {
            SetDlgItemTextW(window,403,L"Mouse test failed: the test field did not receive the click. Keep Settings in the foreground and retry.");EnableWindow(GetDlgItem(window,401),TRUE);EnableWindow(GetDlgItem(window,404),TRUE);return TRUE;
        }
        chat::Cancellation cancel;auto result=chat::RunComputer({{"action","type"},{"text","Computer control OK"}},cancel);
        if(result.output.contains("error")) {
            SetDlgItemTextW(window,403,chat::Wide(result.output["error"].get<std::string>()).c_str());EnableWindow(GetDlgItem(window,401),TRUE);EnableWindow(GetDlgItem(window,404),TRUE);
        } else SetTimer(window,4,150,nullptr);
        return TRUE;
    }
    if(message==WM_TIMER&&wParam==4) {
        KillTimer(window,4);
        if(ControlText(window,402)!=L"Computer control OK")SetDlgItemTextW(window,403,L"Mouse passed. Keyboard test failed: expected text was not received. Release modifier keys and retry.");
        else {
            chat::Cancellation cancel;auto capture=chat::RunComputer({{"action","screenshot"}},cancel);
            auto text=capture.output.contains("error")?L"Mouse and keyboard passed. Screenshot failed: "+chat::Wide(capture.output["error"].get<std::string>()):std::wstring(L"Access works: mouse click, keyboard input, and screenshot capture passed. Elevated apps may still block input.");
            SetDlgItemTextW(window,403,text.c_str());
        }
        EnableWindow(GetDlgItem(window,401),TRUE);EnableWindow(GetDlgItem(window,404),TRUE);return TRUE;
    }
    if(message==WM_COMMAND&&(LOWORD(wParam)==IDOK||LOWORD(wParam)==IDCANCEL)){SendMessageW(GetParent(window),WM_COMMAND,LOWORD(wParam),0);return TRUE;}
    if(message==WM_DESTROY){KillTimer(window,3);KillTimer(window,4);KillTimer(window,5);delete reinterpret_cast<MouseCircleTest*>(GetWindowLongPtrW(window,DWLP_USER));SetWindowLongPtrW(window,DWLP_USER,0);}
    if(message==WM_CTLCOLORDLG||message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT) {
        auto dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,Surface);return reinterpret_cast<INT_PTR>(surfaceBrush);
    }
    return FALSE;
}
INT_PTR CALLBACK SystemPromptSettingsProc(HWND window,UINT message,WPARAM wParam,LPARAM) {
    if(message==WM_INITDIALOG) {
        auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
        auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int id,int x,int y,int width,int height){
            auto child=CreateWindowW(type,text,WS_CHILD|WS_VISIBLE|style,scale(x),scale(y),scale(width),scale(height),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);return child;
        };
        control(L"STATIC",L"Edit the system instructions sent to the model. Saved changes apply to the next run.",0,0,24,20,592,40);
        auto editor=control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,501,24,68,592,288);
        SendMessageW(editor,EM_SETLIMITTEXT,32768,0);
        chat::Config config;try{config=chat::LoadConfig(configDirectory,false);}catch(...){}
        SetWindowTextW(editor,NormalizeLineBreaks(chat::Wide(config.systemPrompt),true).c_str());
        control(L"BUTTON",L"Restore default",WS_TABSTOP,502,24,378,180,32);
        control(L"BUTTON",L"Save",WS_TABSTOP,IDOK,396,378,100,32);
        control(L"BUTTON",L"Cancel",WS_TABSTOP,IDCANCEL,506,378,110,32);
        return TRUE;
    }
    if(message==WM_COMMAND) {
        if(LOWORD(wParam)==502){SetDlgItemTextW(window,501,chat::Wide(chat::DefaultSystemPrompt()).c_str());return TRUE;}
        if(LOWORD(wParam)==IDOK||LOWORD(wParam)==IDCANCEL){SendMessageW(GetParent(window),WM_COMMAND,LOWORD(wParam),0);return TRUE;}
    }
    if(message==WM_CTLCOLORDLG||message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT) {
        auto dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,Surface);return reinterpret_cast<INT_PTR>(surfaceBrush);
    }
    return FALSE;
}
void DrawButton(const DRAWITEMSTRUCT& item);
// Keep native scrollbar input and accessibility, and paint its nonclient area
// with the same charcoal track and muted thumb used throughout the app.
LRESULT CALLBACK SettingsScrollProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR) {
    auto result=DefSubclassProc(window,message,wParam,lParam);
    if(message==WM_NCPAINT||message==WM_PAINT||message==WM_SIZE||message==WM_VSCROLL||message==WM_HSCROLL||message==WM_MOUSEWHEEL||message==WM_MOUSEHWHEEL||message==WM_NCMOUSEMOVE||message==WM_NCMOUSELEAVE||message==WM_NCLBUTTONDOWN||message==WM_LBUTTONUP||message==WM_MOUSEMOVE||message==WM_TIMER||message==WM_KEYUP||message==WM_SETTEXT) {
        auto dc=GetWindowDC(window);
        if(dc) {
            RECT bounds{};GetWindowRect(window,&bounds);
            for(auto object:{OBJID_VSCROLL,OBJID_HSCROLL}) {
                SCROLLBARINFO info{sizeof(info)};
                if(!GetScrollBarInfo(window,object,&info)||(info.rgstate[0]&(STATE_SYSTEM_INVISIBLE|STATE_SYSTEM_OFFSCREEN)))continue;
                auto track=info.rcScrollBar;OffsetRect(&track,-bounds.left,-bounds.top);Fill(dc,track,Surface);
                bool vertical=object==OBJID_VSCROLL;
                auto thumb=track;
                if(vertical){thumb.top=track.top+info.xyThumbTop;thumb.bottom=track.top+info.xyThumbBottom;InflateRect(&thumb,-Px(4),0);}
                else{thumb.left=track.left+info.xyThumbTop;thumb.right=track.left+info.xyThumbBottom;InflateRect(&thumb,0,-Px(4));}
                if(!(info.rgstate[0]&STATE_SYSTEM_UNAVAILABLE)&&info.xyThumbBottom>info.xyThumbTop)Round(dc,thumb,RGB(100,100,100),Px(6));
                for(int end=0;end<2;++end) {
                    int x=vertical?(track.left+track.right)/2:end?track.right-info.dxyLineButton/2:track.left+info.dxyLineButton/2;
                    int y=vertical?(end?track.bottom-info.dxyLineButton/2:track.top+info.dxyLineButton/2):(track.top+track.bottom)/2;
                    const wchar_t* glyph=vertical?(end?L"\uf282":L"\uf286"):(end?L"\uf285":L"\uf284");
                    Text(dc,glyph,{x-Px(8),y-Px(8),x+Px(8),y+Px(8)},captionIconFont,Muted,
                        DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
                }
            }
            ReleaseDC(window,dc);
        }
    }
    if(message==WM_NCDESTROY)RemoveWindowSubclass(window,SettingsScrollProc,3);
    return result;
}
LRESULT CALLBACK SettingsComboProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR) {
    if(message==WM_CTLCOLOREDIT||message==WM_CTLCOLORSTATIC||message==WM_CTLCOLORLISTBOX) {
        auto dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,Surface);SetDCBrushColor(dc,Surface);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    auto result=DefSubclassProc(window,message,wParam,lParam);
    if(message==WM_NCPAINT||message==WM_PAINT||message==WM_SETFOCUS||message==WM_KILLFOCUS||message==WM_ENABLE||message==WM_MOUSEMOVE||message==WM_MOUSELEAVE||message==WM_LBUTTONUP) {
        auto dc=GetWindowDC(window);
        if(dc) {
            RECT rect{};GetWindowRect(window,&rect);OffsetRect(&rect,-rect.left,-rect.top);
            auto brush=CreateSolidBrush(Surface);
            // Cover the native recessed frame with the field's background.
            for(int i=0;i<3;++i){FrameRect(dc,&rect,brush);InflateRect(&rect,-1,-1);}
            COMBOBOXINFO info{sizeof(info)};
            if(GetComboBoxInfo(window,&info)) {
                FillRect(dc,&info.rcButton,brush);
                Text(dc,L"\uf282",info.rcButton,captionIconFont,Muted,
                    DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
            }
            DeleteObject(brush);ReleaseDC(window,dc);
        }
    }
    if(message==WM_NCDESTROY)RemoveWindowSubclass(window,SettingsComboProc,2);
    return result;
}
int SettingsFieldPadding(HWND window) {return MulDiv(8,GetDpiForWindow(window),96);}
void PadMultilineEdit(HWND window) {
    RECT rect{};
    GetClientRect(window,&rect);
    int padding=SettingsFieldPadding(window);
    if(rect.right<=2*padding||rect.bottom<=2*padding)return;
    // The native edit adds a 1 DIP inset to the supplied formatting rectangle.
    int inset=padding-MulDiv(1,GetDpiForWindow(window),96);
    InflateRect(&rect,-inset,-inset);
    SendMessageW(window,EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&rect));
    InvalidateRect(window,nullptr,TRUE);
}
LRESULT CALLBACK SettingsEditProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR standalone) {
    auto style=GetWindowLongPtrW(window,GWL_STYLE);
    if(standalone&&!(style&ES_MULTILINE)&&message==WM_NCCALCSIZE) {
        auto result=DefSubclassProc(window,message,wParam,lParam);
        auto& rect=*reinterpret_cast<RECT*>(lParam);
        auto dc=GetDC(window);
        auto font=reinterpret_cast<HFONT>(SendMessageW(window,WM_GETFONT,0,0));
        auto previous=font?SelectObject(dc,font):nullptr;
        TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);
        if(previous)SelectObject(dc,previous);
        ReleaseDC(window,dc);
        LONG padding=std::clamp<LONG>((rect.bottom-rect.top-metrics.tmHeight)/2,0,SettingsFieldPadding(window));
        InflateRect(&rect,0,-padding);
        return result;
    }
    if(standalone&&!(style&ES_MULTILINE)&&message==WM_NCPAINT) {
        auto dc=GetWindowDC(window);
        if(dc) {
            RECT bounds{},client{};
            GetWindowRect(window,&bounds);GetClientRect(window,&client);
            MapWindowPoints(window,nullptr,reinterpret_cast<POINT*>(&client),2);
            OffsetRect(&client,-bounds.left,-bounds.top);
            OffsetRect(&bounds,-bounds.left,-bounds.top);
            ExcludeClipRect(dc,client.left,client.top,client.right,client.bottom);
            Fill(dc,bounds,Surface);
            ReleaseDC(window,dc);
        }
        return 0;
    }
    if(message==WM_GETDLGCODE&&(style&ES_MULTILINE)&&(style&ES_WANTRETURN)&&wParam==VK_RETURN) {
        return DefSubclassProc(window,message,wParam,lParam)|DLGC_WANTMESSAGE;
    }
    if(message==WM_SIZE&&(style&ES_MULTILINE)) {
        auto result=DefSubclassProc(window,message,wParam,lParam);
        PadMultilineEdit(window);
        return result;
    }
    if(message==WM_KEYDOWN&&(GetKeyState(VK_CONTROL)&0x8000)&&!(GetKeyState(VK_MENU)&0x8000)) {
        UINT action=wParam=='A'?EM_SETSEL:wParam=='C'?WM_COPY:wParam=='X'?WM_CUT:wParam=='V'?WM_PASTE:wParam=='Z'?WM_UNDO:0;
        if(action){SendMessageW(window,action,0,wParam=='A'?-1:0);return 0;}
    }
    if(message==WM_CHAR&&(GetKeyState(VK_CONTROL)&0x8000)&&(wParam==1||wParam==3||wParam==22||wParam==24||wParam==26))return 0;
    if(message==WM_NCDESTROY)RemoveWindowSubclass(window,SettingsEditProc,1);
    return DefSubclassProc(window,message,wParam,lParam);
}
LRESULT CALLBACK SettingsCheckboxProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR) {
    if(message==WM_PAINT||message==WM_PRINTCLIENT) {
        PAINTSTRUCT paint{};auto dc=message==WM_PAINT?BeginPaint(window,&paint):reinterpret_cast<HDC>(wParam);
        RECT rect{};GetClientRect(window,&rect);Fill(dc,rect,ModalBody);
        POINT pointer{};GetCursorPos(&pointer);ScreenToClient(window,&pointer);
        bool checked=SendMessageW(window,BM_GETCHECK,0,0)==BST_CHECKED;
        bool enabled=IsWindowEnabled(window)!=FALSE;
        int top=(rect.bottom-Px(20))/2;
        RECT box{0,top,Px(20),top+Px(20)};
        Round(dc,box,checked&&enabled?Ink:PtInRect(&rect,pointer)?Muted:RGB(85,85,85),Px(5));
        if(checked) {
            Text(dc,L"\uf633",box,captionIconFont,Background,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
        }else{InflateRect(&box,-Px(1),-Px(1));Round(dc,box,Surface,Px(4));}
        rect.left=Px(32);
        Text(dc,ControlText(GetParent(window),GetDlgCtrlID(window)),rect,bodyFont,enabled?Ink:Muted,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
        if(GetFocus()==window){InflateRect(&rect,-1,-Px(3));DrawFocusRect(dc,&rect);}
        if(message==WM_PAINT)EndPaint(window,&paint);return 0;
    }
    if(message==WM_MOUSEMOVE){TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,window,0};TrackMouseEvent(&tracking);}
    auto result=DefSubclassProc(window,message,wParam,lParam);
    if(message==BM_SETCHECK||message==WM_LBUTTONUP||message==WM_KEYUP||message==WM_SETFOCUS||message==WM_KILLFOCUS||message==WM_ENABLE||message==WM_MOUSEMOVE||message==WM_MOUSELEAVE)InvalidateRect(window,nullptr,FALSE);
    if(message==WM_NCDESTROY)RemoveWindowSubclass(window,SettingsCheckboxProc,1);
    return result;
}
LRESULT CALLBACK SettingsPageProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR) {
    if(message==WM_COMMAND&&(LOWORD(wParam)==IDOK||LOWORD(wParam)==IDCANCEL)) {
        return SendMessageW(GetParent(window),WM_COMMAND,wParam,lParam);
    }
    if(message==WM_ERASEBKGND) {
        auto dc=reinterpret_cast<HDC>(wParam);RECT client{};GetClientRect(window,&client);Fill(dc,client,ModalBody);
        for(auto child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
            wchar_t type[32]{};GetClassNameW(child,type,32);
            if(lstrcmpiW(type,L"EDIT")&&lstrcmpiW(type,L"COMBOBOX"))continue;
            RECT rect{};GetWindowRect(child,&rect);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&rect),2);
            InflateRect(&rect,2,2);Round(dc,rect,Border,Px(6));InflateRect(&rect,-1,-1);Round(dc,rect,Surface,Px(6));
        }
        return TRUE;
    }
    if(message==WM_CTLCOLORDLG) {SetDCBrushColor(reinterpret_cast<HDC>(wParam),ModalBody);return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));}
    if(message==WM_CTLCOLOREDIT||message==WM_CTLCOLORSTATIC||message==WM_CTLCOLORLISTBOX) {
        wchar_t type[32]{};GetClassNameW(reinterpret_cast<HWND>(lParam),type,32);
        if(message!=WM_CTLCOLORSTATIC||lstrcmpiW(type,L"EDIT")==0||lstrcmpiW(type,L"COMBOBOX")==0) {
            auto dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,IsWindowEnabled(reinterpret_cast<HWND>(lParam))?Ink:Muted);SetBkColor(dc,Surface);SetDCBrushColor(dc,Surface);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        auto dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,ModalBody);SetDCBrushColor(dc,ModalBody);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    if(message==WM_DRAWITEM){
        auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        Fill(item.hDC,item.rcItem,ModalBody);
        POINT pointer{};GetCursorPos(&pointer);bool hover=WindowFromPoint(pointer)==item.hwndItem;
        bool primary=item.CtlID==IDOK;
        Round(item.hDC,item.rcItem,primary?(hover?RGB(215,215,215):Ink):(item.itemState&ODS_SELECTED)?RGB(62,62,62):hover?RGB(47,47,47):Surface,Px(6));
        auto label=item.rcItem;
        bool dropdown=item.CtlID==115;
        if(dropdown){label.left+=Px(12);label.right-=Px(30);}
        Text(item.hDC,ControlText(window,item.CtlID),label,labelFont,(item.itemState&ODS_DISABLED)?Muted:primary?Background:Ink,(dropdown?DT_LEFT:DT_CENTER)|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
        if(dropdown){int x=item.rcItem.right-Px(16),y=(item.rcItem.top+item.rcItem.bottom)/2;Line(item.hDC,x-Px(4),y-Px(2),x,y+Px(2),Muted);Line(item.hDC,x,y+Px(2),x+Px(4),y-Px(2),Muted);}
        if(item.itemState&ODS_FOCUS){auto focus=item.rcItem;InflateRect(&focus,-3,-3);DrawFocusRect(item.hDC,&focus);}
        return TRUE;
    }
    if(message==WM_NCDESTROY)RemoveWindowSubclass(window,SettingsPageProc,1);
    return DefSubclassProc(window,message,wParam,lParam);
}
constexpr int WatchSettingsTab=120;
constexpr int WatchIntervalField=601;
constexpr int ToolAccessTab=121;
constexpr int TerminalSettingsTab=122,TerminalEnvironmentField=801,TerminalFontField=802;
constexpr int PowerShellAccess=701,ComputerAccess=702,McpAccess=703;
constexpr int WorkspaceFileAccess=704;
constexpr int SettingsTabs[]={105,106,107,110,WatchSettingsTab,ToolAccessTab,TerminalSettingsTab};
const wchar_t* SettingsTabLabel(int id) {
    switch(id) {
    case 105:return L"Provider";
    case 106:return L"MCP";
    case 107:return L"Computer Control";
    case 110:return L"System Prompt";
    case WatchSettingsTab:return L"Watch Mode";
    case TerminalSettingsTab:return L"Terminal";
    default:return L"Tool Access";
    }
}
INT_PTR CALLBACK WatchSettingsProc(HWND window,UINT message,WPARAM,LPARAM) {
    if(message!=WM_INITDIALOG)return FALSE;
    auto scale=[&](int value){return MulDiv(value,GetDpiForWindow(window),96);};
    auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int id,int y,int width,int height){
        auto child=CreateWindowW(type,text,WS_CHILD|WS_VISIBLE|style,scale(24),scale(y),scale(width),scale(height),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);
        return child;
    };
    chat::Config config;
    try {config=chat::LoadConfig(configDirectory);}catch(...){}
    control(L"STATIC",L"Screenshot interval (seconds)",0,0,24,592,24);
    auto interval=control(L"EDIT",std::to_wstring(config.watchIntervalSeconds).c_str(),WS_TABSTOP|ES_NUMBER|ES_AUTOHSCROLL,WatchIntervalField,56,100,32);
    SendMessageW(interval,EM_SETLIMITTEXT,4,0);
    control(L"STATIC",L"Watch mode sends desktop screenshots to the configured model. Open Watch mode in the sidebar to set a condition and action. Press Ctrl+Alt+F8 to stop.",0,0,108,592,96);
    control(L"BUTTON",L"Save",WS_TABSTOP,IDOK,420,100,36);
    control(L"BUTTON",L"Cancel",WS_TABSTOP,IDCANCEL,464,96,36);
    return TRUE;
}
chat::ToolAccess ReadToolAccess(HWND page) {
    return {IsDlgButtonChecked(page,PowerShellAccess)==BST_CHECKED,IsDlgButtonChecked(page,ComputerAccess)==BST_CHECKED,
        IsDlgButtonChecked(page,McpAccess)==BST_CHECKED,IsDlgButtonChecked(page,WorkspaceFileAccess)==BST_CHECKED};
}
INT_PTR CALLBACK ToolAccessSettingsProc(HWND window,UINT message,WPARAM,LPARAM) {
    if(message!=WM_INITDIALOG)return FALSE;
    auto scale=[&](int value){return MulDiv(value,GetDpiForWindow(window),96);};
    auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int id,int y,int width,int height){
        auto child=CreateWindowW(type,text,WS_CHILD|WS_VISIBLE|style,scale(24),scale(y),scale(width),scale(height),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);
    };
    chat::ToolAccess access;
    try{access=chat::LoadConfig(configDirectory).toolAccess;}catch(...){}
    control(L"STATIC",L"Choose which tools the model can use.",0,0,24,592,24);
    constexpr DWORD checkbox=WS_TABSTOP|BS_AUTOCHECKBOX;
    control(L"BUTTON",L"PowerShell",checkbox,PowerShellAccess,64,592,32);
    control(L"BUTTON",L"Computer (screenshots, mouse, and keyboard)",checkbox,ComputerAccess,108,592,32);
    control(L"BUTTON",L"MCP tools",checkbox,McpAccess,152,592,32);
    control(L"BUTTON",L"Workspace file access (read, write, delete)",checkbox,WorkspaceFileAccess,196,592,32);
    CheckDlgButton(window,PowerShellAccess,access.powershell?BST_CHECKED:BST_UNCHECKED);
    CheckDlgButton(window,ComputerAccess,access.computer?BST_CHECKED:BST_UNCHECKED);
    CheckDlgButton(window,McpAccess,access.mcp?BST_CHECKED:BST_UNCHECKED);
    CheckDlgButton(window,WorkspaceFileAccess,access.workspaceFiles?BST_CHECKED:BST_UNCHECKED);
    control(L"STATIC",L"Watch mode requires Computer access.",0,0,252,592,24);
    control(L"BUTTON",L"Save",WS_TABSTOP,IDOK,420,100,36);
    control(L"BUTTON",L"Cancel",WS_TABSTOP,IDCANCEL,464,96,36);
    return TRUE;
}
INT_PTR CALLBACK TerminalSettingsProc(HWND window,UINT message,WPARAM,LPARAM) {
    if(message!=WM_INITDIALOG)return FALSE;
    auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
    auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int id,int y,int width,int height) {
        auto child=CreateWindowW(type,text,WS_CHILD|WS_VISIBLE|style,scale(24),scale(y),scale(width),scale(height),
            window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);
        return child;
    };
    control(L"STATIC",L"Terminal text size (8–32)",0,0,24,592,24);
    auto font=control(L"EDIT",std::to_wstring(chat::DefaultTerminalFontSize).c_str(),
        WS_TABSTOP|ES_NUMBER|ES_AUTOHSCROLL,TerminalFontField,55,100,32);
    SendMessageW(font,EM_SETLIMITTEXT,2,0);
    control(L"STATIC",L"PowerShell environment",0,0,109,592,24);
    control(L"STATIC",L"Enter one NAME=value per line. Changes apply when a new terminal session starts.",0,0,140,592,48);
    auto editor=control(L"EDIT",L"",WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,
        TerminalEnvironmentField,191,592,211);
    SendMessageW(editor,EM_SETLIMITTEXT,32767,0);
    try {
        auto settings=chat::LoadTerminalSettings(configDirectory);
        SetWindowTextW(editor,NormalizeLineBreaks(settings.environment,true).c_str());
        SetWindowTextW(font,std::to_wstring(settings.fontSize).c_str());
    }
    catch(...) {control(L"STATIC",L"Could not read the saved terminal environment.",0,0,410,592,24);}
    control(L"BUTTON",L"Save",WS_TABSTOP,IDOK,420,100,36);
    control(L"BUTTON",L"Cancel",WS_TABSTOP,IDCANCEL,464,96,36);
    return TRUE;
}
struct SettingsTabsState {
    HWND provider=nullptr,mcp=nullptr,computer=nullptr,prompt=nullptr,watch=nullptr,tools=nullptr,terminal=nullptr;
    int selected=105;
    std::wstring url,key,model,mcpText,modelTurns,toolCalls,systemPrompt,authHeader,modelsUrl,tokenLimitField;
    bool streamUsage=true;
    std::wstring watchInterval,terminalEnvironment,terminalFontSize;
    chat::ToolAccess toolAccess;
};
void SelectSettingsTab(HWND window,SettingsTabsState& state,size_t selected) {
    const HWND pages[]={state.provider,state.mcp,state.computer,state.prompt,state.watch,state.tools,state.terminal};
    const int fields[]={101,201,401,501,WatchIntervalField,PowerShellAccess,TerminalFontField};
    state.selected=SettingsTabs[selected];
    for(size_t index=0;index<std::size(SettingsTabs);++index) {
        ShowWindow(pages[index],index==selected?SW_SHOW:SW_HIDE);
        InvalidateRect(GetDlgItem(window,SettingsTabs[index]),nullptr,TRUE);
    }
    SetFocus(GetDlgItem(pages[selected],fields[selected]));
}
INT_PTR CALLBACK SettingsTabsProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    auto state=reinterpret_cast<SettingsTabsState*>(GetWindowLongPtrW(window,DWLP_USER));
    if(message==WM_INITDIALOG) {
        InitModalChrome(window,L"Settings",864,596,true);
        state=new SettingsTabsState;SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
        auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
        RECT client{};GetClientRect(window,&client);
        int gutter=scale(24),gap=scale(8);
        const int count=static_cast<int>(std::size(SettingsTabs));
        int tabWidth=(client.right-2*gutter-(count-1)*gap)/count,tabLeft=gutter;
        for(int id:SettingsTabs) {
            auto button=CreateWindowW(L"BUTTON",SettingsTabLabel(id),WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,tabLeft,scale(Header+24),tabWidth,scale(40),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SetWindowLongPtrW(button,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(ButtonProc));
            tabLeft+=tabWidth+gap;
        }
        auto page=[&](DLGPROC proc) {
            struct DialogTemplate {DLGTEMPLATE dialog;WORD menu,windowClass,title;} dialog{};
            dialog.dialog.style=WS_CHILD|WS_CLIPCHILDREN|DS_CONTROL;dialog.dialog.dwExtendedStyle=WS_EX_CONTROLPARENT;dialog.dialog.cx=400;dialog.dialog.cy=270;
            auto child=CreateDialogIndirectParamW(GetModuleHandleW(nullptr),&dialog.dialog,window,proc,0);
            if(!child)return child;
            SetWindowSubclass(child,SettingsPageProc,1,0);
            MoveWindow(child,0,scale(Header+72),client.right,scale(524),TRUE);
            struct PageLayout { HWND page; LONG width; int gutter,designWidth; } pageLayout{child,client.right,gutter,scale(640)-2*gutter};
            EnumChildWindows(child,[](HWND control,LPARAM context)->BOOL {
                const auto& placement=*reinterpret_cast<const PageLayout*>(context);
                auto page=placement.page;if(GetParent(control)!=page)return TRUE;
                RECT rect{};GetWindowRect(control,&rect);
                wchar_t type[32]{};GetClassNameW(control,type,32);
                bool combo=lstrcmpiW(type,L"COMBOBOX")==0;
                int height=rect.bottom-rect.top;
                if(combo) {
                    RECT dropped{};
                    if(SendMessageW(control,CB_GETDROPPEDCONTROLRECT,0,reinterpret_cast<LPARAM>(&dropped)))height=dropped.bottom-dropped.top;
                }
                if(lstrcmpiW(type,L"BUTTON")==0&&(GetWindowLongPtrW(control,GWL_STYLE)&BS_TYPEMASK)!=BS_AUTOCHECKBOX) {
                    auto style=GetWindowLongPtrW(control,GWL_STYLE);
                    SetWindowLongPtrW(control,GWL_STYLE,(style&~BS_TYPEMASK)|BS_OWNERDRAW);
                    SetWindowLongPtrW(control,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(ButtonProc));
                }
                if(lstrcmpiW(type,L"BUTTON")==0&&(GetWindowLongPtrW(control,GWL_STYLE)&BS_TYPEMASK)==BS_AUTOCHECKBOX)SetWindowSubclass(control,SettingsCheckboxProc,1,0);
                if(lstrcmpiW(type,L"EDIT")==0) {
                    SetWindowTheme(control,L"DarkMode_Explorer",nullptr);
                    SetWindowSubclass(control,SettingsScrollProc,3,0);
                    SetWindowSubclass(control,SettingsEditProc,1,1);
                    SetWindowLongPtrW(control,GWL_EXSTYLE,GetWindowLongPtrW(control,GWL_EXSTYLE)&~WS_EX_CLIENTEDGE);
                    SetWindowLongPtrW(control,GWL_STYLE,(GetWindowLongPtrW(control,GWL_STYLE)&~WS_BORDER)|ES_NOHIDESEL);
                    SetWindowPos(control,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);
                    if(GetWindowLongPtrW(control,GWL_STYLE)&ES_MULTILINE)PadMultilineEdit(control);
                    else {
                        auto padding=SettingsFieldPadding(control);
                        SendMessageW(control,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(padding,padding));
                    }
                }
                if(combo) {
                    SetWindowTheme(control,L"DarkMode_CFD",nullptr);
                    SetWindowSubclass(control,SettingsComboProc,2,0);
                    COMBOBOXINFO info{sizeof(info)};
                    if(GetComboBoxInfo(control,&info)) {
                        if(info.hwndItem){
                            SetWindowTheme(info.hwndItem,L"DarkMode_Explorer",nullptr);
                            SetWindowSubclass(info.hwndItem,SettingsEditProc,1,0);
                            if((GetWindowLongPtrW(control,GWL_STYLE)&CBS_DROPDOWNLIST)==CBS_DROPDOWN) {
                                auto padding=SettingsFieldPadding(control);
                                auto left=std::max<LONG>(0,padding-info.rcItem.left);
                                SendMessageW(info.hwndItem,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(left,padding));
                            }
                        }
                        if(info.hwndList){SetWindowTheme(info.hwndList,L"DarkMode_Explorer",nullptr);SetWindowSubclass(info.hwndList,SettingsScrollProc,3,0);}
                    }
                }
                MapWindowPoints(nullptr,page,reinterpret_cast<POINT*>(&rect),2);
                int id=GetDlgCtrlID(control);
                if(id==IDOK||id==IDCANCEL) {
                    auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(page),96);};
                    int saveLeft=placement.width-scale(24)-scale(100);
                    int left=id==IDOK?saveLeft:saveLeft-scale(16)-scale(96);
                    MoveWindow(control,left,scale(464),scale(id==IDOK?100:96),scale(36),TRUE);
                }else {
                    int contentWidth=std::max(1L,placement.width-2*placement.gutter);
                    auto scaleX=[&](LONG x){return placement.gutter+MulDiv(x-placement.gutter,contentWidth,placement.designWidth);};
                    int left=scaleX(rect.left),right=scaleX(rect.right);
                    MoveWindow(control,left,rect.top,std::max(1,right-left),height,TRUE);
                }
                return TRUE;
            },reinterpret_cast<LPARAM>(&pageLayout));
            return child;
        };
        state->provider=page(ProviderSettingsProc);state->mcp=page(McpSettingsProc);state->computer=page(ComputerSettingsProc);state->prompt=page(SystemPromptSettingsProc);
        state->watch=page(WatchSettingsProc);
        state->tools=page(ToolAccessSettingsProc);
        state->terminal=page(TerminalSettingsProc);
        if(!state->provider||!state->mcp||!state->computer||!state->prompt||!state->watch||!state->tools||!state->terminal){EndDialog(window,IDCANCEL);return TRUE;}
        state->terminalEnvironment=ControlText(state->terminal,TerminalEnvironmentField);
        state->terminalFontSize=ControlText(state->terminal,TerminalFontField);
        state->url=ControlText(state->provider,101);state->key=ControlText(state->provider,102);state->model=ControlText(state->provider,103);state->mcpText=ControlText(state->mcp,201);
        state->tokenLimitField=ControlText(state->provider,113);state->streamUsage=IsDlgButtonChecked(state->provider,114)==BST_CHECKED;
        state->authHeader=ControlText(state->provider,111);state->modelsUrl=ControlText(state->provider,112);
        state->systemPrompt=ControlText(state->prompt,501);
        state->modelTurns=ControlText(state->provider,108);state->toolCalls=ControlText(state->provider,109);
        state->watchInterval=ControlText(state->watch,WatchIntervalField);
        state->toolAccess=ReadToolAccess(state->tools);
        auto tab=std::find(std::begin(SettingsTabs),std::end(SettingsTabs),settingsLastTab);
        SelectSettingsTab(window,*state,tab==std::end(SettingsTabs)?0:tab-std::begin(SettingsTabs));
        return FALSE;
    }
    if(message==WM_COMMAND&&state) {
        int id=LOWORD(wParam);
        auto tab=std::find(std::begin(SettingsTabs),std::end(SettingsTabs),id);
        if(tab!=std::end(SettingsTabs)) {
            SelectSettingsTab(window,*state,tab-std::begin(SettingsTabs));
            settingsLastTab=id;
            SetTimer(app,WindowPlacementTimer,350,nullptr);
            return TRUE;
        }
        if(id==IDCANCEL){EndDialog(window,IDCANCEL);return TRUE;}
        if(id==IDOK) {
            try {
                auto terminalEnvironment=ControlText(state->terminal,TerminalEnvironmentField);
                auto terminalFontSize=ControlText(state->terminal,TerminalFontField);
                const bool terminalChanged=terminalEnvironment!=state->terminalEnvironment||terminalFontSize!=state->terminalFontSize;
                if(terminalChanged)chat::ParseTerminalEnvironment(terminalEnvironment);
                auto url=ControlText(state->provider,101),key=ControlText(state->provider,102),model=ControlText(state->provider,103),mcpText=ControlText(state->mcp,201);
                auto modelTurns=ControlText(state->provider,108),toolCalls=ControlText(state->provider,109);
                auto limit=[&](const std::wstring& text,int maximum,const char* error){
                    if(text.empty()||text.size()>4||text.find_first_not_of(L"0123456789")!=text.npos)throw std::runtime_error(error);
                    int value=std::stoi(text);if(value<1||value>maximum)throw std::runtime_error(error);return value;
                };
                constexpr char fontError[]="Terminal text size must be between 8 and 32.";
                auto fontSize=limit(terminalFontSize,chat::MaxTerminalFontSize,fontError);
                if(fontSize<chat::MinTerminalFontSize)throw std::runtime_error(fontError);
                int turns=limit(modelTurns,100,"Maximum model turns must be between 1 and 100.");
                int calls=limit(toolCalls,1000,"Maximum tool calls must be between 1 and 1000.");
                auto watchInterval=ControlText(state->watch,WatchIntervalField);
                int watchSeconds=limit(watchInterval,3600,"Watch interval must be between 1 and 3600 seconds.");
                auto systemPrompt=ControlText(state->prompt,501);
                auto authHeader=ControlText(state->provider,111),modelsUrl=ControlText(state->provider,112);
                auto tokenLimitField=ControlText(state->provider,113);bool streamUsage=IsDlgButtonChecked(state->provider,114)==BST_CHECKED;
                bool providerChanged=tokenLimitField!=state->tokenLimitField||streamUsage!=state->streamUsage||authHeader!=state->authHeader||modelsUrl!=state->modelsUrl||url!=state->url||key!=state->key||model!=state->model||modelTurns!=state->modelTurns||toolCalls!=state->toolCalls||systemPrompt!=state->systemPrompt||watchInterval!=state->watchInterval;
                auto mcp=McpDraft(state->mcp);
                chat::Config config;config.url=chat::Utf8(url);config.key=chat::Utf8(key);config.model=chat::Utf8(model);
                config.tokenLimitField=chat::Utf8(tokenLimitField);config.streamUsage=streamUsage;
                config.authHeader=chat::Utf8(authHeader);config.modelsUrl=chat::Utf8(modelsUrl);
                config.maxModelTurns=turns;config.maxToolCalls=calls;config.systemPrompt=chat::Utf8(NormalizeLineBreaks(systemPrompt,false));
                config.watchIntervalSeconds=watchSeconds;
                config.keepAwake=IsDlgButtonChecked(state->computer,KeepAwakeControl)==BST_CHECKED;
                config.toolAccess=ReadToolAccess(state->tools);
                const bool accessChanged=!(config.toolAccess==state->toolAccess);
                if(accessChanged||providerChanged||config.keepAwake!=keepAwakeEnabled||state->selected==105)chat::SaveConfig(configDirectory,config);
                if(accessChanged&&watchEnabled&&(busy||!config.toolAccess.computer))StopWatch();
                else if(accessChanged&&busy)StopAgent();
                auto mcpState=reinterpret_cast<McpEditorState*>(GetWindowLongPtrW(state->mcp,DWLP_USER));
                if(mcpText!=state->mcpText||mcpState->environmentChanged||state->selected==106)chat::SaveMcpConfig(configDirectory,mcp);
                if(terminalChanged) {
                    chat::SaveTerminalSettings(configDirectory,{NormalizeLineBreaks(terminalEnvironment,false),fontSize});
                    chat::SetTerminalFontSize(terminalWindow,fontSize);
                }
                ConfigureKeepAwake(app,config.keepAwake);
                EndDialog(window,IDOK);
            }catch(const std::exception& error){ShowModalMessage(window,chat::Wide(error.what()).c_str(),L"Could not save settings",MB_OK|MB_ICONERROR);}
            return TRUE;
        }
    }
    if(message==WM_DRAWITEM&&state&&std::find(std::begin(SettingsTabs),std::end(SettingsTabs),wParam)!=std::end(SettingsTabs)) {
        auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lParam);bool selected=state->selected==static_cast<int>(item.CtlID);
        POINT point{};GetCursorPos(&point);ScreenToClient(item.hwndItem,&point);
        Fill(item.hDC,item.rcItem,ModalBody);
        if(selected||PtInRect(&item.rcItem,point))Round(item.hDC,item.rcItem,selected?Surface:Panel,Px(6));
        Text(item.hDC,SettingsTabLabel(item.CtlID),item.rcItem,labelFont,selected?Ink:Muted,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
        if(item.itemState&ODS_FOCUS){auto focus=item.rcItem;InflateRect(&focus,-3,-3);DrawFocusRect(item.hDC,&focus);}
        return TRUE;
    }
    if(message==WM_CLOSE){EndDialog(window,IDCANCEL);return TRUE;}
    if(message==WM_DESTROY){SetWindowLongPtrW(window,DWLP_USER,0);delete state;return TRUE;}
    return FALSE;
}
void OpenSettings() {
    StopWatch();
    struct DialogTemplate {DLGTEMPLATE dialog;WORD menu,windowClass,title;} dialog{};
    dialog.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME;
    dialog.dialog.cx=326;dialog.dialog.cy=238;
    if(DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&dialog.dialog,app,SettingsTabsProc,0)==-1)
        ShowModalMessage(app,L"Could not open the settings window.",L"Settings",MB_OK|MB_ICONERROR);
}
void AttachFiles(const std::vector<std::filesystem::path>& paths) {
    std::wstring errors;
    for(const auto& path:paths) {
        try {
            if(pendingAttachments.size()>=8)throw std::runtime_error("Attach up to 8 files per message.");
            auto attachment=chat::LoadAttachment(path);
            size_t total=attachment.bytes;
            for(const auto& item:pendingAttachments)total+=item.bytes;
            for(const auto& historyMessage:apiHistory)for(const auto& item:historyMessage.attachments)total+=item.bytes;
            if(total>32*1024*1024)throw std::runtime_error("Attachment context is limited to 32 MiB per conversation. Start a new chat or remove pending attachments.");
            pendingAttachments.push_back(std::move(attachment));
        }catch(const std::exception& error){errors+=path.filename().wstring()+L": "+chat::Wide(error.what())+L"\n";}
    }
    Layout();SetFocus(input);
    if(!errors.empty())ShowModalMessage(app,errors.c_str(),L"Attachments",MB_OK|MB_ICONINFORMATION);
}
void Send() {
    if(busy||watchEnabled)return;
    int length=GetWindowTextLengthW(input);std::wstring value(length+1,L'\0');
    GetWindowTextW(input,value.data(),length+1);value.resize(length);
    auto first=value.find_first_not_of(L" \t\r\n");if(first==value.npos&&pendingAttachments.empty())return;
    auto item=ActiveChat();
    auto workspace=item?item->workspace:std::filesystem::path{};
    std::error_code workspaceError;
    if(!workspace.empty()&&!std::filesystem::is_directory(workspace,workspaceError)) {
        ShowModalMessage(app,L"The selected workspace is unavailable. Open Workspace and choose another folder.",L"Workspace",MB_OK|MB_ICONERROR);
        return;
    }
    value=first==value.npos?L"":value.substr(first,value.find_last_not_of(L" \t\r\n")-first+1);
    promptUsage={};
    promptRunStarted=0;
    chat::Message request{L"user",value};request.attachments=std::move(pendingAttachments);pendingAttachments.clear();
    auto display=value;
    if(!request.attachments.empty())display+=(display.empty()?L"":L"\n\n")+std::wstring(L"Attached: ")+chat::AttachmentNames(request.attachments);
    currentPrompt=messages.size();messages.push_back({L"user",display});PromptActivity(L"Preparing request");
    apiHistory.push_back(std::move(request));SetWindowTextW(input,L"");streamingMessage.reset();scroll=1000000;
    busy=true;
    promptRunStarted=GetTickCount64();
    PersistChat();
    try {
        if(workspace.empty())workspace=chat::ChatWorkspace(configDirectory,savedHistory.activeId);
        worker->Start(apiHistory,generation,std::move(workspace));
    }catch(...){busy=false;PromptActivity(L"Failed");promptRunStarted=0;currentPrompt.reset();messages.push_back({L"error",L"Unable to start the AI request. Please try again."});}
    SetWindowTextW(sendButton,busy?L"Stop agent":L"Send message");InvalidateRect(sendButton,nullptr,TRUE);
    InvalidateRect(app,nullptr,TRUE);
}
void PromptActivity(const std::wstring& state) {
    if(!currentPrompt)return;
    auto elapsed=promptUsage.elapsedMs+(promptRunStarted?GetTickCount64()-promptRunStarted:0);
    auto status=state.empty()?L"":state+L" \u00b7 ";
    messages[*currentPrompt].activity=status+L"Total: "+chat::TotalTokens(promptUsage)+
        L"\nInput: "+chat::MetricTokens(promptUsage.sentTokens,promptUsage.sentReports,promptUsage.calls)+
        L" \u00b7 Output: "+chat::MetricTokens(promptUsage.receivedTokens,promptUsage.receivedReports,promptUsage.calls)+
        L"\n"+std::to_wstring(promptUsage.calls)+(promptUsage.calls==1?L" model call":L" model calls")+
        L" \u00b7 "+chat::MetricSeconds(promptUsage.llmMs)+L" model time \u00b7 "+chat::MetricSeconds(elapsed)+L" elapsed";
}
void InterruptStep(const std::wstring& state) {
    if(!activeStep)return;
    auto& step=messages[*activeStep];
    auto tokens=step.stepSummary.rfind(L" \u00b7 ");
    auto status=step.stepSummary.rfind(L" \u00b7 ",tokens-1);
    auto usage=step.stepSummary.substr(tokens+3);
    step.stepSummary.replace(status+3,tokens-status-3,state);
    if(usage==L"tokens pending")step.stepSummary.replace(step.stepSummary.rfind(L" \u00b7 ")+3,usage.size(),L"tokens not reported");
    activeStep.reset();
}
void StopAgent() {
    if(!busy)return;
    worker->Cancel();++generation;busy=false;
    if(streamingMessage)messages[*streamingMessage].role=L"partial";
    PromptActivity(L"Stopped");
    promptRunStarted=0;
    InterruptStep(L"Stopped");
    streamingMessage.reset();currentPrompt.reset();
    SetWindowTextW(sendButton,L"Send message");InvalidateRect(sendButton,nullptr,TRUE);
    PersistChat();InvalidateRect(app,nullptr,TRUE);SetFocus(input);
}
void AddWatchLog(std::wstring text) {
    messages.push_back({L"tool_display",std::move(text)});
    scroll=1000000;
    PersistChat();InvalidateRect(app,nullptr,FALSE);
}
void StopWatch(bool log) {
    if(!watchEnabled)return;
    watchEnabled=false;
    watchGoal.clear();
    KillTimer(app,WatchTimer);
    UnregisterHotKey(app,WatchStopHotkey);
    SetWindowTextW(watchStartButton,L"Start watching");
    for(auto control:{watchIntervalInput,watchConditionInput,watchActionInput,watchRepeatButton})EnableWindow(control,TRUE);
    SetWindowTextW(sendButton,L"Send message");
    InvalidateRect(watchButton,nullptr,FALSE);InvalidateRect(watchStartButton,nullptr,FALSE);
    if(busy)StopAgent();
    if(currentPrompt){PromptActivity(L"Watch mode stopped");currentPrompt.reset();}
    if(log)AddWatchLog(L"Watch mode stopped.");
}
void ShowWatchPanel(bool visible) {
    if(visible)chatsVisible=false;
    watchPanelVisible=visible;
    if(visible&&GetWindowTextLengthW(watchIntervalInput)==0) {
        int seconds=15;
        try{seconds=chat::LoadConfig(configDirectory).watchIntervalSeconds;}catch(...){}
        SetWindowTextW(watchIntervalInput,std::to_wstring(seconds).c_str());
    }
    Layout();
    SetFocus(visible?(watchEnabled?watchStartButton:watchConditionInput):watchButton);
}
void StartWatchFromPanel() {
    if(watchEnabled){StopWatch();return;}
    if(busy){ShowModalMessage(app,L"Finish or stop the current request before starting Watch mode.",L"Watch mode",MB_OK);return;}
    auto interval=ControlText(app,WatchPanelInterval);
    auto condition=ControlText(app,WatchPanelCondition),action=ControlText(app,WatchPanelAction);
    try {
        const auto config=chat::LoadConfig(configDirectory);
        if(!config.toolAccess.computer)throw std::runtime_error("Watch mode requires Computer access in Settings > Tool Access.");
        if(interval.empty()||interval.size()>4||interval.find_first_not_of(L"0123456789")!=interval.npos)
            throw std::runtime_error("Enter a screenshot interval from 1 to 3600 seconds.");
        int seconds=std::stoi(interval);
        if(seconds<1||seconds>3600)throw std::runtime_error("Enter a screenshot interval from 1 to 3600 seconds.");
        if(condition.find_first_not_of(L" \r\n\t")==condition.npos||action.find_first_not_of(L" \r\n\t")==action.npos)
            throw std::runtime_error("Enter both a condition and an action.");
        watchIntervalMs=static_cast<UINT>(seconds)*1000;
    }
    catch(const std::exception& error){ShowModalMessage(app,chat::Wide(error.what()).c_str(),L"Watch mode",MB_OK|MB_ICONERROR);return;}
    if(!RegisterHotKey(app,WatchStopHotkey,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,VK_F8)) {
        ShowModalMessage(app,L"Ctrl+Alt+F8 is unavailable. Free that shortcut before starting Watch mode.",L"Watch mode",MB_OK|MB_ICONERROR);
        return;
    }
    watchEnabled=true;
    watchGoal=L"Condition:\n"+condition+L"\n\nAction when the condition is met:\n"+action;
    promptUsage={};promptRunStarted=0;
    currentPrompt=messages.size();
    auto summary=watchGoal+(watchRepeat?L"\n\nRepeat until stopped":L"\n\nRun once");
    messages.push_back({L"user",std::move(summary)});
    apiHistory.push_back({L"user",watchGoal});
    PromptActivity(L"Waiting for first screenshot");
    SetWindowTextW(watchStartButton,L"Stop watching");
    SetWindowTextW(sendButton,L"Stop watch mode");
    for(auto control:{watchIntervalInput,watchConditionInput,watchActionInput,watchRepeatButton})EnableWindow(control,FALSE);
    SetTimer(app,WatchTimer,watchIntervalMs,nullptr);
    scroll=1000000;PersistChat();InvalidateRect(app,nullptr,FALSE);
}
void RunWatchCycle() {
    if(!watchEnabled||watchGoal.empty()||busy||!IsWindowEnabled(app))return;
    KillTimer(app,WatchTimer);
    try {
        worker->Start(apiHistory,generation,{},watchGoal);
        busy=true;
        promptRunStarted=GetTickCount64();
        PromptActivity(L"Capturing screenshot");
        SetWindowTextW(sendButton,L"Stop agent");InvalidateRect(sendButton,nullptr,FALSE);
    }catch(...) {
        StopWatch();
        AddWatchLog(L"Could not start the Watch mode request.");
    }
}
void RecallPrompt(bool previous) {
    std::vector<std::wstring> prompts;
    for(const auto& message:apiHistory) {
        bool screenshot=std::any_of(message.attachments.begin(),message.attachments.end(),[](const auto& a){return a.name==L"Desktop screenshot";});
        if(message.role==L"user"&&!message.text.empty()&&!screenshot)prompts.push_back(message.text);
    }
    if(prompts.empty())return;
    if(!recalledPrompt) {
        if(!previous)return;
        promptRecallDraft=ControlText(app,3);promptDraftSelection=static_cast<DWORD>(SendMessageW(input,EM_GETSEL,0,0));recalledPrompt=prompts.size();
    }
    auto position=std::min(*recalledPrompt,prompts.size());
    if(previous){if(position>0)--position;}else if(position<prompts.size())++position;
    recallingPrompt=true;SetWindowTextW(input,position<prompts.size()?prompts[position].c_str():promptRecallDraft.c_str());recallingPrompt=false;
    if(position==prompts.size()) {
        SendMessageW(input,EM_SETSEL,LOWORD(promptDraftSelection),HIWORD(promptDraftSelection));recalledPrompt.reset();promptRecallDraft.clear();
    } else {recalledPrompt=position;auto end=GetWindowTextLengthW(input);SendMessageW(input,EM_SETSEL,end,end);}
    SendMessageW(input,EM_SCROLLCARET,0,0);
}
void AlignComposerBrush(HDC dc,HWND control);
LRESULT CALLBACK InputProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    if(message==WM_ERASEBKGND&&composerBackdropBrush) {
        auto dc=reinterpret_cast<HDC>(wParam);RECT rect{};GetClientRect(window,&rect);
        AlignComposerBrush(dc,window);FillRect(dc,&rect,composerBackdropBrush);return 1;
    }
    if(message==WM_DROPFILES)return SendMessageW(app,message,wParam,lParam);
    if(message==WM_KEYDOWN) {
        bool control=(GetKeyState(VK_CONTROL)&0x8000)!=0,shift=(GetKeyState(VK_SHIFT)&0x8000)!=0,alt=(GetKeyState(VK_MENU)&0x8000)!=0;
        if(control&&!alt) {
            if(wParam=='A'){SendMessageW(window,EM_SETSEL,0,-1);return 0;}
            if(wParam=='C'){SendMessageW(window,WM_COPY,0,0);return 0;}
            if(wParam=='X'){SendMessageW(window,WM_CUT,0,0);return 0;}
            if(wParam=='V'){SendMessageW(window,WM_PASTE,0,0);return 0;}
            if(wParam=='Z'){SendMessageW(window,WM_UNDO,0,0);return 0;}
        }
        if(!control&&!shift&&!alt&&(wParam==VK_UP||wParam==VK_DOWN)){RecallPrompt(wParam==VK_UP);return 0;}
    }
    if(message==WM_CHAR&&(GetKeyState(VK_CONTROL)&0x8000)&&(wParam==1||wParam==3||wParam==22||wParam==24||wParam==26))return 0;
    if(message==WM_CONTEXTMENU) {
        SetFocus(window);auto selection=static_cast<DWORD>(SendMessageW(window,EM_GETSEL,0,0));bool selected=LOWORD(selection)!=HIWORD(selection);
        auto menu=CreatePopupMenu();
        AppendMenuW(menu,MF_STRING|(SendMessageW(window,EM_CANUNDO,0,0)?0:MF_GRAYED),1,L"Undo\tCtrl+Z");AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING|(selected?0:MF_GRAYED),2,L"Cut\tCtrl+X");AppendMenuW(menu,MF_STRING|(selected?0:MF_GRAYED),3,L"Copy\tCtrl+C");
        AppendMenuW(menu,MF_STRING|((IsClipboardFormatAvailable(CF_UNICODETEXT)||IsClipboardFormatAvailable(CF_TEXT))?0:MF_GRAYED),4,L"Paste\tCtrl+V");
        AppendMenuW(menu,MF_STRING|(selected?0:MF_GRAYED),5,L"Delete");AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING|(GetWindowTextLengthW(window)>0?0:MF_GRAYED),6,L"Select all\tCtrl+A");
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        if(point.x==-1&&point.y==-1){RECT rect{};GetWindowRect(window,&rect);point={rect.left+Px(12),rect.top+Px(12)};}
        auto command=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,window,nullptr);DestroyMenu(menu);
        if(command==1)SendMessageW(window,WM_UNDO,0,0);else if(command==2)SendMessageW(window,WM_CUT,0,0);else if(command==3)SendMessageW(window,WM_COPY,0,0);else if(command==4)SendMessageW(window,WM_PASTE,0,0);else if(command==5)SendMessageW(window,WM_CLEAR,0,0);else if(command==6)SendMessageW(window,EM_SETSEL,0,-1);
        return 0;
    }
    if(message==WM_SETTEXT&&!recallingPrompt){recalledPrompt.reset();promptRecallDraft.clear();}
    if(message==WM_KEYDOWN&&wParam==VK_RETURN&&!(GetKeyState(VK_SHIFT)&0x8000)){Send();return 0;}
    if(message==WM_CHAR&&wParam==L'\r'&&!(GetKeyState(VK_SHIFT)&0x8000))return 0;
    LRESULT result=CallWindowProcW(oldInputProc,window,message,wParam,lParam);
    if(message==WM_SETTEXT) {
        Layout(true); // Multiline edits do not notify EN_CHANGE here.
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE);
    }
    if(message==WM_PAINT&&GetWindowTextLengthW(window)==0) {
        HDC dc=GetDC(window);RECT rect;GetClientRect(window,&rect);
        Text(dc,L"Ask anything or drop files...",rect,bodyFont,Muted);ReleaseDC(window,dc);
    }
    if(message==WM_SETFOCUS||message==WM_KILLFOCUS)InvalidateRect(window,nullptr,FALSE);
    return result;
}
LRESULT CALLBACK ButtonProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_MOUSEMOVE){TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,window,0};TrackMouseEvent(&tracking);InvalidateRect(window,nullptr,FALSE);}
    if(message==WM_MOUSELEAVE)InvalidateRect(window,nullptr,FALSE);
    return CallWindowProcW(oldButtonProc,window,message,wParam,lParam);
}
int CodeText(HDC dc,const chat::CodeBlock& block,RECT rect,bool paint) {
    int y=rect.top;
        SelectObject(dc,codeFont);TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);
        int cell=std::max(1L,metrics.tmAveCharWidth),line=std::max(1L,metrics.tmHeight)+Px(3);
        int columns=std::max(1,(static_cast<int>(rect.right-rect.left)-Px(24))/cell);
        int row=0,column=0;
        struct Glyph {wchar_t value;int row,column;chat::CodeColor color;};std::vector<Glyph> glyphs;
        auto colors=chat::Highlight(block.text,block.language);
        for(size_t i=0;i<block.text.size();++i) {
            wchar_t c=block.text[i];if(c==L'\r')continue;
            if(c==L'\n'){++row;column=0;continue;}
            if(c==L'\t'){int spaces=4-column%4;while(spaces--){if(column>=columns){++row;column=0;}if(paint)glyphs.push_back({L' ',row,column,colors[i]});++column;}continue;}
            if(column>=columns){++row;column=0;}
            if(paint)glyphs.push_back({c,row,column,colors[i]});++column;
        }
        int rows=row+1;if(!block.text.empty()&&block.text.back()==L'\n'&&row>0)--rows;
        int height=Px(36)+rows*line+Px(12);
        if(paint) {
            Round(dc,{rect.left,y,rect.right,y+height},Panel,Px(8));
            Text(dc,block.language.empty()?L"code":block.language,{rect.left+Px(12),y+Px(8),rect.right-Px(12),y+Px(28)},smallFont,Muted,DT_SINGLELINE|DT_NOPREFIX);
            SelectObject(dc,codeFont);SetBkMode(dc,TRANSPARENT);
            for(const auto& glyph:glyphs) {
                COLORREF ink=Ink;
                switch(glyph.color){case chat::CodeColor::String:ink=RGB(206,145,120);break;case chat::CodeColor::Comment:ink=RGB(106,153,85);break;case chat::CodeColor::Keyword:ink=RGB(197,134,192);break;case chat::CodeColor::Variable:ink=RGB(156,220,254);break;case chat::CodeColor::Tag:ink=RGB(86,156,214);break;case chat::CodeColor::Number:ink=RGB(181,206,168);break;default:break;}
                RecordGlyphs(dc,std::wstring(1,glyph.value),rect.left+Px(12)+glyph.column*cell,y+Px(36)+glyph.row*line);
                SetTextColor(dc,ink);TextOutW(dc,rect.left+Px(12)+glyph.column*cell,y+Px(36)+glyph.row*line,&glyph.value,1);
            }
        }
    return height+Px(8);
}
int PlainResponseText(HDC dc,const std::wstring& value,RECT rect,bool paint,COLORREF color) {
    int y=rect.top;
    for(const auto& block:chat::FormatBlocks(value)) {
        if(block.code){y+=CodeText(dc,block,{rect.left,y,rect.right,y},paint);continue;}
        RECT measured{rect.left,y,rect.right,y};SelectObject(dc,bodyFont);
        DrawTextW(dc,block.text.c_str(),-1,&measured,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
        if(paint)Text(dc,block.text,measured,bodyFont,color);y=measured.bottom;
    }
    return y-rect.top;
}
HFONT MarkdownFont(int heading,unsigned style) {
    auto key=std::make_pair(heading,style);auto existing=markdownFonts.find(key);if(existing!=markdownFonts.end())return existing->second;
    int sizes[]{16,26,23,20,18,16,16};int size=sizes[std::clamp(heading,0,6)];
    if((style&chat::MdCode)&&!heading)size=14;
    auto font=CreateFontW(-Px(size),0,0,0,(heading||style&chat::MdBold)?FW_SEMIBOLD:FW_NORMAL,style&chat::MdItalic,style&chat::MdLink,style&chat::MdStrike,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,style&chat::MdCode?L"Consolas":L"Segoe UI");
    markdownFonts.emplace(key,font);return font;
}
bool SafeResponseLink(const std::wstring& href) {
    if(href.find_first_of(L"\r\n\t")!=href.npos||href.find(L'\0')!=href.npos)return false;
    return _wcsnicmp(href.c_str(),L"https://",8)==0||_wcsnicmp(href.c_str(),L"http://",7)==0||_wcsnicmp(href.c_str(),L"mailto:",7)==0;
}
std::filesystem::path ResponseWorkspace() {
    if(auto item=ActiveChat())
        return item->workspace.empty()?configDirectory/L".workspace"/item->id:item->workspace;
    return {};
}
std::wstring DecodeFileLink(const std::wstring& href) {
    auto bytes=chat::Utf8(href);
    auto hex=[](char c) {
        if(c>='0'&&c<='9')return c-'0';
        if(c>='a'&&c<='f')return c-'a'+10;
        if(c>='A'&&c<='F')return c-'A'+10;
        return -1;
    };
    std::string decoded;
    for(size_t i=0;i<bytes.size();++i) {
        if(bytes[i]=='%'&&i+2<bytes.size()) {
            int high=hex(bytes[i+1]),low=hex(bytes[i+2]);
            if(high>=0&&low>=0){decoded+=static_cast<char>(high*16+low);i+=2;continue;}
        }
        decoded+=bytes[i];
    }
    try{return chat::Wide(decoded);}catch(const std::exception&){return {};}
}
std::vector<chat::MdRun> WorkspaceResponseRuns(const std::vector<chat::MdRun>& runs) {
    auto workspace=ResponseWorkspace();
    std::vector<chat::MdRun> result;
    for(auto run:runs) {
        if((run.style&chat::MdImage)||SafeResponseLink(run.href)) {
            result.push_back(std::move(run));continue;
        }
        if(run.style&chat::MdLink) {
            auto path=DecodeFileLink(run.href);
            if(chat::IsWorkspaceFile(workspace,path))run.href=std::move(path);
            else {run.style&=~chat::MdLink;run.href.clear();}
            result.push_back(std::move(run));continue;
        }
        if(run.style&chat::MdCode) {
            if(chat::IsWorkspaceFile(workspace,run.text)){run.href=run.text;run.style|=chat::MdLink;}
            result.push_back(std::move(run));continue;
        }
        constexpr std::wstring_view separators=L" \t\r\n\"<>|";
        constexpr std::wstring_view leading=L"([{'‘“";
        constexpr std::wstring_view trailing=L")]},;:.!'’”";
        size_t copied=0;
        for(size_t start=run.text.find_first_not_of(separators);start!=run.text.npos;) {
            auto end=run.text.find_first_of(separators,start);
            if(end==run.text.npos)end=run.text.size();
            auto first=run.text.find_first_not_of(leading,start);
            if(first<end) {
                auto last=run.text.find_last_not_of(trailing,end-1);
                if(last!=run.text.npos&&last>=first) {
                    auto path=run.text.substr(first,last-first+1);
                    auto hint=path.find_first_of(L"./\\",path.front()==L'.'?1:0);
                    if(hint!=path.npos&&chat::IsWorkspaceFile(workspace,path)) {
                        if(first>copied)result.push_back({run.text.substr(copied,first-copied),run.style,{}});
                        result.push_back({path,run.style|chat::MdLink,path});
                        copied=last+1;
                    }
                }
            }
            start=run.text.find_first_not_of(separators,end);
        }
        if(copied<run.text.size())result.push_back({run.text.substr(copied),run.style,{}});
    }
    return result;
}
int ChatImagePreview(HDC dc,const chat::MdRun& run,RECT rect,bool paint) {
    auto workspace=chat::ValidChatId(savedHistory.activeId)?configDirectory/L".workspace"/savedHistory.activeId:std::filesystem::path{};
    if(auto item=ActiveChat();item&&!item->workspace.empty())workspace=item->workspace;
    auto source=chat::ResolveImageSource(workspace,run.href);
    auto image=chatImages.Get(source,paint);
    if(!image||image->width<=0) {
        std::wstring label=image?image->error:L"Loading image...";
        if(!run.text.empty())label+=L" · "+run.text;
        if(paint){Round(dc,{rect.left,rect.top,rect.right,rect.top+Px(48)},Surface,Px(6));Text(dc,label,{rect.left+Px(12),rect.top,rect.right-Px(12),rect.top+Px(48)},smallFont,Muted,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);}
        return Px(56);
    }
    auto size=chat::FitChatImage(image->width,image->height,rect.right-rect.left,Px(420));
    if(paint&&image->bitmap&&size.cx>0&&size.cy>0) {
        auto memory=CreateCompatibleDC(dc);auto previous=SelectObject(memory,image->bitmap);
        int saved=SaveDC(dc);SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
        StretchBlt(dc,rect.left,rect.top,size.cx,size.cy,memory,0,0,image->width,image->height,SRCCOPY);
        RestoreDC(dc,saved);SelectObject(memory,previous);DeleteDC(memory);
        if(chat::WebImageSource(source))responseLinks.push_back({{rect.left,rect.top,rect.left+size.cx,rect.top+size.cy},source});
    }
    else if(paint){Round(dc,{rect.left,rect.top,rect.left+size.cx,rect.top+size.cy},Surface,Px(6));Text(dc,L"Loading image...",{rect.left+Px(12),rect.top,rect.left+size.cx,rect.top+size.cy},smallFont,Muted,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);}
    return size.cy+Px(12);
}
int RichText(HDC dc,const std::vector<chat::MdRun>& runs,RECT rect,bool paint,COLORREF color,int heading=0,int align=0,bool bold=false) {
    struct Piece {std::wstring text,href;HFONT font;unsigned style;int x,width,ascent,height;};
    std::vector<Piece> line;int y=rect.top,x=0,ascent=0,descent=0;
    int width=std::max(1L,rect.right-rect.left);
    auto flush=[&] {
        if(line.empty()){SelectObject(dc,MarkdownFont(heading,0));TEXTMETRICW tm{};GetTextMetricsW(dc,&tm);ascent=tm.tmAscent;descent=tm.tmDescent;}
        int offset=align==2?std::max(0,(width-x)/2):align==3?std::max(0,width-x):0;
        if(paint)for(const auto& piece:line) {
            int left=rect.left+offset+piece.x,top=y+ascent-piece.ascent;
            if(piece.style&chat::MdCode)Round(dc,{left,top-Px(1),left+piece.width,top+piece.height+Px(1)},Surface,Px(3));
            SelectObject(dc,piece.font);SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,piece.style&chat::MdLink?RGB(110,180,245):piece.style&chat::MdCode?RGB(220,190,160):color);
            TextOutW(dc,left+((piece.style&chat::MdCode)?Px(3):0),top,piece.text.c_str(),static_cast<int>(piece.text.size()));
            RecordGlyphs(dc,piece.text,left+((piece.style&chat::MdCode)?Px(3):0),top);
            if(!piece.href.empty())responseLinks.push_back({{left,top,left+piece.width,top+piece.height},piece.href,!SafeResponseLink(piece.href)});
        }
        y+=ascent+descent+Px(4);line.clear();x=ascent=descent=0;
    };
    for(const auto& run:WorkspaceResponseRuns(runs)) {
        if((run.style&chat::MdImage)||((run.style&chat::MdLink)&&SafeResponseLink(run.href)&&chat::ImageLink(run.href))) {
            if(!line.empty())flush();
            y+=ChatImagePreview(dc,run,{rect.left,y,rect.right,y},paint);continue;
        }
        unsigned style=run.style|(bold?chat::MdBold:0);HFONT font=MarkdownFont(heading,style);
        SelectObject(dc,font);TEXTMETRICW tm{};GetTextMetricsW(dc,&tm);
        size_t position=0;
        while(position<run.text.size()) {
            wchar_t c=run.text[position];if(c==L'\r'){++position;continue;}if(c==L'\n'){flush();SelectObject(dc,font);++position;continue;}
            bool space=!(style&chat::MdCode)&&(c==L' '||c==L'\t');size_t end=position+1;
            while(end<run.text.size()&&run.text[end]!=L'\n'&&run.text[end]!=L'\r'&&((style&chat::MdCode)||((run.text[end]==L' '||run.text[end]==L'\t')==space)))++end;
            std::wstring token=run.text.substr(position,end-position);std::replace(token.begin(),token.end(),L'\t',L' ');position=end;
            if(space&&x==0)continue;
            size_t start=0;
            while(start<token.size()) {
                SelectObject(dc,font);int padding=(style&chat::MdCode)?Px(6):0;SIZE extent{};
                GetTextExtentPoint32W(dc,token.data()+start,static_cast<int>(token.size()-start),&extent);
                if(x&&extent.cx+padding>width-x){flush();SelectObject(dc,font);if(space)break;}
                int fit=0;GetTextExtentExPointW(dc,token.data()+start,static_cast<int>(token.size()-start),std::max(1,width-x-padding),&fit,nullptr,&extent);
                size_t take=static_cast<size_t>(std::max(1,fit));take=std::min(take,token.size()-start);
                if(take<token.size()-start&&token[start+take-1]>=0xd800&&token[start+take-1]<=0xdbff){if(take>1)--take;else ++take;}
                GetTextExtentPoint32W(dc,token.data()+start,static_cast<int>(take),&extent);
                line.push_back({token.substr(start,take),run.href,font,style,x,static_cast<int>(extent.cx)+padding,static_cast<int>(tm.tmAscent),static_cast<int>(tm.tmHeight)});
                x+=extent.cx+padding;ascent=std::max(ascent,static_cast<int>(tm.tmAscent));descent=std::max(descent,static_cast<int>(tm.tmDescent));start+=take;
                if(start<token.size())flush();
            }
        }
    }
    if(!line.empty()||y==rect.top)flush();return y-rect.top;
}
int ResponseText(HDC dc,const std::wstring& value,RECT rect,bool paint,COLORREF color,bool markdown) {
    if(!markdown)return PlainResponseText(dc,value,rect,paint,color);
    int y=rect.top;
    for(const auto& block:chat::ParseMarkdown(value)) {
        int left=rect.left+Px(block.quote*16+(block.indent?((block.indent-1)*24+32):0));
        int top=y;if(block.kind==chat::MdKind::Heading&&y>rect.top)y+=Px(6);
        if(block.kind==chat::MdKind::Code)y+=CodeText(dc,{block.text,block.language,true},{left,y,rect.right,y},paint);
        else if(block.kind==chat::MdKind::Rule){if(paint)Line(dc,left,y+Px(10),rect.right,y+Px(10));y+=Px(24);}
        else if(block.kind==chat::MdKind::Table) {
            size_t columns=0;for(const auto& row:block.rows)columns=std::max(columns,row.size());
            if(!columns)continue;
            int cellWidth=std::max(1,static_cast<int>(rect.right-left)/static_cast<int>(columns));
            for(const auto& row:block.rows) {
                int height=0;
                for(size_t i=0;i<row.size();++i)height=std::max(height,RichText(dc,row[i].runs,{left+static_cast<int>(i)*cellWidth+Px(8),0,left+static_cast<int>(i+1)*cellWidth-Px(8),0},false,color,0,row[i].align,row[i].header)+Px(16));
                if(paint)for(size_t i=0;i<row.size();++i) {
                    int x=left+static_cast<int>(i)*cellWidth;RECT cell{x,y,x+cellWidth,y+height};
                    if(row[i].header)Fill(dc,cell,Panel);
                    SaveDC(dc);IntersectClipRect(dc,cell.left+1,cell.top+1,cell.right,cell.bottom);
                    RichText(dc,row[i].runs,{x+Px(8),y+Px(8),x+cellWidth-Px(8),y+height-Px(8)},true,color,0,row[i].align,row[i].header);RestoreDC(dc,-1);
                    Line(dc,cell.left,cell.top,cell.right,cell.top);Line(dc,cell.left,cell.bottom-1,cell.right,cell.bottom-1);
                    Line(dc,cell.left,cell.top,cell.left,cell.bottom);Line(dc,cell.right-1,cell.top,cell.right-1,cell.bottom);
                }
                y+=height;
            }
            y+=Px(10);
        } else {
            if(paint&&!block.marker.empty())Text(dc,block.marker,{left-Px(36),y,left-Px(8),y+Px(28)},bodyFont,color,DT_SINGLELINE|DT_RIGHT|DT_NOPREFIX);
            y+=RichText(dc,block.runs,{left,y,rect.right,y},paint,color,block.heading);
            y+=Px(block.indent?4:10);
        }
        if(paint)for(int quote=0;quote<block.quote;++quote)Line(dc,rect.left+Px(quote*16+2),top,rect.left+Px(quote*16+2),y-Px(4),RGB(80,80,80),Px(2));
    }
    return y-rect.top;
}
int UserImagePreviews(HDC dc,const std::wstring& text,RECT rect,bool paint) {
    int y=rect.top;
    auto render=[&](const std::vector<chat::MdRun>& runs){for(const auto& run:runs)if((run.style&chat::MdImage)||((run.style&chat::MdLink)&&chat::ImageLink(run.href)))y+=ChatImagePreview(dc,run,{rect.left,y,rect.right,y},paint);};
    for(const auto& block:chat::ParseMarkdown(text)){render(block.runs);for(const auto& row:block.rows)for(const auto& cell:row)render(cell.runs);}
    return y-rect.top;
}
constexpr int StepDetailPadding=8;
constexpr int StepLabelInset=30;
int MessageHeight(HDC dc,const chat::Message& message,int width) {
    if(message.role==L"tool_display")
        return Px(28)+(message.stepExpanded?2*Px(StepDetailPadding)+ResponseText(dc,message.text,{Px(StepLabelInset),0,width,0},false,Muted,false):0);
    bool user=message.role==L"user";
    int textWidth=user?width*3/4-Px(32):width;
    if(!user)return ResponseText(dc,message.text,{0,0,textWidth,0},false,Ink,message.role==L"assistant"||message.role==L"streaming"||message.role==L"partial");
    RECT rect{0,0,textWidth,0};SelectObject(dc,bodyFont);
    DrawTextW(dc,message.text.c_str(),-1,&rect,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
    return rect.bottom+UserImagePreviews(dc,message.text,{0,0,textWidth,0},false)+Px(24);
}
struct ChatItem {
    size_t index;
    int height, gap;
    int panelHeight=0;
    bool header=false, divider=false;
};
int ActivityHeader(HDC dc,const std::wstring& activity,RECT rect,bool paint) {
    auto details=NormalizeLineBreaks(activity,false);
    std::wstring total;
    constexpr wchar_t completed[]=L"Complete \u00b7 ";
    if(details.rfind(completed,0)==0)details.erase(0,std::size(completed)-1);
    auto start=details.rfind(L"Total: ",0)==0?0:details.find(L" \u00b7 Total: ");
    auto end=details.find(L'\n');
    if(start!=details.npos&&start<end) {
        auto totalStart=start?start+3:0;
        total=details.substr(totalStart,end==details.npos?end:end-totalStart);
        if(end==details.npos)details.erase(start);
        else details.erase(start,end-start+(start?0:1));
    }
    for(size_t newline=details.find(L'\n');newline!=details.npos;newline=details.find(L'\n',newline+3))
        details.replace(newline,1,L" \u00b7 ");
    SelectObject(dc,smallFont);
    RECT stats{rect.left+Px(12),rect.top+Px(8),rect.right-Px(12),rect.top+Px(8)};
    int totalWidth=0;
    if(!total.empty()) {
        SIZE size{};GetTextExtentPoint32W(dc,total.c_str(),static_cast<int>(total.size()),&size);
        totalWidth=std::min(static_cast<int>(size.cx),std::max(0,static_cast<int>(stats.right-stats.left)/2));
        stats.right-=totalWidth+Px(12);
    }
    DrawTextW(dc,details.c_str(),-1,&stats,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
    TEXTMETRICW font{};GetTextMetricsW(dc,&font);
    int height=std::max(static_cast<int>(stats.bottom-stats.top),static_cast<int>(font.tmHeight))+2*Px(8);
    if(paint) {
        Text(dc,details,stats,smallFont,Ink);
        if(totalWidth)Text(dc,total,{rect.right-Px(12)-totalWidth,stats.top,rect.right-Px(12),rect.top+height},smallFont,Ink,
            DT_SINGLELINE|DT_RIGHT|DT_END_ELLIPSIS|DT_NOPREFIX);
    }
    return height;
}
std::vector<ChatItem> ChatItems(HDC dc,int width) {
    std::vector<ChatItem> items;
    auto append=[&](size_t index) {
        items.push_back({index,MessageHeight(dc,messages[index],width),Px(Space)});
    };
    for(size_t begin=0;begin<messages.size();) {
        if(messages[begin].role!=L"user"){append(begin++);continue;}
        size_t end=begin+1;
        while(end<messages.size()&&messages[end].role!=L"user")++end;
        append(begin);

        const auto& activity=messages[begin].activity;
        size_t panel=items.size();
        if(!activity.empty()) {
            items.push_back({begin,ActivityHeader(dc,activity,{0,0,width,0},false),0,0,true});
        }
        int panelHeight=items.size()>panel?items.back().height:0;
        for(size_t index=begin+1;index<end;++index) {
            if(messages[index].role!=L"tool_display")continue;
            bool divider=items.size()>panel;
            auto height=MessageHeight(dc,messages[index],width)+(divider?1:0);
            items.push_back({index,height,0,0,false,divider});
            panelHeight+=height;
        }
        if(items.size()>panel) {
            items[panel].panelHeight=panelHeight;
            items.back().gap=Px(Space);
        }
        for(size_t index=begin+1;index<end;++index)
            if(messages[index].role!=L"tool_display")append(index);
        begin=end;
    }
    return items;
}
void ComposerBackground(HDC dc) {
    auto rect=layout.composer;int width=rect.right-rect.left,height=rect.bottom-rect.top;
    if(width<=0||height<=0)return;
    // Blur a reduced backdrop, then tint it; work stays proportional to the prompt size.
    int smallWidth=std::max(1,width/4),smallHeight=std::max(1,height/4);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=smallWidth;
    info.bmiHeader.biHeight=-smallHeight;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* data=nullptr;auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
    auto sample=CreateCompatibleDC(dc);auto previous=SelectObject(sample,bitmap);
    if(!bitmap||!data||!sample){if(sample){SelectObject(sample,previous);DeleteDC(sample);}if(bitmap)DeleteObject(bitmap);Fill(dc,rect,Surface);return;}
    SetStretchBltMode(sample,HALFTONE);SetBrushOrgEx(sample,0,0,nullptr);
    StretchBlt(sample,0,0,smallWidth,smallHeight,dc,rect.left,rect.top,width,height,SRCCOPY);GdiFlush();
    auto pixels=static_cast<unsigned char*>(data);std::vector<unsigned char> scratch(static_cast<size_t>(smallWidth)*smallHeight*4);
    for(int pass=0;pass<2;++pass) {
        for(int y=0;y<smallHeight;++y)for(int x=0;x<smallWidth;++x)for(int channel=0;channel<3;++channel) {
            int sum=0;
            for(int delta=-2;delta<=2;++delta) {
                int sx=pass?x:std::clamp(x+delta,0,smallWidth-1),sy=pass?std::clamp(y+delta,0,smallHeight-1):y;
                sum+=pixels[(static_cast<size_t>(sy)*smallWidth+sx)*4+channel];
            }
            scratch[(static_cast<size_t>(y)*smallWidth+x)*4+channel]=static_cast<unsigned char>(sum/5);
        }
        memcpy(pixels,scratch.data(),scratch.size());
    }
    for(size_t i=0;i<scratch.size();i+=4)for(int channel=0;channel<3;++channel)
        pixels[i+channel]=static_cast<unsigned char>((pixels[i+channel]*24+36*76)/100);
    auto full=CreateCompatibleDC(dc);auto fullBitmap=CreateCompatibleBitmap(dc,width,height);auto old=SelectObject(full,fullBitmap);
    SetStretchBltMode(full,HALFTONE);SetBrushOrgEx(full,0,0,nullptr);
    StretchBlt(full,0,0,width,height,sample,0,0,smallWidth,smallHeight,SRCCOPY);
    auto brush=CreatePatternBrush(fullBitmap);
    if(brush){if(composerBackdropBrush)DeleteObject(composerBackdropBrush);composerBackdropBrush=brush;}
    BitBlt(dc,rect.left,rect.top,width,height,full,0,0,SRCCOPY);
    SelectObject(full,old);DeleteObject(fullBitmap);DeleteDC(full);
    SelectObject(sample,previous);DeleteObject(bitmap);DeleteDC(sample);
    RedrawWindow(input,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE);
    InvalidateRect(sendButton,nullptr,FALSE);InvalidateRect(clearAttachmentsButton,nullptr,FALSE);
}
void AlignComposerBrush(HDC dc,HWND control) {
    RECT rect{};GetWindowRect(control,&rect);MapWindowPoints(nullptr,app,reinterpret_cast<POINT*>(&rect),2);
    SetBrushOrgEx(dc,layout.composer.left-rect.left,layout.composer.top-rect.top,nullptr);
}
void Paint(HDC dc) {
    responseLinks.clear();textGlyphs.clear();stepHits.clear();captureText=false;
    auto& r=layout;
    Fill(dc,r.client,Background);
    Text(dc,L"\uf264",{Px(Space),0,Px(Space+24),Px(Header)},navIconFont,Ink,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    Line(dc,0,Px(Header)-1,r.client.right,Px(Header)-1);
    Line(dc,sideWidth,Px(Header),sideWidth,r.client.bottom);
    if(chatsVisible) {
        Text(dc,L"CHATS",{sideWidth+Px(12),Px(Header),chatsRight-Px(12),Px(Header+48)},
            labelFont,Ink,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        Line(dc,sideWidth,Px(Header+48)-1,chatsRight,Px(Header+48)-1);
    }else if(watchPanelVisible) {
        auto left=sideWidth+Px(12),right=watchPanelRight-Px(12);
        Text(dc,L"WATCH MODE",{left,Px(Header),right,Px(Header+48)},labelFont,Ink,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        Line(dc,sideWidth,Px(Header+48)-1,watchPanelRight,Px(Header+48)-1);
        const wchar_t* labels[]{L"Screenshot interval (seconds)",L"Condition to watch for",L"Action when the condition is met"};
        const int positions[]{60,128,234};
        for(size_t i=0;i<std::size(labels);++i)
            Text(dc,labels[i],{left,Px(Header+positions[i]),right,Px(Header+positions[i]+24)},smallFont,Ink,
                DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        Text(dc,watchEnabled?L"Watching the desktop. Ctrl+Alt+F8 stops.":L"Desktop screenshots are sent to the model.",
            {left,Px(Header+438),right,Px(Header+486)},smallFont,Muted);
    }else if(workspaceView.visible&&!(workspaceOnly&&(previewActive||terminalActive))) {
        Fill(dc,{sideWidth+1,Px(Header),workspaceRight,r.client.bottom},Background);
        Text(dc,L"WORKSPACE",{sideWidth+Px(12),Px(Header),workspaceRight-Px(48),Px(Header+48)},
            labelFont,Ink,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        Line(dc,sideWidth,Px(Header+48)-1,workspaceRight,Px(Header+48)-1);
    }
    if(leftPanelRight>sideWidth&&!workspaceOnly&&!watchOnly&&!chatsOnly)
        Line(dc,leftPanelRight-1,Px(Header),leftPanelRight-1,r.client.bottom,resizingLeftPanel?Muted:Border);
    if(workspaceOnly||watchOnly||chatsOnly||previewActive||terminalActive)return;
    SaveDC(dc);IntersectClipRect(dc,r.conversation.left,r.conversation.top,r.conversation.right,r.conversation.bottom);
    int width=r.column.right-r.column.left;
    auto items=ChatItems(dc,width);
    int total=0;for(const auto& item:items)total+=item.height+item.gap;
    if(busy&&!streamingMessage)total+=Px(40);
    // Leave enough scrollable space to bring the last message above the floating prompt.
    if(total>0)total+=r.client.bottom-r.composer.top;
    scroll=std::clamp(scroll,0,std::max(0,total-static_cast<int>(r.conversation.bottom-r.conversation.top)));
    if(conversationExtent!=total||conversationPage!=std::max(1L,r.conversation.bottom-r.conversation.top)) {
        conversationExtent=total;conversationPage=std::max(1L,r.conversation.bottom-r.conversation.top);
    }
    InvalidateRect(conversationScroll,nullptr,FALSE);
    UpdateWindow(conversationScroll);
    ShowWindow(conversationScroll,total>r.conversation.bottom-r.conversation.top?SW_SHOW:SW_HIDE);
    int y=r.conversation.top-scroll;
    for(size_t position=0;position<items.size();++position) {
        const auto& item=items[position];
        auto index=item.index;
        const auto& message=messages[index];
        bool user=message.role==L"user"&&!item.header;int height=item.height;
        if(item.panelHeight&&y+item.panelHeight>r.conversation.top&&y<r.conversation.bottom)
            Fill(dc,{r.column.left,y,r.column.right,y+item.panelHeight},Surface);
        if(!HasTextSelection()&&!dragText&&(y+height<r.conversation.top||y>=r.conversation.bottom)){y+=height+item.gap;continue;}
        captureText=true;textMessage=position;textOffset=0;
        int left=user?r.column.left+width/4:r.column.left;
        if(user)Fill(dc,{left,y,r.column.right,y+height},Surface);
        int padding=user?Px(16):0,topPadding=user?Px(12):0;
        auto color=message.role==L"error"?RGB(244,161,148):message.role==L"tool_display"?Muted:Ink;
        if(item.header) {
            ActivityHeader(dc,message.activity,{left,y,r.column.right,y+height},true);
        } else if(message.role==L"tool_display") {
            if(item.divider)Line(dc,left,y,r.column.right,y);
            int top=y+(item.divider?1:0);
            RECT row{left,top,r.column.right,top+Px(28)},visible{};
            if(IntersectRect(&visible,&row,&r.conversation))stepHits.push_back({visible,index});
            if(!item.panelHeight&&!item.divider)Fill(dc,{left,y,row.right,y+height},Surface);
            auto summary=message.stepSummary;
            if(summary.empty()) {
                summary=message.text.substr(0,message.text.find_first_of(L"\r\n"));
                if(summary.empty()||summary.rfind(L"```",0)==0)summary=L"Tool activity";
                summary+=L" \u00b7 0 tokens";
            }
            auto separator=summary.rfind(L" \u00b7 ");
            auto usage=summary.substr(separator+3);
            auto label=summary.substr(0,separator);
            constexpr wchar_t completed[]=L" \u00b7 Complete";
            constexpr auto completedLength=std::size(completed)-1;
            if(label.size()>=completedLength&&label.compare(label.size()-completedLength,completedLength,completed)==0)
                label.resize(label.size()-completedLength);
            constexpr UINT flags=DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX;
            int textTop=top+Px(4);
            Text(dc,DisclosureChevron(message.stepExpanded),{left+Px(8),textTop,left+Px(24),row.bottom},captionIconFont,Muted,flags);
            SelectObject(dc,smallFont);SIZE extent{};
            GetTextExtentPoint32W(dc,usage.c_str(),static_cast<int>(usage.size()),&extent);
            int usageLeft=std::max(left+Px(StepLabelInset),static_cast<int>(row.right)-Px(10)-static_cast<int>(extent.cx));
            Text(dc,label,{left+Px(StepLabelInset),textTop,usageLeft-Px(8),row.bottom},stepFont,Ink,flags);
            Text(dc,usage,{usageLeft,textTop,row.right-Px(10),row.bottom},smallFont,Muted,flags);
            if(message.stepExpanded)ResponseText(dc,message.text,{left+Px(StepLabelInset),row.bottom+Px(StepDetailPadding),r.column.right,y+height-Px(StepDetailPadding)},true,Muted,false);
        } else if(user) {
            RECT textRect{left+padding,y+topPadding,r.column.right-padding,y+topPadding};SelectObject(dc,bodyFont);
            DrawTextW(dc,message.text.c_str(),-1,&textRect,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
            Text(dc,message.text,textRect,bodyFont,color);
            UserImagePreviews(dc,message.text,{left+padding,textRect.bottom,r.column.right-padding,y+height},true);
        }
        else ResponseText(dc,message.text,{left,y,r.column.right,y+height},true,color,message.role==L"assistant"||message.role==L"streaming"||message.role==L"partial");
        captureText=false;y+=height+item.gap;
    }
    for(const auto& glyph:textGlyphs)if(glyph.position>=std::min(textAnchor,textEnd)&&glyph.position<std::max(textAnchor,textEnd)) {
        auto rect=glyph.rect;PatBlt(dc,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,DSTINVERT);
    }
    if(busy&&!streamingMessage)Text(dc,L"Thinking...",{r.column.left,y,r.column.right,y+Px(28)},bodyFont,Muted);
    RestoreDC(dc,-1);
    ComposerBackground(dc);
    if(!pendingAttachments.empty())Text(dc,L"Attached: "+chat::AttachmentNames(pendingAttachments),{r.composer.left+Px(24),r.composer.top+Px(12),r.composer.right-Px(56),r.composer.top+Px(36)},smallFont,Ink,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    // The composer stays rectangular, with the same 16px inset on all sides.
}
void DrawButton(const DRAWITEMSTRUCT& item) {
    HDC dc=item.hDC;RECT rect=item.rcItem;
    POINT cursor;GetCursorPos(&cursor);ScreenToClient(item.hwndItem,&cursor);
    bool hover=PtInRect(&rect,cursor)!=FALSE,pressed=(item.itemState&ODS_SELECTED)!=0;
    bool caption=item.CtlID>=10&&item.CtlID<=12;
    bool watch=item.CtlID==14;
    bool picker=item.CtlID==15;
    bool terminal=item.CtlID==25;
    bool watchControl=item.CtlID==WatchPanelStart||item.CtlID==WatchPanelRepeat;
    bool settings=item.CtlID==2;
    bool send=item.CtlID==5,clearAttachments=item.CtlID==6;
    bool modal=GetPropW(GetParent(item.hwndItem),L"ModalOriginalProc")!=nullptr;
    COLORREF background=(send||clearAttachments)?Surface:settings||picker?Background:caption?(modal?ModalHeader:RGB(28,28,28)):Panel;
    if(watch&&(watchEnabled||watchPanelVisible))background=watchEnabled?RGB(39,69,58):Surface;
    if((item.CtlID==8&&workspaceRight>sideWidth)||(item.CtlID==9&&chatsVisible))background=Surface;
    if(terminal&&terminalActive)background=Surface;
    if(hover||pressed)background=item.CtlID==12?RGB(196,43,28):(pressed?RGB(62,62,62):RGB(47,47,47));
    if((send||clearAttachments)&&!hover&&!pressed&&composerBackdropBrush) {
        AlignComposerBrush(dc,item.hwndItem);FillRect(dc,&rect,composerBackdropBrush);
    }else Fill(dc,rect,background);
    if(watchControl) {
        wchar_t captionText[64]{};GetWindowTextW(item.hwndItem,captionText,static_cast<int>(std::size(captionText)));
        Text(dc,captionText,rect,smallFont,(item.itemState&ODS_DISABLED)?Muted:Ink,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    }else if(clearAttachments) {
        Text(dc,L"\uf659",rect,captionIconFont,Ink,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    } else if(send) {
        // stop-fill, send-fill
        Text(dc,busy||watchEnabled?L"\uf592":L"\uf6b9",rect,navIconFont,Ink,
            DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    } else if(settings) {
        Text(dc,L"\uf3e5",rect,navIconFont,Ink,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    } else if(!caption) {
        // folder-plus, folder, terminal, eye, chat, plus-lg
        const wchar_t* glyph=picker?L"\uf3d3":item.CtlID==8?L"\uf3d7":terminal?L"\uf5c3":
            watch?L"\uf341":item.CtlID==9?L"\uf264":L"\uf64d";
        Text(dc,glyph,rect,navIconFont,Ink,DT_SINGLELINE|DT_VCENTER|DT_CENTER|DT_NOPREFIX);
        if(!picker) {
            Line(dc,rect.left,rect.bottom-1,rect.right,rect.bottom-1,Border);
            Line(dc,rect.right-1,rect.top,rect.right-1,rect.bottom,Border);
        }
    } else {
        const wchar_t* glyph=item.CtlID==10?L"\uf63b":item.CtlID==12?L"\uf659":IsZoomed(app)?L"\uf759":L"\uf584";
        Text(dc,glyph,rect,captionIconFont,Ink,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    }
    if(caption)Line(dc,rect.left,rect.bottom-1,rect.right,rect.bottom-1,Border);
    if(!settings&&(item.itemState&ODS_FOCUS)){RECT focus=rect;InflateRect(&focus,-Px(4),-Px(4));DrawFocusRect(dc,&focus);}
}
LRESULT CALLBACK ModalChromeProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    auto original=reinterpret_cast<WNDPROC>(GetPropW(window,L"ModalOriginalProc"));
    auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
    switch(message) {
    case WM_NCCALCSIZE:return 0;
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};ScreenToClient(window,&point);RECT rect{};GetClientRect(window,&rect);
        return point.y>=0&&point.y<scale(Header)&&point.x<rect.right-scale(Header)?HTCAPTION:HTCLIENT;
    }
    case WM_NCLBUTTONDBLCLK:if(wParam==HTCAPTION)return 0;break;
    case WM_COMMAND:if(LOWORD(wParam)==12&&HIWORD(wParam)==BN_CLICKED){SendMessageW(window,WM_CLOSE,0,0);return 0;}break;
    case WM_DRAWITEM:if(wParam==12){DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));return TRUE;}break;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};auto dc=BeginPaint(window,&paint);RECT rect{};GetClientRect(window,&rect);
        Fill(dc,rect,ModalBody);Fill(dc,{0,0,rect.right,scale(Header)},ModalHeader);
        wchar_t title[128]{};GetWindowTextW(window,title,128);
        Text(dc,title,{scale(Space),0,rect.right-scale(Header+16),scale(Header)},labelFont,Ink,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
        Line(dc,0,scale(Header)-1,rect.right,scale(Header)-1);
        EndPaint(window,&paint);return 0;
    }
    case WM_NCDESTROY: {
        auto result=CallWindowProcW(original,window,message,wParam,lParam);RemovePropW(window,L"ModalOriginalProc");return result;
    }
    }
    return CallWindowProcW(original,window,message,wParam,lParam);
}
void InitModalChrome(HWND window,const wchar_t* title,int contentWidth,int contentHeight,bool centerOnMonitor) {
    SetWindowTextW(window,title);
    auto original=reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window,GWLP_WNDPROC));
    SetPropW(window,L"ModalOriginalProc",reinterpret_cast<HANDLE>(original));
    SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(ModalChromeProc));
    auto style=GetWindowLongPtrW(window,GWL_STYLE);
    SetWindowLongPtrW(window,GWL_STYLE,(style&~(WS_CAPTION|WS_DLGFRAME|WS_BORDER))|WS_CLIPCHILDREN);
    SetWindowLongPtrW(window,GWL_EXSTYLE,GetWindowLongPtrW(window,GWL_EXSTYLE)&~WS_EX_DLGMODALFRAME);
    BOOL dark=TRUE;DwmSetWindowAttribute(window,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
    DWM_WINDOW_CORNER_PREFERENCE corners=DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(window,DWMWA_WINDOW_CORNER_PREFERENCE,&corners,sizeof(corners));
    auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
    auto owner=GetParent(window);
    RECT target{};GetWindowRect(owner,&target);
    int width=scale(contentWidth),height=scale(contentHeight+Header);
    if(centerOnMonitor) {
        MONITORINFO monitor{sizeof(monitor)};
        if(GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&monitor)) {
            target=monitor.rcWork;
            width=std::min<LONG>(width,target.right-target.left);
        }
    }
    SetWindowPos(window,nullptr,target.left+(target.right-target.left-width)/2,target.top+(target.bottom-target.top-height)/2,width,height,SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
    auto close=CreateWindowW(L"BUTTON",L"Close",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,width-scale(Header),0,scale(Header),scale(Header),window,reinterpret_cast<HMENU>(12),GetModuleHandleW(nullptr),nullptr);
    SetWindowLongPtrW(close,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(ButtonProc));
}
INT_PTR CALLBACK ProviderErrorProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    if(message==WM_INITDIALOG) {
        InitModalChrome(window,L"Provider error - response details",720,460);
        auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
        auto text=reinterpret_cast<const std::wstring*>(lParam);
        auto edit=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|ES_NOHIDESEL,
            scale(20),scale(Header+20),scale(680),scale(400),window,reinterpret_cast<HMENU>(201),GetModuleHandleW(nullptr),nullptr);
        SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(codeFont),TRUE);SendMessageW(edit,EM_SETLIMITTEXT,131072,0);
        SetWindowTextW(edit,text->c_str());SetWindowSubclass(edit,SettingsEditProc,1,0);SetFocus(edit);return FALSE;
    }
    if(message==WM_CLOSE||(message==WM_COMMAND&&(LOWORD(wParam)==IDCANCEL||LOWORD(wParam)==IDOK))){EndDialog(window,IDCANCEL);return TRUE;}
    if(message==WM_CTLCOLORDLG)return reinterpret_cast<INT_PTR>(surfaceBrush);
    if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT){auto dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,Background);SetDCBrushColor(dc,Background);return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));}
    return FALSE;
}
void ShowProviderError(HWND owner,const std::wstring& error) {
    if(error.empty())return;
    struct DialogTemplate {DLGTEMPLATE dialog;WORD menu,windowClass,title;} dialog{};
    dialog.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME;dialog.dialog.cx=480;dialog.dialog.cy=300;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&dialog.dialog,owner,ProviderErrorProc,reinterpret_cast<LPARAM>(&error));
}
struct ModalMessage {const wchar_t* text;const wchar_t* title;UINT type;};
INT_PTR CALLBACK ModalMessageProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    auto data=reinterpret_cast<ModalMessage*>(GetWindowLongPtrW(window,DWLP_USER));
    if(message==WM_INITDIALOG) {
        data=reinterpret_cast<ModalMessage*>(lParam);SetWindowLongPtrW(window,DWLP_USER,lParam);
        auto scale=[&](int n){return MulDiv(n,GetDpiForWindow(window),96);};
        HDC dc=GetDC(window);SelectObject(dc,bodyFont);RECT measured{0,0,scale(440),0};
        DrawTextW(dc,data->text,-1,&measured,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);ReleaseDC(window,dc);
        int textHeight=MulDiv(measured.bottom,96,GetDpiForWindow(window));
        int contentHeight=std::max(140,textHeight+100);InitModalChrome(window,data->title,488,contentHeight);
        auto label=CreateWindowW(L"STATIC",data->text,WS_CHILD|WS_VISIBLE,scale(24),scale(Header+24),scale(440),scale(textHeight+4),window,reinterpret_cast<HMENU>(301),GetModuleHandleW(nullptr),nullptr);
        SendMessageW(label,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);
        auto button=[&](const wchar_t* title,int id,int x,DWORD style) {
            auto child=CreateWindowW(L"BUTTON",title,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,scale(x),scale(Header+contentHeight-58),scale(100),scale(34),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);return child;
        };
        HWND focus;
        if((data->type&MB_TYPEMASK)==MB_YESNOCANCEL){
            button(L"Save",IDYES,144,0);button(L"Discard",IDNO,254,0);focus=button(L"Cancel",IDCANCEL,364,BS_DEFPUSHBUTTON);
        }else if((data->type&MB_TYPEMASK)==MB_YESNO){focus=button(L"Yes",IDYES,254,BS_DEFPUSHBUTTON);button(L"No",IDNO,364,0);}
        else focus=button(L"OK",IDOK,364,BS_DEFPUSHBUTTON);
        SetFocus(focus);return FALSE;
    }
    if(message==WM_COMMAND) {
        int id=LOWORD(wParam);
        if(id==IDOK||id==IDYES||id==IDNO){EndDialog(window,id);return TRUE;}
        if(id==IDCANCEL){EndDialog(window,(data->type&MB_TYPEMASK)==MB_YESNOCANCEL?IDCANCEL:(data->type&MB_TYPEMASK)==MB_YESNO?IDNO:IDOK);return TRUE;}
    }
    if(message==WM_CLOSE){EndDialog(window,(data->type&MB_TYPEMASK)==MB_YESNOCANCEL?IDCANCEL:(data->type&MB_TYPEMASK)==MB_YESNO?IDNO:IDOK);return TRUE;}
    if(message==WM_CTLCOLORDLG||message==WM_CTLCOLORSTATIC) {
        auto dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,Surface);return reinterpret_cast<INT_PTR>(surfaceBrush);
    }
    return FALSE;
}
int ShowModalMessage(HWND owner,const wchar_t* text,const wchar_t* title,UINT type) {
    struct DialogTemplate {DLGTEMPLATE dialog;WORD menu,windowClass,title;} dialog{};
    dialog.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;dialog.dialog.cx=326;dialog.dialog.cy=100;
    ModalMessage data{text,title,type};
    return static_cast<int>(DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&dialog.dialog,owner,ModalMessageProc,reinterpret_cast<LPARAM>(&data)));
}
}
RECT ConversationThumb(HWND window) {
    RECT rect{};GetClientRect(window,&rect);
    int height=std::max(0L,rect.bottom),extent=std::max(1,conversationExtent);
    int thumb=std::min(height,std::max(Px(28),static_cast<int>(static_cast<long long>(height)*conversationPage/extent)));
    int maximum=std::max(0,conversationExtent-conversationPage);
    int top=maximum?static_cast<int>(static_cast<long long>(std::clamp(scroll,0,maximum))*(height-thumb)/maximum):0;
    return {Px(4),top,std::max(Px(4),static_cast<int>(rect.right)-Px(4)),top+thumb};
}
void SetConversationScroll(int position) {
    scroll=std::clamp(position,0,std::max(0,conversationExtent-conversationPage));
    // Paint the thumb immediately; conversation layout must not delay pointer feedback.
    InvalidateRect(conversationScroll,nullptr,FALSE);
    UpdateWindow(conversationScroll);
    InvalidateRect(app,&layout.conversation,FALSE);
}
void PageConversationScroll(HWND window) {
    POINT point{};GetCursorPos(&point);ScreenToClient(window,&point);auto thumb=ConversationThumb(window);
    if((scrollRepeatDirection<0&&point.y<thumb.top)||(scrollRepeatDirection>0&&point.y>=thumb.bottom))
        SetConversationScroll(scroll+scrollRepeatDirection*conversationPage);
}
LRESULT CALLBACK ConversationScrollProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    switch(message) {
    case WM_ERASEBKGND:return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};auto target=BeginPaint(window,&paint);RECT rect{};GetClientRect(window,&rect);
        if(rect.right>0&&rect.bottom>0) {
            auto dc=CreateCompatibleDC(target);auto bitmap=CreateCompatibleBitmap(target,rect.right,rect.bottom);auto old=SelectObject(dc,bitmap);
            Fill(dc,rect,Background);auto thumb=ConversationThumb(window);
            Round(dc,thumb,scrollDragging?Muted:scrollHovered?RGB(112,112,112):RGB(80,80,80),Px(6));
            BitBlt(target,0,0,rect.right,rect.bottom,dc,0,0,SRCCOPY);SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
        }
        EndPaint(window,&paint);return 0;
    }
    case WM_LBUTTONDOWN: {
        SetFocus(window);SetCapture(window);auto thumb=ConversationThumb(window);int y=GET_Y_LPARAM(lParam);
        if(y>=thumb.top&&y<thumb.bottom){scrollDragging=true;scrollDragOffset=y-thumb.top;}
        else {scrollRepeatDirection=y<thumb.top?-1:1;PageConversationScroll(window);SetTimer(window,1,350,nullptr);}
        InvalidateRect(window,nullptr,FALSE);return 0;
    }
    case WM_MOUSEMOVE: {
        if(!scrollHovered){scrollHovered=true;TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,window,0};TrackMouseEvent(&tracking);InvalidateRect(window,nullptr,FALSE);}
        if(scrollDragging) {
            RECT rect{};GetClientRect(window,&rect);auto thumb=ConversationThumb(window);
            int travel=rect.bottom-(thumb.bottom-thumb.top),maximum=std::max(0,conversationExtent-conversationPage);
            if(travel>0)SetConversationScroll(static_cast<int>(static_cast<long long>(std::clamp(GET_Y_LPARAM(lParam)-scrollDragOffset,0,travel))*maximum/travel));
        }
        return 0;
    }
    case WM_MOUSELEAVE:scrollHovered=false;InvalidateRect(window,nullptr,FALSE);return 0;
    case WM_LBUTTONUP:if(GetCapture()==window)ReleaseCapture();return 0;
    case WM_CAPTURECHANGED:scrollDragging=false;scrollRepeatDirection=0;KillTimer(window,1);InvalidateRect(window,nullptr,FALSE);return 0;
    case WM_TIMER:if(wParam==1){PageConversationScroll(window);SetTimer(window,1,60,nullptr);return 0;}break;
    case WM_MOUSEWHEEL:SetConversationScroll(scroll-GET_WHEEL_DELTA_WPARAM(wParam)/WHEEL_DELTA*Px(64));return 0;
    case WM_KEYDOWN:
        switch(wParam) {
        case VK_UP:SetConversationScroll(scroll-Px(32));return 0;case VK_DOWN:SetConversationScroll(scroll+Px(32));return 0;
        case VK_PRIOR:SetConversationScroll(scroll-conversationPage);return 0;case VK_NEXT:SetConversationScroll(scroll+conversationPage);return 0;
        case VK_HOME:SetConversationScroll(0);return 0;case VK_END:SetConversationScroll(conversationExtent);return 0;
        }break;
    }
    return DefWindowProcW(window,message,wParam,lParam);
}
LRESULT CALLBACK TranscriptProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    auto edit=GetDlgItem(window,1);
    if(message==WM_CREATE) {
        edit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|ES_NOHIDESEL,0,0,0,0,window,reinterpret_cast<HMENU>(1),GetModuleHandleW(nullptr),nullptr);
        SetWindowSubclass(edit,[](HWND control,UINT msg,WPARAM key,LPARAM data,UINT_PTR,DWORD_PTR)->LRESULT {
            if(msg==WM_KEYDOWN&&key=='A'&&(GetKeyState(VK_CONTROL)&0x8000)){SendMessageW(control,EM_SETSEL,0,-1);return 0;}
            return DefSubclassProc(control,msg,key,data);
        },1,0);
        SendMessageW(edit,EM_SETLIMITTEXT,0x7ffffffe,0);
        SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);
        std::wstring text;
        for(const auto& item:messages) {
            text+=(item.stepSummary.empty()?item.role:item.stepSummary)+L"\r\n";
            for(wchar_t c:item.text){if(c==L'\n'&&(text.empty()||text.back()!=L'\r'))text+=L'\r';text+=c;}
            if(!item.activity.empty())text+=L"\r\n"+item.activity;
            text+=L"\r\n\r\n";
        }
        SetWindowTextW(edit,text.c_str());return 0;
    }
    if(message==WM_SIZE){MoveWindow(edit,0,0,LOWORD(lParam),HIWORD(lParam),TRUE);return 0;}
    if(message==WM_SETFOCUS){SetFocus(edit);return 0;}
    if(message==WM_COMMAND&&LOWORD(wParam)==2){SendMessageW(edit,EM_SETSEL,0,-1);return 0;}
    return DefWindowProcW(window,message,wParam,lParam);
}
void OpenTranscript() {
    WNDCLASSW cls{};cls.lpfnWndProc=TranscriptProc;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"ChatSelectableTranscript";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);RegisterClassW(&cls);
    auto window=CreateWindowExW(0,cls.lpszClassName,L"Chat history ? select text and press Ctrl+C",WS_OVERLAPPEDWINDOW|WS_VISIBLE,CW_USEDEFAULT,CW_USEDEFAULT,Px(800),Px(600),app,nullptr,cls.hInstance,nullptr);
    auto menu=CreateMenu();AppendMenuW(menu,MF_STRING,2,L"Select all");SetMenu(window,menu);SetFocus(window);
}
namespace {
DWORD CALLBACK ReadPreviewRtf(DWORD_PTR cookie,LPBYTE buffer,LONG capacity,LONG* read) {
    auto& source=*reinterpret_cast<std::string_view*>(cookie);
    const auto size=std::min(source.size(),static_cast<size_t>(capacity));
    memcpy(buffer,source.data(),size);
    source.remove_prefix(size);*read=static_cast<LONG>(size);
    return 0;
}
void RefreshPreviewHeader() {
    ShowWindow(previewSave,previewDocument?SW_SHOWNA:SW_HIDE);
    EnableWindow(previewSave,PreviewHasEdits());
    bool markdown=previewDocument&&previewDocument->markdown;
    ShowWindow(previewSource,markdown?SW_SHOWNA:SW_HIDE);
    if(markdown)SetWindowTextW(previewSource,previewDocument->source?L"Show formatted Markdown":L"Edit Markdown source");
    InvalidateRect(previewWindow,nullptr,FALSE);
}
void LoadPreviewEditor(const std::wstring& text,const std::wstring& language,bool formatted,bool readOnly) {
    auto rtf=chat::WorkspacePreviewRtf(text,language,formatted);
    std::string_view source(rtf);
    EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&source),0,ReadPreviewRtf};
    loadingPreviewText=true;
    SendMessageW(previewEdit,EM_SETREADONLY,FALSE,0);
    SendMessageW(previewEdit,EM_SETTARGETDEVICE,0,language.empty()?0:1);
    SendMessageW(previewEdit,EM_STREAMIN,SF_RTF,reinterpret_cast<LPARAM>(&stream));
    SendMessageW(previewEdit,EM_SETREADONLY,readOnly,0);
    SendMessageW(previewEdit,EM_SETMODIFY,FALSE,0);
    SendMessageW(previewEdit,EM_SETSEL,0,0);
    SendMessageW(previewEdit,WM_VSCROLL,SB_TOP,0);
    loadingPreviewText=false;
}
void ShowPreviewDocument() {
    const auto& document=*previewDocument;
    bool formatted=document.markdown&&!document.source;
    LoadPreviewEditor(document.file.text,document.language,formatted,formatted);
    RefreshPreviewHeader();
}
bool SavePreviewDocument() {
    if(!PreviewHasEdits())return true;
    auto& document=*previewDocument;
    auto length=GetWindowTextLengthW(previewEdit);
    std::wstring text(static_cast<size_t>(length)+1,L'\0');
    text.resize(GetWindowTextW(previewEdit,text.data(),length+1));
    try {chat::SavePreviewText(document.path,document.file,NormalizeLineBreaks(text,false));}
    catch(const std::exception& error) {
        ShowModalMessage(app,chat::Wide(error.what()).c_str(),L"Save file",MB_OK|MB_ICONERROR);return false;
    }
    if(!document.language.empty()) {
        CHARRANGE selection{};POINT offset{};
        SendMessageW(previewEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        SendMessageW(previewEdit,EM_GETSCROLLPOS,0,reinterpret_cast<LPARAM>(&offset));
        ShowPreviewDocument();
        SendMessageW(previewEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&selection));
        SendMessageW(previewEdit,EM_SETSCROLLPOS,0,reinterpret_cast<LPARAM>(&offset));
    }else {
        SendMessageW(previewEdit,EM_SETMODIFY,FALSE,0);
        RefreshPreviewHeader();
    }
    return true;
}
void DrawPreviewButton(const DRAWITEMSTRUCT& item) {
    auto dc=item.hDC;auto rect=item.rcItem;
    POINT cursor{};GetCursorPos(&cursor);ScreenToClient(item.hwndItem,&cursor);
    bool disabled=(item.itemState&ODS_DISABLED)!=0;
    Fill(dc,rect,!disabled&&PtInRect(&rect,cursor)?Surface:Background);
    COLORREF color=disabled?Border:Ink;
    // floppy, eye, pencil
    const wchar_t* glyph=item.hwndItem==previewSave?L"\uf7d8":
        previewDocument&&previewDocument->source?L"\uf341":L"\uf4cb";
    Text(dc,glyph,rect,navIconFont,color,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    if(item.itemState&ODS_FOCUS){InflateRect(&rect,-Px(3),-Px(3));DrawFocusRect(dc,&rect);}
}
}
LRESULT CALLBACK PreviewProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    switch(message) {
    case WM_CREATE: {
        auto instance=reinterpret_cast<CREATESTRUCTW*>(lParam)->hInstance;
        previewEdit=CreateWindowW(MSFTEDIT_CLASS,L"",WS_CHILD|WS_CLIPSIBLINGS|WS_TABSTOP|WS_VSCROLL|WS_HSCROLL|
            ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY,0,0,0,0,window,reinterpret_cast<HMENU>(18),instance,nullptr);
        if(!previewEdit)return -1;
        SetWindowSubclass(previewEdit,PreviewEditProc,1,0);
        previewVerticalScroll=CreateWindowW(DarkScrollbarClass,L"Preview vertical scrollbar",WS_CHILD|WS_CLIPSIBLINGS,
            0,0,0,0,window,reinterpret_cast<HMENU>(21),instance,nullptr);
        previewHorizontalScroll=CreateWindowW(DarkScrollbarClass,L"Preview horizontal scrollbar",WS_CHILD|WS_CLIPSIBLINGS,
            0,0,0,0,window,reinterpret_cast<HMENU>(22),instance,nullptr);
        previewSave=CreateWindowW(L"BUTTON",L"Save file",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
            0,0,0,0,window,reinterpret_cast<HMENU>(23),instance,nullptr);
        previewSource=CreateWindowW(L"BUTTON",L"Edit Markdown source",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
            0,0,0,0,window,reinterpret_cast<HMENU>(24),instance,nullptr);
        for(auto button:{previewSave,previewSource}) {
            TOOLINFOW tool{};tool.cbSize=sizeof(tool);tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
            tool.hwnd=app;tool.uId=reinterpret_cast<UINT_PTR>(button);tool.lpszText=LPSTR_TEXTCALLBACKW;
            SendMessageW(navTooltips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
        }
        SendMessageW(previewEdit,EM_SETBKGNDCOLOR,0,Background);
        SendMessageW(previewEdit,EM_EXLIMITTEXT,0,1024*1024);
        SendMessageW(previewEdit,EM_SETEVENTMASK,0,ENM_CHANGE);
        return 0;
    }
    case WM_SIZE: {
        const int inset=Px(16),top=Px(48)+inset;
        SetWindowPos(previewEdit,nullptr,inset,top,std::max(1,static_cast<int>(LOWORD(lParam))-2*inset),
            std::max(1,static_cast<int>(HIWORD(lParam))-top-inset),SWP_NOZORDER|SWP_NOACTIVATE);
        SetWindowPos(previewSave,nullptr,LOWORD(lParam)-Px(44),Px(6),Px(36),Px(36),SWP_NOZORDER|SWP_NOACTIVATE);
        SetWindowPos(previewSource,nullptr,LOWORD(lParam)-Px(84),Px(6),Px(36),Px(36),SWP_NOZORDER|SWP_NOACTIVATE);
        UpdatePreviewScrollbars();
        InvalidateRect(window,nullptr,FALSE);
        return 0;
    }
    case WM_SETFOCUS:if(IsWindowVisible(previewEdit))SetFocus(previewEdit);break;
    case WM_DRAWITEM:DrawPreviewButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));return TRUE;
    case WM_COMMAND:
        if(LOWORD(wParam)==18&&HIWORD(wParam)==EN_CHANGE&&!loadingPreviewText)RefreshPreviewHeader();
        if(LOWORD(wParam)==23&&HIWORD(wParam)==BN_CLICKED){SavePreviewDocument();SetFocus(previewEdit);}
        if(LOWORD(wParam)==24&&HIWORD(wParam)==BN_CLICKED&&previewDocument&&ConfirmPreviewChanges()) {
            previewDocument->source=!previewDocument->source;ShowPreviewDocument();SetFocus(previewEdit);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};auto dc=BeginPaint(window,&paint);
        RECT rect{};GetClientRect(window,&rect);Fill(dc,rect,Background);
        const int header=Px(48),inset=Px(16);
        int rightInset=Px(previewDocument?(previewDocument->markdown?88:48):16);
        auto title=previewTitle+(PreviewHasEdits()?L" *":L"");
        Text(dc,title,{inset,0,rect.right-rightInset,header},labelFont,Ink,
            DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        Line(dc,0,header-1,rect.right,header-1);
        if(previewImage&&previewImage->bitmap) {
            auto size=chat::FitChatImage(previewImage->width,previewImage->height,rect.right-2*inset,rect.bottom-header-2*inset);
            auto memory=CreateCompatibleDC(dc);
            auto previous=SelectObject(memory,previewImage->bitmap);
            SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
            StretchBlt(dc,(rect.right-size.cx)/2,header+(rect.bottom-header-size.cy)/2,size.cx,size.cy,
                memory,0,0,previewImage->width,previewImage->height,SRCCOPY);
            SelectObject(memory,previous);DeleteDC(memory);
        }
        EndPaint(window,&paint);return 0;
    }
    case WM_ERASEBKGND:return 1;
    case WM_DESTROY:
        for(auto button:{previewSave,previewSource}) {
            TOOLINFOW tool{};tool.cbSize=sizeof(tool);tool.uFlags=TTF_IDISHWND;
            tool.hwnd=app;tool.uId=reinterpret_cast<UINT_PTR>(button);
            SendMessageW(navTooltips,TTM_DELTOOLW,0,reinterpret_cast<LPARAM>(&tool));
        }
        previewEdit=nullptr;previewWindow=nullptr;previewVerticalScroll=nullptr;previewHorizontalScroll=nullptr;
        previewSave=nullptr;previewSource=nullptr;previewImage.reset();previewDocument.reset();return 0;
    }
    return DefWindowProcW(window,message,wParam,lParam);
}
void OpenWorkspacePreview(const std::filesystem::path& path) {
    std::error_code error;
    if(!std::filesystem::is_regular_file(path,error))return;
    if(previewDocument&&previewDocument->path==path)return;
    if(!ConfirmPreviewChanges()) {
        for(const auto& entry:workspaceNodes)if(entry.second.path==previewDocument->path){
            TreeView_SelectItem(workspaceTree,entry.first);break;
        }
        return;
    }
    static auto richEdit=LoadLibraryW(L"Msftedit.dll");
    if(!richEdit){ShowModalMessage(app,L"Could not start the file preview.",L"Workspace",MB_OK|MB_ICONERROR);return;}
    if(!previewWindow) {
        auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW cls{};cls.lpfnWndProc=PreviewProc;cls.lpszClassName=L"ChatWorkspacePreview";cls.hInstance=instance;
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
        previewWindow=CreateWindowW(cls.lpszClassName,L"Workspace preview",WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,
            0,0,0,0,app,reinterpret_cast<HMENU>(17),instance,nullptr);
        if(!previewWindow){ShowModalMessage(app,L"Could not open the file preview.",L"Workspace",MB_OK|MB_ICONERROR);return;}
    }
    auto extension=path.extension().wstring();
    std::transform(extension.begin(),extension.end(),extension.begin(),[](wchar_t c){return static_cast<wchar_t>(towlower(c));});
    auto language=chat::PreviewLanguage(extension);
    previewImage.reset();
    previewDocument.reset();
    std::wstring text;
    bool markdown=extension==L".md"||extension==L".markdown"||extension==L".mdown";
    if(chat::ImageLink(extension.empty()?L"":L"image"+extension)) {
        previewImage=chat::LoadChatImage(path.wstring());
        text=previewImage->error;
    }else try {
        auto file=chat::ReadPreviewText(path);
        file.text=NormalizeLineBreaks(file.text,false);
        previewDocument=PreviewDocument{path,std::move(file),std::move(language),markdown};
    }catch(const std::exception& err) {
        text=chat::Wide(err.what());
    }
    const bool image=previewImage&&previewImage->bitmap;
    if(previewDocument)ShowPreviewDocument();
    else if(!image)LoadPreviewEditor(text,{},false,true);
    ShowWindow(previewEdit,image?SW_HIDE:SW_SHOW);
    previewTitle=path.filename().wstring();
    SetWindowTextW(previewWindow,previewTitle.c_str());
    previewActive=true;
    terminalActive=false;
    Layout();
    RefreshPreviewHeader();
    UpdatePreviewScrollbars();
    InvalidateRect(previewWindow,nullptr,FALSE);
    SetFocus(image?previewWindow:previewEdit);
}
void OpenWorkspacePreview(HTREEITEM item) {
    const auto node=workspaceNodes.find(item);
    if(node!=workspaceNodes.end())OpenWorkspacePreview(node->second.path);
}
namespace {
void UpdateDarkScrollbars(HWND target,HWND verticalWindow,HWND horizontalWindow) {
    if(!target)return;
    auto visible=[&](LONG object,SCROLLBARINFO& bar) {
        return IsWindowVisible(target)&&GetScrollBarInfo(target,object,&bar)&&
            !(bar.rgstate[0]&STATE_SYSTEM_INVISIBLE)&&
            bar.rcScrollBar.right>bar.rcScrollBar.left&&bar.rcScrollBar.bottom>bar.rcScrollBar.top;
    };
    auto place=[](HWND window,bool show,RECT rect) {
        if(!window)return;
        if(!show){if(IsWindowVisible(window))ShowWindow(window,SW_HIDE);return;}
        auto parent=GetParent(window);
        MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&rect),2);
        RECT previous{};GetWindowRect(window,&previous);
        MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&previous),2);
        if(!IsWindowVisible(window)||!EqualRect(&previous,&rect))
            SetWindowPos(window,HWND_TOP,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,
                SWP_NOACTIVATE|SWP_NOCOPYBITS|SWP_SHOWWINDOW);
        InvalidateRect(window,nullptr,FALSE);
    };
    SCROLLBARINFO vertical{sizeof(vertical)},horizontal{sizeof(horizontal)};
    bool showVertical=visible(OBJID_VSCROLL,vertical),showHorizontal=visible(OBJID_HSCROLL,horizontal);
    if(showVertical&&showHorizontal)horizontal.rcScrollBar.right=vertical.rcScrollBar.right;
    place(verticalWindow,showVertical,vertical.rcScrollBar);
    place(horizontalWindow,showHorizontal,horizontal.rcScrollBar);
}
void UpdateWorkspaceScrollbar() {UpdateDarkScrollbars(workspaceTree,workspaceScroll,workspaceHorizontalScroll);}
void UpdatePreviewScrollbars() {UpdateDarkScrollbars(previewEdit,previewVerticalScroll,previewHorizontalScroll);}
int DarkScrollbarTrackLength(HWND window,HWND target,bool vertical) {
    RECT rect{};GetClientRect(window,&rect);
    if(vertical)return rect.bottom;
    SCROLLBARINFO nativeBar{sizeof(nativeBar)};
    if(GetScrollBarInfo(target,OBJID_HSCROLL,&nativeBar))return nativeBar.rcScrollBar.right-nativeBar.rcScrollBar.left;
    return rect.right;
}
RECT DarkScrollbarThumb(HWND window,HWND target,bool vertical,const SCROLLINFO& info) {
    RECT rect{};GetClientRect(window,&rect);
    int track=DarkScrollbarTrackLength(window,target,vertical);
    int range=std::max(1,info.nMax-info.nMin+1);
    int length=std::clamp(MulDiv(track,static_cast<int>(info.nPage),range),std::min(track,Px(24)),track);
    int top=MulDiv(track-length,info.nPos-info.nMin,std::max(1,range-static_cast<int>(info.nPage)));
    int inset=std::min(Px(4),static_cast<int>(vertical?rect.right:rect.bottom)/3);
    return vertical?RECT{inset,top,rect.right-inset,top+length}:RECT{top,inset,top+length,rect.bottom-inset};
}
LRESULT CALLBACK DarkScrollbarProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    static int dragOffset=-1;
    const bool preview=GetParent(window)!=app;
    auto target=preview?previewEdit:workspaceTree;
    const bool vertical=window==(preview?previewVerticalScroll:workspaceScroll);
    const int bar=vertical?SB_VERT:SB_HORZ;
    const UINT scrollMessage=vertical?WM_VSCROLL:WM_HSCROLL;
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS};
    switch(message) {
    case WM_ERASEBKGND:return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};auto output=BeginPaint(window,&paint);
        RECT rect{};GetClientRect(window,&rect);
        if(rect.right>0&&rect.bottom>0) {
            auto dc=CreateCompatibleDC(output);auto bitmap=CreateCompatibleBitmap(output,rect.right,rect.bottom);
            auto previous=SelectObject(dc,bitmap);
            Fill(dc,rect,Background);
            if(GetScrollInfo(target,bar,&info)&&info.nMax-info.nMin>=static_cast<int>(info.nPage))
                Round(dc,DarkScrollbarThumb(window,target,vertical,info),GetCapture()==window?Muted:RGB(80,80,80),Px(6));
            BitBlt(output,0,0,rect.right,rect.bottom,dc,0,0,SRCCOPY);
            SelectObject(dc,previous);DeleteObject(bitmap);DeleteDC(dc);
        }
        EndPaint(window,&paint);return 0;
    }
    case WM_LBUTTONDOWN:
        if(GetScrollInfo(target,bar,&info)) {
            auto thumb=DarkScrollbarThumb(window,target,vertical,info);
            int point=vertical?GET_Y_LPARAM(lParam):GET_X_LPARAM(lParam);
            int start=vertical?thumb.top:thumb.left,end=vertical?thumb.bottom:thumb.right;
            if(point>=start&&point<end) {
                dragOffset=point-start;SetCapture(window);InvalidateRect(window,nullptr,FALSE);
            }else if(point<DarkScrollbarTrackLength(window,target,vertical))
                SendMessageW(target,scrollMessage,point<start?SB_PAGEUP:SB_PAGEDOWN,0);
        }
        return 0;
    case WM_MOUSEMOVE:
        if(GetCapture()==window&&dragOffset>=0&&GetScrollInfo(target,bar,&info)) {
            auto thumb=DarkScrollbarThumb(window,target,vertical,info);
            int travel=DarkScrollbarTrackLength(window,target,vertical)-(vertical?thumb.bottom-thumb.top:thumb.right-thumb.left);
            if(travel>0) {
                int range=std::max(0,info.nMax-info.nMin+1-static_cast<int>(info.nPage));
                int point=vertical?GET_Y_LPARAM(lParam):GET_X_LPARAM(lParam);
                int position=info.nMin+MulDiv(std::clamp(point-dragOffset,0,travel),range,travel);
                if(preview) {
                    POINT pixels{};SendMessageW(target,EM_GETSCROLLPOS,0,reinterpret_cast<LPARAM>(&pixels));
                    if(vertical)pixels.y=position;else pixels.x=position;
                    SendMessageW(target,EM_SETSCROLLPOS,0,reinterpret_cast<LPARAM>(&pixels));
                }else if(vertical) {
                    auto item=TreeView_GetFirstVisible(workspaceTree);
                    for(int delta=position-info.nPos;item&&delta>0;--delta)item=TreeView_GetNextVisible(workspaceTree,item);
                    for(int delta=position-info.nPos;item&&delta<0;++delta)item=TreeView_GetPrevVisible(workspaceTree,item);
                    if(item)TreeView_SelectSetFirstVisible(workspaceTree,item);
                }else SendMessageW(target,WM_HSCROLL,MAKEWPARAM(SB_THUMBPOSITION,position),0);
                InvalidateRect(window,nullptr,FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:if(GetCapture()==window)ReleaseCapture();return 0;
    case WM_CAPTURECHANGED:dragOffset=-1;InvalidateRect(window,nullptr,FALSE);return 0;
    case WM_MOUSEWHEEL:return SendMessageW(target,WM_MOUSEWHEEL,wParam,lParam);
    }
    return DefWindowProcW(window,message,wParam,lParam);
}
LRESULT CALLBACK PreviewEditProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR) {
    if(message==WM_KEYDOWN&&wParam=='S'&&(GetKeyState(VK_CONTROL)&0x8000)){SavePreviewDocument();return 0;}
    auto result=DefSubclassProc(window,message,wParam,lParam);
    if(message==WM_PAINT||message==WM_VSCROLL||message==WM_HSCROLL||message==WM_MOUSEWHEEL||message==EM_SETSCROLLPOS)
        UpdatePreviewScrollbars();
    return result;
}
LRESULT CALLBACK FileDragProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    if(message==WM_NCHITTEST)return HTTRANSPARENT;
    if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_PAINT) {
        PAINTSTRUCT paint{};auto dc=BeginPaint(window,&paint);
        RECT rect{};GetClientRect(window,&rect);
        Fill(dc,rect,Border);
        InflateRect(&rect,-1,-1);Fill(dc,rect,Surface);
        if(workspaceIcons)ImageList_Draw(workspaceIcons,WorkspaceFileIcon,dc,Px(7),Px(4),ILD_TRANSPARENT);
        wchar_t name[512]{};GetWindowTextW(window,name,static_cast<int>(std::size(name)));
        Text(dc,name,{Px(29),rect.top,rect.right-Px(7),rect.bottom},smallFont,Ink,
            DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        EndPaint(window,&paint);return 0;
    }
    return DefWindowProcW(window,message,wParam,lParam);
}
void MoveFileDragPreview(HWND& popup,const std::filesystem::path& path,POINT pointer) {
    if(!popup) {
        const auto name=path.filename().wstring();
        auto dc=GetDC(app);auto oldFont=SelectObject(dc,smallFont);SIZE size{};
        GetTextExtentPoint32W(dc,name.c_str(),static_cast<int>(name.size()),&size);
        SelectObject(dc,oldFont);ReleaseDC(app,dc);
        auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW cls{};cls.lpfnWndProc=FileDragProc;cls.lpszClassName=L"ChatFileDragPreview";cls.hInstance=instance;
        RegisterClassW(&cls);
        int width=std::clamp(static_cast<int>(size.cx)+Px(38),Px(72),Px(240));
        popup=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
            cls.lpszClassName,name.c_str(),WS_POPUP,0,0,width,Px(27),app,nullptr,instance,nullptr);
        if(!popup)return;
        SetLayeredWindowAttributes(popup,0,240,LWA_ALPHA);
    }
    RECT rect{};GetWindowRect(popup,&rect);
    int width=rect.right-rect.left,height=rect.bottom-rect.top;
    int x=pointer.x+Px(12),y=pointer.y+Px(16);
    MONITORINFO monitor{sizeof(monitor)};
    if(GetMonitorInfoW(MonitorFromPoint(pointer,MONITOR_DEFAULTTONEAREST),&monitor)) {
        if(x+width>monitor.rcWork.right)x=pointer.x-Px(12)-width;
        if(y+height>monitor.rcWork.bottom)y=pointer.y-Px(12)-height;
    }
    SetWindowPos(popup,HWND_TOPMOST,x,y,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_SHOWWINDOW);
}
std::filesystem::path WorkspaceFolderAt(POINT screenPoint) {
    if(!IsWindowVisible(workspaceTree)||workspaceTreeRoot.empty())return {};
    auto client=screenPoint;ScreenToClient(app,&client);
    const RECT pane{sideWidth,Px(Header),workspaceRight,layout.client.bottom};
    if(!PtInRect(&pane,client))return {};
    TVHITTESTINFO hit{};hit.pt=screenPoint;ScreenToClient(workspaceTree,&hit.pt);
    auto item=TreeView_HitTest(workspaceTree,&hit);
    auto entry=workspaceNodes.find(item);
    if(entry==workspaceNodes.end())return workspaceTreeRoot;
    auto path=entry->second.path;
    if(path==workspaceTreeRoot)return path;
    auto attributes=GetFileAttributesW(path.c_str());
    if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY)&&!(attributes&FILE_ATTRIBUTE_REPARSE_POINT))
        return path;
    return path.parent_path();
}
std::vector<std::filesystem::path> DroppedPaths(HDROP drop) {
    std::vector<std::filesystem::path> paths;
    const auto count=DragQueryFileW(drop,0xffffffff,nullptr,0);
    for(UINT i=0;i<count;++i) {
        auto length=DragQueryFileW(drop,i,nullptr,0);
        std::wstring path(static_cast<size_t>(length)+1,L'\0');
        if(DragQueryFileW(drop,i,path.data(),length+1)){path.resize(length);paths.emplace_back(std::move(path));}
    }
    return paths;
}
void DropIntoWorkspace(const std::filesystem::path& folder,const std::vector<std::filesystem::path>& paths,bool move) {
    std::wstring errors;
    bool changed=false;
    for(const auto& source:paths) {
        auto destination=folder/source.filename();
        if(_wcsicmp(source.c_str(),destination.c_str())==0)continue;
        std::error_code error;
        bool success=false;
        if(std::filesystem::is_regular_file(source,error)) {
            success=move?MoveFileExW(source.c_str(),destination.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE:
                std::filesystem::copy_file(source,destination,std::filesystem::copy_options::none,error);
        }
        if(success) {
            changed=true;
            if(move&&previewDocument&&previewDocument->path==source)previewDocument->path=destination;
        }else {
            std::error_code existsError;
            const bool exists=std::filesystem::exists(destination,existsError);
            errors+=source.filename().wstring()+(exists?L" already exists in this folder.\n":L" could not be added.\n");
        }
    }
    if(changed) {
        if(workspaceView.expanded.insert(folder).second)SetTimer(app,WindowPlacementTimer,350,nullptr);
        RefreshWorkspaceTree(true);
        auto item=std::find_if(workspaceNodes.begin(),workspaceNodes.end(),[&](const auto& node){return node.second.path==folder;});
        if(item!=workspaceNodes.end())TreeView_Expand(workspaceTree,item->first,TVE_EXPAND);
    }
    if(!errors.empty())ShowModalMessage(app,errors.c_str(),L"Workspace files",MB_OK|MB_ICONINFORMATION);
}
enum class FileDropTarget {None,Chat,Terminal,Workspace};
FileDropTarget WorkspaceDropTarget(POINT screenPoint) {
    auto hit=WindowFromPoint(screenPoint);
    if(terminalActive&&terminalWindow&&hit==terminalWindow)return FileDropTarget::Terminal;
    if(!(hit==app||IsChild(app,hit)))return FileDropTarget::None;
    if(!WorkspaceFolderAt(screenPoint).empty())return FileDropTarget::Workspace;
    if(previewActive||terminalActive||workspaceOnly||watchOnly||chatsOnly)return FileDropTarget::None;
    ScreenToClient(app,&screenPoint);
    RECT chatArea{leftPanelRight,Px(Header),layout.client.right,layout.client.bottom};
    return PtInRect(&chatArea,screenPoint)?FileDropTarget::Chat:FileDropTarget::None;
}
LRESULT CALLBACK WorkspaceTreeProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR) {
    static std::filesystem::path draggedFile;
    static POINT dragStart{};
    static HWND dragPreview=nullptr;
    static bool dragging=false,dragCancelled=false;
    auto hideDragPreview=[&] {if(dragPreview){DestroyWindow(dragPreview);dragPreview=nullptr;}};
    if(message==WM_DROPFILES) {
        auto drop=reinterpret_cast<HDROP>(wParam);
        POINT point{};DragQueryPoint(drop,&point);ClientToScreen(window,&point);
        auto paths=DroppedPaths(drop);DragFinish(drop);
        auto folder=WorkspaceFolderAt(point);
        if(!folder.empty())DropIntoWorkspace(folder,paths,false);
        return 0;
    }
    if(message==WM_LBUTTONDOWN) {
        hideDragPreview();draggedFile.clear();dragging=false;dragCancelled=false;
        TVHITTESTINFO hit{};hit.pt={GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        auto item=TreeView_HitTest(window,&hit);
        auto entry=workspaceNodes.find(item);
        std::error_code error;
        if(WorkspaceFileHit(item,hit)&&entry!=workspaceNodes.end()&&
            std::filesystem::is_regular_file(entry->second.path,error)) {
            draggedFile=entry->second.path;dragStart=hit.pt;
        }
        auto result=DefSubclassProc(window,message,wParam,lParam);
        if(!draggedFile.empty()) {
            if((hit.flags&TVHT_ONITEMINDENT)&&TreeView_GetSelection(window)!=item)TreeView_SelectItem(window,item);
            SetCapture(window);
        }
        return result;
    }
    if(message==WM_MOUSEMOVE&&!draggedFile.empty()&&(wParam&MK_LBUTTON)) {
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        dragging=dragging||std::abs(point.x-dragStart.x)>=GetSystemMetricsForDpi(SM_CXDRAG,dpi)||
            std::abs(point.y-dragStart.y)>=GetSystemMetricsForDpi(SM_CYDRAG,dpi);
        if(dragging) {
            ClientToScreen(window,&point);
            auto target=WorkspaceDropTarget(point);
            MoveFileDragPreview(dragPreview,draggedFile,point);
            SetCursor(LoadCursorW(nullptr,target==FileDropTarget::None?IDC_NO:IDC_ARROW));
            return 0;
        }
    }
    if(message==WM_CAPTURECHANGED||message==WM_CANCELMODE||message==WM_NCDESTROY) {
        dragCancelled=dragCancelled||dragging;draggedFile.clear();dragging=false;hideDragPreview();
    }
    if(message==WM_KEYDOWN&&wParam==VK_ESCAPE&&dragging) {
        dragCancelled=true;dragging=false;draggedFile.clear();hideDragPreview();
        if(GetCapture()==window)ReleaseCapture();
        return 0;
    }
    if(message==WM_LBUTTONUP) {
        TVHITTESTINFO hit{};hit.pt={GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        auto item=TreeView_HitTest(window,&hit);
        auto path=std::move(draggedFile);draggedFile.clear();
        const bool drop=dragging;dragging=false;hideDragPreview();
        auto result=DefSubclassProc(window,message,wParam,lParam);
        if(!path.empty()&&GetCapture()==window)ReleaseCapture();
        if(!dragCancelled) {
            if(drop) {
                ClientToScreen(window,&hit.pt);
                auto target=WorkspaceDropTarget(hit.pt);
                if(target==FileDropTarget::Terminal)chat::InsertTerminalPaths(terminalWindow,{path});
                if(target==FileDropTarget::Chat)AttachFiles({path});
                if(target==FileDropTarget::Workspace)DropIntoWorkspace(WorkspaceFolderAt(hit.pt),{path},true);
            }else if(WorkspaceFileHit(item,hit)&&item==TreeView_GetSelection(window))OpenWorkspacePreview(item);
        }
        dragCancelled=false;
        return result;
    }
    auto result=DefSubclassProc(window,message,wParam,lParam);
    if(message==WM_PAINT||message==WM_VSCROLL||message==WM_HSCROLL||message==WM_MOUSEWHEEL)UpdateWorkspaceScrollbar();
    return result;
}
}
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    switch(message) {
    case WM_NCCALCSIZE:
        if(IsZoomed(window)) {
            auto& rect=wParam?reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam)->rgrc[0]:*reinterpret_cast<RECT*>(lParam);
            MONITORINFO monitor{sizeof(monitor)};
            if(GetMonitorInfoW(MonitorFromRect(&rect,MONITOR_DEFAULTTONEAREST),&monitor))rect=monitor.rcWork;
        }
        return 0;
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};ScreenToClient(window,&point);RECT rect;GetClientRect(window,&rect);
        if(!IsZoomed(window)) {
            int edge=Px(6);bool left=point.x<edge,right=point.x>=rect.right-edge,top=point.y<edge,bottom=point.y>=rect.bottom-edge;
            if(top)return left?HTTOPLEFT:right?HTTOPRIGHT:HTTOP;
            if(bottom)return left?HTBOTTOMLEFT:right?HTBOTTOMRIGHT:HTBOTTOM;
            if(left)return HTLEFT;if(right)return HTRIGHT;
        }
        if(point.y<Px(Header)&&point.x<rect.right-Px(Header)*3)return HTCAPTION;
        return HTCLIENT;
    }
    case WM_CREATE: {
        app=window;dpi=GetDpiForWindow(window);auto instance=reinterpret_cast<CREATESTRUCTW*>(lParam)->hInstance;
        BOOL dark=TRUE;DwmSetWindowAttribute(window,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
        try {worker=std::make_unique<chat::ChatWorker>(configDirectory,[window](chat::Result result){auto value=std::make_unique<chat::Result>(std::move(result));if(PostMessageW(window,WM_APP+1,0,reinterpret_cast<LPARAM>(value.get())))value.release();});}
        catch(...){return -1;}
        auto resource=FindResourceW(instance,MAKEINTRESOURCEW(101),RT_RCDATA);
        auto loaded=resource?LoadResource(instance,resource):nullptr;DWORD fonts=0;
        if(loaded)iconFontResource=AddFontMemResourceEx(LockResource(loaded),SizeofResource(instance,resource),nullptr,&fonts);
        if(!iconFontResource)return -1;
        surfaceBrush=CreateSolidBrush(Surface);CreateFonts();
        auto button=[&](const wchar_t* name,int id){HWND control=CreateWindowW(L"BUTTON",name,WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_CLIPSIBLINGS|BS_OWNERDRAW,0,0,0,0,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);auto original=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(control,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(ButtonProc)));if(!oldButtonProc)oldButtonProc=original;return control;};
        newButton=button(L"New chat",1);settingsButton=button(L"Settings",2);sendButton=button(L"Send message",5);minButton=button(L"Minimize",10);maxButton=button(L"Restore",11);closeButton=button(L"Close",12);
        WNDCLASSW scrollClass{};scrollClass.lpfnWndProc=ConversationScrollProc;scrollClass.hInstance=instance;
        scrollClass.lpszClassName=L"ChatDarkScroll";scrollClass.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&scrollClass);
        conversationScroll=CreateWindowW(scrollClass.lpszClassName,L"Conversation scrollbar",WS_CHILD|WS_TABSTOP,0,0,0,0,window,reinterpret_cast<HMENU>(13),instance,nullptr);
        historyButton=button(L"Chats",9);
        chatList=CreateWindowW(L"LISTBOX",L"",WS_CHILD|WS_CLIPSIBLINGS|WS_TABSTOP|WS_VSCROLL|
            LBS_NOTIFY|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT,0,0,0,0,window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ChatListControl)),instance,nullptr);
        if(!chatList)return -1;
        SetWindowTheme(chatList,L"DarkMode_Explorer",nullptr);
        SetWindowSubclass(chatList,SettingsScrollProc,3,0);
        SetWindowSubclass(chatList,ChatListProc,1,0);
        workspaceButton=button(L"Workspace",8);
        terminalButton=button(L"Terminal",25);
        watchButton=button(L"Watch mode",14);
        watchRepeatButton=button(L"Repeat: Once",WatchPanelRepeat);
        watchStartButton=button(L"Start watching",WatchPanelStart);
        auto watchField=[&](int id,DWORD style,WPARAM limit) {
            auto field=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_TABSTOP|style,0,0,0,0,window,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
            SetWindowSubclass(field,SettingsEditProc,1,1);
            SendMessageW(field,EM_SETLIMITTEXT,limit,0);return field;
        };
        watchIntervalInput=watchField(WatchPanelInterval,ES_NUMBER|ES_AUTOHSCROLL,4);
        watchConditionInput=watchField(WatchPanelCondition,ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,2000);
        watchActionInput=watchField(WatchPanelAction,ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,2000);
        clearAttachmentsButton=button(L"Remove attachments",6);ShowWindow(clearAttachmentsButton,SW_HIDE);
        INITCOMMONCONTROLSEX commonControls{sizeof(commonControls),ICC_WIN95_CLASSES};InitCommonControlsEx(&commonControls);
        workspacePicker=button(L"Choose workspace folder",15);ShowWindow(workspacePicker,SW_HIDE);
        workspaceTree=CreateWindowW(WC_TREEVIEWW,L"Workspace files",WS_CHILD|WS_TABSTOP|WS_CLIPSIBLINGS|
            TVS_HASBUTTONS|TVS_LINESATROOT|TVS_FULLROWSELECT|TVS_SHOWSELALWAYS|TVS_DISABLEDRAGDROP,
            0,0,0,0,window,reinterpret_cast<HMENU>(16),instance,nullptr);
        if(!workspaceTree)return -1;
        DragAcceptFiles(workspaceTree,TRUE);
        SetWindowSubclass(workspaceTree,WorkspaceTreeProc,1,0);
        SetWindowTheme(workspaceTree,L"DarkMode_Explorer",nullptr);
        TreeView_SetBkColor(workspaceTree,Background);TreeView_SetTextColor(workspaceTree,Ink);
        TreeView_SetExtendedStyle(workspaceTree,TVS_EX_DOUBLEBUFFER,TVS_EX_DOUBLEBUFFER);
        StyleWorkspaceTree();
        scrollClass.lpfnWndProc=DarkScrollbarProc;scrollClass.lpszClassName=DarkScrollbarClass;
        RegisterClassW(&scrollClass);
        workspaceScroll=CreateWindowW(scrollClass.lpszClassName,L"Workspace scrollbar",WS_CHILD|WS_CLIPSIBLINGS,
            0,0,0,0,window,reinterpret_cast<HMENU>(19),instance,nullptr);
        workspaceHorizontalScroll=CreateWindowW(scrollClass.lpszClassName,L"Workspace horizontal scrollbar",WS_CHILD|WS_CLIPSIBLINGS,
            0,0,0,0,window,reinterpret_cast<HMENU>(20),instance,nullptr);
        navTooltips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,window,nullptr,instance,nullptr);
        for(auto control:{newButton,historyButton,workspaceButton,workspacePicker,terminalButton,watchButton,settingsButton,sendButton,clearAttachmentsButton}) {
            TOOLINFOW tool{};tool.cbSize=sizeof(tool);tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tool.hwnd=window;tool.uId=reinterpret_cast<UINT_PTR>(control);tool.lpszText=LPSTR_TEXTCALLBACKW;
            SendMessageW(navTooltips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
        }
        input=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|ES_NOHIDESEL,0,0,0,0,window,reinterpret_cast<HMENU>(3),instance,nullptr);
        SendMessageW(input,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont),TRUE);SendMessageW(input,EM_SETLIMITTEXT,12000,0);
        SendMessageW(input,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
        oldInputProc=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(input,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(InputProc)));
        try {
            savedHistory=chat::LoadChatHistory(configDirectory);
            for(const auto& item:savedHistory.chats)if(item.id==savedHistory.activeId){messages=item.messages;apiHistory=item.context;restoringChat=true;SetWindowTextW(input,item.draft.c_str());restoringChat=false;chat::ChatWorkspace(configDirectory,item.id);break;}
            PersistChat();scroll=1000000;
        }catch(const std::exception& error){historyWritable=false;historyError=chat::Wide(error.what());PostMessageW(window,WM_APP+2,0,0);PersistChat();}
        DragAcceptFiles(window,TRUE);DragAcceptFiles(input,TRUE);SetTimer(window,11,100,nullptr);
        return 0;
    }
    case WM_DPICHANGED: {
        dpi=HIWORD(wParam);CreateFonts();auto rect=reinterpret_cast<RECT*>(lParam);
        StyleWorkspaceTree();
        SetWindowPos(window,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE);Layout();return 0;
    }
    case WM_MOVE:
        if(IsWindowVisible(window))SetTimer(window,WindowPlacementTimer,350,nullptr);
        return 0;
    case WM_SIZE:
        if(IsWindowVisible(window))SetTimer(window,WindowPlacementTimer,350,nullptr);
        Layout();return 0;
    case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize={Px(360),Px(540)};return 0;
    case WM_COMMAND:
        if(LOWORD(wParam)==9&&HIWORD(wParam)==BN_CLICKED){
            ToggleChatsPanel();return 0;
        }
        if(LOWORD(wParam)==ChatListControl&&HIWORD(wParam)==LBN_SELCHANGE) {
            auto index=SendMessageW(chatList,LB_GETCURSEL,0,0);
            if(index!=LB_ERR)OpenChat(static_cast<size_t>(index));
            return 0;
        }
        if(LOWORD(wParam)==8&&HIWORD(wParam)==BN_CLICKED){
            if(watchPanelVisible||chatsVisible)ShowWorkspace(true);
            else if(workspaceOnly&&(previewActive||terminalActive)){
                if(CloseWorkspacePreview()){terminalActive=false;ShowWorkspace(true);}
            }
            else ShowWorkspace(!workspaceView.visible);
            return 0;
        }
        if(LOWORD(wParam)==25&&HIWORD(wParam)==BN_CLICKED){ShowTerminal(window);return 0;}
        if(LOWORD(wParam)==15&&HIWORD(wParam)==BN_CLICKED){ChooseWorkspace(window);return 0;}
        if(LOWORD(wParam)==14&&HIWORD(wParam)==BN_CLICKED){ShowWatchPanel(!watchPanelVisible);return 0;}
        if(LOWORD(wParam)==WatchPanelRepeat&&HIWORD(wParam)==BN_CLICKED){
            if(!watchEnabled){watchRepeat=!watchRepeat;SetWindowTextW(watchRepeatButton,watchRepeat?L"Repeat: Until stopped":L"Repeat: Once");}
            return 0;
        }
        if(LOWORD(wParam)==WatchPanelStart&&HIWORD(wParam)==BN_CLICKED){StartWatchFromPanel();return 0;}
        if(LOWORD(wParam)==6&&HIWORD(wParam)==BN_CLICKED){pendingAttachments.clear();Layout();SetFocus(input);return 0;}
        if(HIWORD(wParam)==BN_CLICKED){switch(LOWORD(wParam)){case 1:Reset();break;case 2:OpenSettings();break;case 5:if(watchEnabled)StopWatch();else if(busy)StopAgent();else Send();break;case 10:ShowWindow(window,SW_MINIMIZE);break;case 11:ShowWindow(window,IsZoomed(window)?SW_RESTORE:SW_MAXIMIZE);break;case 12:PostMessageW(window,WM_CLOSE,0,0);break;}}
        if(HIWORD(wParam)==EN_CHANGE&&LOWORD(wParam)==3){RedrawWindow(input,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE);if(!recallingPrompt){recalledPrompt.reset();promptRecallDraft.clear();}Layout(true);if(!restoringChat)SetTimer(window,9,700,nullptr);}
        return 0;
    case WM_NOTIFY: {
        auto notification=reinterpret_cast<NMHDR*>(lParam);
        if(notification->hwndFrom==workspaceTree) {
            if(notification->code==NM_CUSTOMDRAW)return DrawWorkspaceTree(*reinterpret_cast<NMTVCUSTOMDRAW*>(lParam));
            if(notification->code==TVN_ITEMEXPANDINGW) {
                auto change=reinterpret_cast<NMTREEVIEWW*>(lParam);
                if(change->action==TVE_EXPAND)LoadWorkspaceChildren(change->itemNew.hItem);
                return FALSE;
            }
            if(notification->code==TVN_ITEMEXPANDEDW) {
                auto change=reinterpret_cast<NMTREEVIEWW*>(lParam);
                auto item=change->itemNew.hItem;
                auto node=workspaceNodes.find(item);
                if(node==workspaceNodes.end())return 0;
                bool changed;
                if(change->itemNew.state&TVIS_EXPANDED) {
                    changed=workspaceView.expanded.insert(node->second.path).second;
                    for(auto child=TreeView_GetChild(workspaceTree,item);child;child=TreeView_GetNextSibling(workspaceTree,child))
                        RestoreWorkspaceExpansion(child);
                }else changed=workspaceView.expanded.erase(node->second.path)!=0;
                if(changed)SetTimer(window,WindowPlacementTimer,350,nullptr);
                return 0;
            }
            if(notification->code==TVN_KEYDOWN) {
                auto key=reinterpret_cast<NMTVKEYDOWN*>(lParam)->wVKey;
                if(key==VK_F5){RefreshWorkspaceTree(true);return 0;}
                if(key==VK_RETURN){OpenWorkspacePreview(TreeView_GetSelection(workspaceTree));return 0;}
            }
        }
        if(notification->hwndFrom==navTooltips&&notification->code==TTN_GETDISPINFOW) {
            auto info=reinterpret_cast<NMTTDISPINFOW*>(lParam);
            auto control=reinterpret_cast<HWND>(info->hdr.idFrom);
            if(control==previewSave||control==previewSource) {
                info->lpszText=const_cast<wchar_t*>(control==previewSave?L"Save file (Ctrl+S)":
                    previewDocument&&previewDocument->source?L"Show formatted Markdown":L"Edit Markdown source");
                return 0;
            }
            if(control==historyButton){info->lpszText=const_cast<wchar_t*>(chatsVisible?L"Close chats":L"Chats");return 0;}
            if(control==terminalButton){info->lpszText=const_cast<wchar_t*>(L"Terminal");return 0;}
            if(control==watchButton){info->lpszText=const_cast<wchar_t*>(L"Watch mode setup");return 0;}
            if(control==sendButton&&watchEnabled){info->lpszText=const_cast<wchar_t*>(L"Stop watch mode");return 0;}
            if(control==workspaceButton||control==workspacePicker) {
                info->lpszText=const_cast<wchar_t*>(control==workspacePicker?L"Choose workspace folder":workspaceRight>sideWidth?L"Close workspace":L"Open workspace");
                return 0;
            }
            info->lpszText=const_cast<wchar_t*>(control==clearAttachmentsButton?L"Remove attachments":control==sendButton?(busy?L"Stop agent":L"Send message"):control==settingsButton?L"Settings":control==historyButton?L"Chat history":L"New chat");
            return 0;
        }
        break;
    }
    case WM_DROPFILES: {
        auto drop=reinterpret_cast<HDROP>(wParam);
        if(terminalActive&&terminalWindow) {
            POINT point{};RECT target{};
            if(DragQueryPoint(drop,&point)) {
                GetWindowRect(terminalWindow,&target);
                MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&target),2);
                if(PtInRect(&target,point))return SendMessageW(terminalWindow,WM_DROPFILES,wParam,lParam);
            }
        }
        struct DropGuard {HDROP value;~DropGuard(){DragFinish(value);}} guard{drop};
        POINT point{};
        if(DragQueryPoint(drop,&point)) {
            ClientToScreen(window,&point);
            auto folder=WorkspaceFolderAt(point);
            if(!folder.empty()){DropIntoWorkspace(folder,DroppedPaths(drop),false);return 0;}
        }
        AttachFiles(DroppedPaths(drop));
        return 0;
    }
    case WM_APP+1: {
        std::unique_ptr<chat::Result> result(reinterpret_cast<chat::Result*>(lParam));
        if(result->generation!=generation)return 0;
        const bool follow=scroll>=std::max(0,conversationExtent-conversationPage)-Px(24);
        if(!result->final&&result->kind==chat::UpdateKind::Status) {
            PromptActivity(L"Running");
        } else if(!result->final&&(result->kind==chat::UpdateKind::StepStart||result->kind==chat::UpdateKind::Diagnostic)) {
            const auto index=messages.size();
            messages.push_back({L"tool_display",std::move(result->reply.text)});
            if(!result->stepSummary.empty()) {
                messages.back().stepSummary=std::move(result->stepSummary);
                if(result->kind==chat::UpdateKind::Diagnostic)messages.back().stepSummary+=L" \u00b7 0 tokens";
            }
            if(result->kind==chat::UpdateKind::StepStart)activeStep=index;
        } else if(!result->final&&(result->kind==chat::UpdateKind::Tool||result->kind==chat::UpdateKind::ModelEnd)) {
            if(activeStep) {
                auto& step=messages[*activeStep];
                step.stepSummary=std::move(result->stepSummary);
                if(result->kind==chat::UpdateKind::ModelEnd)step.text=std::move(result->reply.text);
                else step.text+=L"\n\n"+result->reply.text;
                activeStep.reset();
            }
            if(result->kind==chat::UpdateKind::ModelEnd) {
                promptUsage.Add(result->reply.metrics);
                PromptActivity(L"Running");
            }
        } else if(!result->final&&result->kind==chat::UpdateKind::SegmentEnd) {
            if(streamingMessage)messages[*streamingMessage]={L"assistant",std::move(result->reply.text)};
            else if(!result->reply.text.empty())messages.push_back({L"assistant",std::move(result->reply.text)});
            streamingMessage.reset();
        } else
        if(!result->final) {
            if(!streamingMessage){streamingMessage=messages.size();messages.push_back({L"streaming",{}});}
            messages[*streamingMessage].text+=result->reply.text;
        } else {
            busy=false;
            SetWindowTextW(sendButton,watchEnabled?L"Stop watch mode":L"Send message");InvalidateRect(sendButton,nullptr,TRUE);
            InterruptStep(L"Failed");
            promptUsage.elapsedMs+=result->reply.metrics.elapsedMs;
            promptRunStarted=0;
            PromptActivity(result->reply.ok?(watchEnabled&&(watchRepeat||!result->watchComplete)?L"Watching":L""):L"Failed");
            if(!result->history.empty())apiHistory=std::move(result->history);
            if(result->reply.ok&&streamingMessage)messages[*streamingMessage]={L"assistant",std::move(result->reply.text)};
            else {
                if(streamingMessage)messages[*streamingMessage].role=L"partial";
                messages.push_back({result->reply.ok?L"assistant":L"error",std::move(result->reply.text)});
            }
            streamingMessage.reset();
            if(watchEnabled) {
                if((result->watchComplete&&!watchRepeat)||!result->reply.ok){currentPrompt.reset();StopWatch(false);}
                else SetTimer(window,WatchTimer,watchIntervalMs,nullptr);
            }else currentPrompt.reset();
            PersistChat();
            RefreshWorkspaceTree(true);
        }
        if(follow)scroll=1000000;
        InvalidateRect(window,nullptr,FALSE);return 0;
    }
    case WM_APP+2:if(!historyError.empty()){auto error=std::move(historyError);historyError.clear();ShowModalMessage(window,error.c_str(),L"Chat history",MB_OK|MB_ICONERROR);}return 0;
    case WM_INPUT:
        if(keepAwakeEnabled)lastMouseActivity=GetTickCount64();
        break;
    case WM_TIMER:
        if(wParam==KeepAwakeTimer){CheckIdleMouse();return 0;}
        if(wParam==WatchTimer){RunWatchCycle();return 0;}
        if(wParam==WindowPlacementTimer) {
            KillTimer(window,WindowPlacementTimer);
            try{SaveInterfaceState(window);}catch(...){}
            return 0;
        }
        if(wParam==11){if(chatImages.Poll()){if(scroll>=std::max(0,conversationExtent-conversationPage)-Px(24))scroll=1000000;InvalidateRect(window,&layout.conversation,FALSE);}return 0;}
        if(wParam==9){KillTimer(window,9);PersistChat();return 0;}
        if(wParam==10&&dragText) {
            POINT point{};GetCursorPos(&point);ScreenToClient(window,&point);
            if(point.y<layout.conversation.top+Px(16)||point.y>layout.composer.top-Px(16)) {
                SetConversationScroll(scroll+(point.y<layout.conversation.top+Px(16)?-Px(24):Px(24)));
                UpdateWindow(window);point.y=std::clamp<LONG>(point.y,layout.conversation.top,layout.composer.top-1);
                textEnd=HitChatText(point);InvalidateRect(window,&layout.conversation,FALSE);
            }
            return 0;
        }break;
    case WM_HOTKEY:
        if(wParam==WatchStopHotkey){StopWatch();return 0;}
        break;
    case WM_KEYDOWN:
        if(wParam=='C'&&(GetKeyState(VK_CONTROL)&0x8000)){UpdateWindow(window);CopyChatSelection();return 0;}
        if(wParam=='A'&&(GetKeyState(VK_CONTROL)&0x8000)){textAnchor={0,0};textEnd={messages.size()*2,0};InvalidateRect(window,&layout.conversation,FALSE);return 0;}
        if(wParam==VK_ESCAPE){textAnchor=textEnd={};InvalidateRect(window,&layout.conversation,FALSE);return 0;}
        break;
    case WM_LBUTTONDOWN: {
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        if(HitLeftPanelDivider(point)) {
            leftPanelDragOffset=point.x-leftPanelRight;
            resizingLeftPanel=true;SetCapture(window);InvalidateRect(window,nullptr,FALSE);return 0;
        }
        if(PtInRect(&layout.conversation,point)&&!PtInRect(&layout.composer,point)) {
            UpdateWindow(window);
            for(const auto& step:stepHits)if(PtInRect(&step.rect,point)) {
                pressedStep=step.index;SetCapture(window);return 0;
            }
            SetFocus(window);textAnchor=textEnd=HitChatText(point);dragText=true;SetCapture(window);SetTimer(window,10,40,nullptr);
            InvalidateRect(window,&layout.conversation,FALSE);return 0;
        }break;
    }
    case WM_MOUSEMOVE:
        if(resizingLeftPanel){ResizeLeftPanel(GET_X_LPARAM(lParam));return 0;}
        if(dragText){textEnd=HitChatText({GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)});InvalidateRect(window,&layout.conversation,FALSE);return 0;}break;
    case WM_CAPTURECHANGED:
        if(resizingLeftPanel){resizingLeftPanel=false;SetTimer(window,WindowPlacementTimer,350,nullptr);InvalidateRect(window,nullptr,FALSE);}
        pressedStep.reset();dragText=false;KillTimer(window,10);break;
    case WM_CONTEXTMENU: {
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};auto client=point;ScreenToClient(window,&client);
        if(PtInRect(&layout.conversation,client)&&!PtInRect(&layout.composer,client)) {
            UpdateWindow(window);auto menu=CreatePopupMenu();if(HasTextSelection())AppendMenuW(menu,MF_STRING,2,L"Copy\tCtrl+C");AppendMenuW(menu,MF_STRING,1,L"Select/copy chat text...");
            auto choice=TrackPopupMenu(menu,TPM_RETURNCMD,point.x,point.y,0,window,nullptr);DestroyMenu(menu);
            if(choice==1)OpenTranscript();else if(choice==2)CopyChatSelection();return 0;
        }break;
    }
    case WM_MOUSEWHEEL:SetConversationScroll(scroll-GET_WHEEL_DELTA_WPARAM(wParam)/WHEEL_DELTA*Px(64));return 0;
    case WM_LBUTTONUP: {
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        if(resizingLeftPanel){ResizeLeftPanel(point.x);ReleaseCapture();return 0;}
        if(pressedStep) {
            auto index=*pressedStep;pressedStep.reset();ReleaseCapture();
            UpdateWindow(window);
            for(const auto& step:stepHits)if(step.index==index&&PtInRect(&step.rect,point)&&!PtInRect(&layout.composer,point)) {
                messages[index].stepExpanded=!messages[index].stepExpanded;
                InvalidateRect(window,&layout.conversation,FALSE);break;
            }
            return 0;
        }
        if(dragText){textEnd=HitChatText({GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)});dragText=false;ReleaseCapture();InvalidateRect(window,&layout.conversation,FALSE);if(HasTextSelection())return 0;}
        if(PtInRect(&layout.conversation,point)&&!PtInRect(&layout.composer,point))for(const auto& link:responseLinks)if(PtInRect(&link.rect,point)) {
            if(link.workspace) {
                auto workspace=ResponseWorkspace();
                if(chat::IsWorkspaceFile(workspace,link.href))OpenWorkspacePreview(workspace/link.href);
                else ShowModalMessage(window,L"This file is no longer available in the workspace.",L"Workspace",MB_OK|MB_ICONINFORMATION);
            }else ShellExecuteW(window,L"open",link.href.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            return 0;
        }
        break;
    }
    case WM_SETCURSOR: {
        POINT point{};GetCursorPos(&point);ScreenToClient(window,&point);
        if(LOWORD(lParam)==HTCLIENT&&(resizingLeftPanel||HitLeftPanelDivider(point))){SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));return TRUE;}
        if(LOWORD(lParam)==HTCLIENT&&!PtInRect(&layout.composer,point))for(const auto& step:stepHits)if(PtInRect(&step.rect,point)){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}
        if(LOWORD(lParam)==HTCLIENT&&PtInRect(&layout.conversation,point)&&!PtInRect(&layout.composer,point))for(const auto& link:responseLinks)if(PtInRect(&link.rect,point)){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}
        if(LOWORD(lParam)==HTCLIENT&&PtInRect(&layout.conversation,point)&&!PtInRect(&layout.composer,point)){SetCursor(LoadCursorW(nullptr,IDC_IBEAM));return TRUE;}
        break;
    }
    case WM_CTLCOLORLISTBOX:SetTextColor(reinterpret_cast<HDC>(wParam),Ink);SetBkColor(reinterpret_cast<HDC>(wParam),Background);SetDCBrushColor(reinterpret_cast<HDC>(wParam),Background);return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    case WM_CTLCOLOREDIT: {
        auto dc=reinterpret_cast<HDC>(wParam);SetTextColor(dc,Ink);SetBkColor(dc,Surface);
        if(reinterpret_cast<HWND>(lParam)==input&&composerBackdropBrush){SetBkMode(dc,TRANSPARENT);AlignComposerBrush(dc,input);return reinterpret_cast<LRESULT>(composerBackdropBrush);}
        return reinterpret_cast<LRESULT>(surfaceBrush);
    }
    case WM_DRAWITEM: {
        auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if(item.CtlID==ChatListControl) {
            auto rect=item.rcItem;
            Fill(item.hDC,rect,item.itemState&ODS_SELECTED?RGB(48,59,69):Background);
            if(item.itemID<savedHistory.chats.size()) {
                rect.left+=Px(8);rect.right-=Px(8);
                Text(item.hDC,savedHistory.chats[item.itemID].title,rect,smallFont,Ink,
                    DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
            }
            return TRUE;
        }
        DrawButton(item);return TRUE;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint;HDC dc=BeginPaint(window,&paint);RECT rect;GetClientRect(window,&rect);
        if(rect.right>0&&rect.bottom>0){HDC buffer=CreateCompatibleDC(dc);HBITMAP bitmap=CreateCompatibleBitmap(dc,rect.right,rect.bottom);auto old=SelectObject(buffer,bitmap);Paint(buffer);BitBlt(dc,0,0,rect.right,rect.bottom,buffer,0,0,SRCCOPY);SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);}EndPaint(window,&paint);return 0;
    }
    case WM_ERASEBKGND:return 1;
    case WM_CLOSE:
        if(!ConfirmPreviewChanges())return 0;
        StopWatch();
        try{SaveInterfaceState(window);}catch(const std::exception& error){ShowModalMessage(window,chat::Wide(error.what()).c_str(),L"Window position",MB_OK|MB_ICONERROR);}
        break;
    case WM_QUERYENDSESSION:try{SaveInterfaceState(window);}catch(...){}return TRUE;
    case WM_DESTROY:
        StopWatch(false);
        ConfigureKeepAwake(window,false);
        KillTimer(window,WindowPlacementTimer);
        KillTimer(window,11);
        KillTimer(window,9);if(busy)StopAgent();else PersistChat();
        if(worker){worker->Stop();worker.reset();}
        if(workspaceIcons){TreeView_SetImageList(workspaceTree,nullptr,TVSIL_NORMAL);ImageList_Destroy(workspaceIcons);}
        {MSG pending;while(PeekMessageW(&pending,window,WM_APP+1,WM_APP+1,PM_REMOVE))delete reinterpret_cast<chat::Result*>(pending.lParam);}
        for(auto font:{bodyFont,labelFont,smallFont,stepFont,codeFont,navIconFont,captionIconFont})if(font)DeleteObject(font);
        for(const auto& font:markdownFonts)DeleteObject(font.second);markdownFonts.clear();
        if(iconFontResource)RemoveFontMemResourceEx(iconFontResource);
        if(composerBackdropBrush)DeleteObject(composerBackdropBrush);
        DeleteObject(surfaceBrush);PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(window,message,wParam,lParam);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t path[MAX_PATH];GetModuleFileNameW(nullptr,path,MAX_PATH);configDirectory=std::filesystem::path(path).parent_path();
    if(!std::filesystem::exists(configDirectory/L"provider-settings.json")&&!std::filesystem::exists(configDirectory/L".env")&&(std::filesystem::exists(configDirectory.parent_path()/L".env")||std::filesystem::exists(configDirectory.parent_path()/L"provider-settings.json")))configDirectory=configDirectory.parent_path();
    WNDCLASSW windowClass{};windowClass.lpfnWndProc=WindowProc;windowClass.hInstance=instance;windowClass.lpszClassName=L"ChatHarness";windowClass.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    windowClass.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));RegisterClassW(&windowClass);
    auto savedWindow=chat::LoadWindowState(configDirectory);
    if(savedWindow){settingsLastTab=savedWindow->settingsTab;workspaceView=std::move(savedWindow->workspace);}
    RECT bounds=savedWindow?chat::VisibleWindowRect(savedWindow->normal):RECT{CW_USEDEFAULT,CW_USEDEFAULT,0,0};
    // The client area draws the title bar and owns its caption buttons.
    constexpr DWORD windowStyle=WS_THICKFRAME|WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX|WS_CLIPCHILDREN;
    HWND window=CreateWindowW(windowClass.lpszClassName,L"",windowStyle,bounds.left,bounds.top,savedWindow?bounds.right-bounds.left:1120,savedWindow?bounds.bottom-bounds.top:820,nullptr,nullptr,instance,nullptr);
    if(!window)return 1;
    try {ConfigureKeepAwake(window,chat::LoadConfig(configDirectory).keepAwake);}catch(...){}
    auto smallIcon=LoadImageW(instance,MAKEINTRESOURCEW(1),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED);
    SendMessageW(window,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(smallIcon));
    if(savedWindow){auto rect=chat::VisibleWindowRect(savedWindow->normal,GetDpiForWindow(window));SetWindowPos(window,nullptr,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,SWP_NOZORDER|SWP_NOACTIVATE);}
    bool maximize=!savedWindow||savedWindow->maximized;
    int showCommand=maximize?SW_SHOWMAXIMIZED:SW_SHOWNORMAL;
    ShowWindow(window,showCommand);
    // The launcher's startup state can override the first ShowWindow call.
    if(!IsWindowVisible(window)||IsIconic(window)||((IsZoomed(window)!=FALSE)!=maximize))ShowWindow(window,showCommand);
    SetFocus(workspaceOnly?workspaceTree:input);
    MSG message;BOOL status;while((status=GetMessageW(&message,nullptr,0,0))>0){
        TranslateMessage(&message);DispatchMessageW(&message);
    }
    return status==-1?1:0;
}

