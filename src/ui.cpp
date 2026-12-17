#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>
#include "toolkit.h"
#include "language.h"
#include "app_info.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <memory>
#include <map>
#include <cmath>
#include <bit>

using namespace toolkit;
#include "ui.h"
namespace toolkit::ui {
const wchar_t* operations[]={tr(L"解密 PDF"),tr(L"合并 PDF"),tr(L"提取页面"),tr(L"拆分页面"),tr(L"删除页面"),tr(L"旋转页面"),tr(L"页面倒序"),tr(L"骑马订拼版"),tr(L"多页合一"),tr(L"添加页码"),tr(L"文字水印"),tr(L"图片转 PDF"),tr(L"切分页面")};
static_assert(std::size(operations)==operation_count);
std::wstring text(HWND h){int n=GetWindowTextLengthW(h);std::wstring s(n+1,0);GetWindowTextW(h,s.data(),n+1);s.resize(n);return s;}
double number(const std::wstring& s){size_t p=0;double n=std::stod(s,&p);if(p!=s.size()||!std::isfinite(n))throw std::runtime_error(tr("数字参数格式错误"));return n;}
int integer(const std::wstring& s){double n=number(s);if(n!=std::floor(n)||n<0||n>1000000000)throw std::runtime_error(tr("整数参数无效"));return (int)n;}
std::shared_ptr<const std::wstring> secret(std::wstring value){
    auto owner=std::shared_ptr<std::wstring>(new std::wstring,[](std::wstring* p){
        SecureZeroMemory(p->data(),p->size()*sizeof(wchar_t));
        delete p;
    });
    owner->assign(value);
    SecureZeroMemory(value.data(),value.size()*sizeof(wchar_t));
    return owner;
}
constexpr UINT DONE=WM_APP+1, CONFIRM_PLAINTEXT=WM_APP+2;
constexpr UINT_PTR TASK_TIMER=1;
HWND window;HFONT font;std::thread worker;std::atomic_bool cancelled=false;bool busy=false,closing=false;UINT dpi=96;
std::mutex task_mutex;
std::optional<std::pair<int,std::wstring>> task_progress;
std::optional<Result> task_result;
std::vector<std::wstring> added_paths;
std::wstring last_output;
bool adding=false;int scroll_offset=0,scroll_range=0;
std::vector<HWND> widgets;std::map<int,HWND> controls;
std::map<HWND,std::wstring> captions;
int unit(int n){return MulDiv(n,dpi,96);}
UINT window_dpi(HWND h){
    auto get=std::bit_cast<UINT(WINAPI*)(HWND)>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetDpiForWindow"));
    if(get)return get(h);
    HDC dc=GetDC(h);UINT value=dc?(UINT)GetDeviceCaps(dc,LOGPIXELSX):96;if(dc)ReleaseDC(h,dc);return value;
}
void refresh_font(){
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    auto get=std::bit_cast<BOOL(WINAPI*)(UINT,UINT,PVOID,UINT,UINT)>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"SystemParametersInfoForDpi"));
    if(get)get(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0,dpi);
    else SystemParametersInfoW(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0);
    HFONT next=CreateFontIndirectW(&metrics.lfMessageFont);if(!next)return;
    for(HWND h:widgets)SendMessageW(h,WM_SETFONT,(WPARAM)next,TRUE);
    if(font)DeleteObject(font);
    font=next;
}
HWND control(int id,const wchar_t* cls,const wchar_t* label,DWORD style){
    HWND h=CreateWindowExW((wcscmp(cls,L"EDIT")==0||wcscmp(cls,L"LISTBOX")==0)?WS_EX_CLIENTEDGE:0,
        cls,label,WS_CHILD|WS_VISIBLE|style,0,0,0,0,window,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
    SendMessageW(h,WM_SETFONT,(WPARAM)font,TRUE);if(wcscmp(cls,L"STATIC")==0||wcscmp(cls,L"BUTTON")==0)captions[h]=label;widgets.push_back(h);if(id)controls[id]=h;return h;
}
void move(HWND h,int x,int y,int w,int height){MoveWindow(h,unit(x),unit(y-scroll_offset),unit(std::max(1,w)),unit(std::max(1,height)),FALSE);}
std::vector<Field> fields;
std::map<int,std::map<std::wstring,std::wstring>> tab_values;
int active_tab=0;
Operation operation(){
    auto it=controls.find(TAB);
    if(it==controls.end()||!it->second)return Operation::Decrypt;
    int i=(int)SendMessageW(it->second,TCM_GETCURSEL,0,0);
    return (Operation)std::clamp(i,0,operation_count-1);
}
Field& field(const wchar_t* name){for(auto& f:fields)if(f.key==name)return f;throw std::runtime_error(tr("界面参数不存在"));}
std::wstring get(const wchar_t* key){return text(field(key).edit);}
bool field_event(const wchar_t* key,LPARAM lp){return std::any_of(fields.begin(),fields.end(),[&](const auto& f){return f.key==key&&f.edit==(HWND)lp;});}
bool checked(const wchar_t* key){return SendMessageW(field(key).edit,BM_GETCHECK,0,0)==BST_CHECKED;}
int selected(const wchar_t* key){return (int)SendMessageW(field(key).edit,CB_GETCURSEL,0,0);}
void add_field(const wchar_t* key,const wchar_t* title,const wchar_t* initial,int kind,unsigned m,std::vector<std::wstring> choices={}){
    Field f{key,initial,kind,m};
    if(kind==1){f.edit=control(100+(int)fields.size(),L"BUTTON",title,WS_TABSTOP|BS_AUTOCHECKBOX);SendMessageW(f.edit,BM_SETCHECK,wcscmp(initial,L"1")==0?BST_CHECKED:BST_UNCHECKED,0);}
    else {f.title=control(0,L"STATIC",title,0);f.edit=control(100+(int)fields.size(),kind==2?L"COMBOBOX":L"EDIT",initial,WS_TABSTOP|(kind==2?(CBS_DROPDOWNLIST|WS_VSCROLL):ES_AUTOHSCROLL));
        if(kind==2){for(auto& s:choices)SendMessageW(f.edit,CB_ADDSTRING,0,(LPARAM)s.c_str());SendMessageW(f.edit,CB_SETCURSEL,0,0);}
        else SendMessageW(f.edit,EM_SETLIMITTEXT,2048,0);}
    f.choices=std::move(choices);fields.push_back(std::move(f));
}
void change_tool(){
    int next=(int)operation();if(next==active_tab)return;
    for(auto& f:fields)if(f.mask&mask((Operation)active_tab))
        tab_values[active_tab][f.key]=f.kind==0?text(f.edit):std::to_wstring(SendMessageW(f.edit,f.kind==1?BM_GETCHECK:CB_GETCURSEL,0,0));
    for(auto& f:fields)if(f.mask&mask((Operation)next)){
        auto found=tab_values[next].find(f.key);
        auto value=found==tab_values[next].end()?(f.kind==2?(next==(int)Operation::Images&&f.key==L"paper"?L"1":L"0"):f.initial):found->second;
        if(f.kind==0)SetWindowTextW(f.edit,value.c_str());
        else SendMessageW(f.edit,f.kind==1?BM_SETCHECK:CB_SETCURSEL,std::stoi(value),0);
    }
    active_tab=next;
}
std::vector<std::wstring> inputs(){
    std::vector<std::wstring> out;int n=(int)SendMessageW(controls[LIST],LB_GETCOUNT,0,0);
    for(int i=0;i<n;++i){int len=(int)SendMessageW(controls[LIST],LB_GETTEXTLEN,i,0);std::wstring s(len+1,0);SendMessageW(controls[LIST],LB_GETTEXT,i,(LPARAM)s.data());s.resize(len);out.push_back(s);}return out;
}
std::vector<int> selected_files(){
    int n=(int)SendMessageW(controls[LIST],LB_GETSELCOUNT,0,0);std::vector<int> selected(std::max(0,n));
    if(n>0)SendMessageW(controls[LIST],LB_GETSELITEMS,n,(LPARAM)selected.data());
    return selected;
}
void update_file_actions(){
    int count=(int)SendMessageW(controls[LIST],LB_GETCOUNT,0,0);auto selected=selected_files();bool up=false,down=false;
    for(int i:selected){up|=i>0&&SendMessageW(controls[LIST],LB_GETSEL,i-1,0)==0;down|=i+1<count&&SendMessageW(controls[LIST],LB_GETSEL,i+1,0)==0;}
    EnableWindow(controls[REMOVE],!busy&&!selected.empty());EnableWindow(controls[CLEAR],!busy&&count>0);
    EnableWindow(controls[UP],!busy&&up);EnableWindow(controls[DOWN],!busy&&down);
    EnableWindow(controls[OPENOUTPUT],!busy&&!last_output.empty());
}
LRESULT CALLBACK file_list_procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_KEYDOWN&&!busy){
        if(wp==VK_DELETE){SendMessageW(window,WM_COMMAND,REMOVE,0);return 0;}
        if(wp=='A'&&(GetKeyState(VK_CONTROL)&0x8000)){SendMessageW(h,LB_SETSEL,TRUE,-1);update_file_actions();return 0;}
    }
    return DefSubclassProc(h,msg,wp,lp);
}
void update_list_extent(){
    HDC dc=GetDC(controls[LIST]);if(!dc)return;auto old=SelectObject(dc,font);int width=0;
    for(auto& path:inputs()){SIZE size{};GetTextExtentPoint32W(dc,path.c_str(),(int)path.size(),&size);width=std::max(width,(int)size.cx+unit(8));}
    SelectObject(dc,old);ReleaseDC(controls[LIST],dc);SendMessageW(controls[LIST],LB_SETHORIZONTALEXTENT,width,0);
}
std::wstring auto_output;
bool updating_output=false;
const std::wstring source_directory=L"{dir}\\";
void read_output(Options& o){
    auto entered=text(controls[OUTPUT]);
    std::filesystem::path value(entered.empty()?default_output(inputs(),operation()):entered);o.output=value.parent_path().wstring();o.output_name=value.filename().wstring();
    if(o.output_name.empty())o.output_name=L"{name}_output.pdf";
}
void update_output_preview(bool refresh_default){
    if(!controls.count(PREVIEW)||updating_output)return;
    auto ins=inputs();auto op=operation();bool aggregate=op==Operation::Merge||op==Operation::Images;
    auto generated=default_output(ins,op);
    auto current=text(controls[OUTPUT]);
    if(refresh_default&&(current.empty()||current==auto_output)){
        updating_output=true;SetWindowTextW(controls[OUTPUT],generated.c_str());updating_output=false;
    }
    auto_output=generated;
    std::wstring preview=tr(L"添加文件后自动填写输出路径，可直接修改。");
    if(!ins.empty()){
        Options o;read_output(o);std::wstring name;
        try{
            std::filesystem::path target=planned_output(o,ins.front(),ins.size()>1);
            if(op==Operation::Split){
                bool grouped=!get(L"pages").empty();
                target=target.parent_path()/split_filename(target.stem().wstring(),grouped,
                        !grouped&&selected(L"parity")==2?2:1);
            }
            name=target.wstring();
        }catch(const std::exception&){name=tr(L"（文件名无效）");}
        preview=std::to_wstring(ins.size())+tr(L" 个文件 · ")+(aggregate?std::wstring(tr(L"输出：")):std::wstring(tr(L"首个输出：")))+name;
    }
    SetWindowTextW(controls[PREVIEW],preview.c_str());
    if(!busy){
        EnableWindow(controls[RUN],!ins.empty());
        auto hint=tr(L"文件（")+std::to_wstring(ins.size())+tr(L"） · ")+(op==Operation::Images?std::wstring(tr(L"添加或拖入 JPG、PNG 图片")):std::wstring(tr(L"添加或拖入 PDF 文件、文件夹")));
        SetWindowTextW(controls[HINT],hint.c_str());
    }
    update_file_actions();
}
void set_busy(bool);
void begin_task(){
    {std::lock_guard lock(task_mutex);task_progress.reset();task_result.reset();added_paths.clear();}
    if(!SetTimer(window,TASK_TIMER,50,nullptr))throw std::runtime_error(tr("无法启动任务状态检查"));
    cancelled=false;SetWindowTextW(controls[CANCEL],tr(L"取消任务"));set_busy(true);SendMessageW(controls[BAR],PBM_SETPOS,0,0);
}
void publish_result(Result result){std::lock_guard lock(task_mutex);task_result.emplace(std::move(result));}
void append_paths(const std::vector<std::wstring>& paths){
    struct Less {bool operator()(const std::wstring& a,const std::wstring& b)const{return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;}};
    auto existing=inputs();std::set<std::wstring,Less> seen(existing.begin(),existing.end());
    for(auto& p:paths)if(seen.insert(p).second)SendMessageW(controls[LIST],LB_ADDSTRING,0,(LPARAM)p.c_str());
    update_list_extent();update_output_preview();
}
void add_paths(const std::vector<std::wstring>& paths){
    if(paths.empty())return;
    try {
        bool folder=std::any_of(paths.begin(),paths.end(),[](const auto& p){return std::filesystem::is_directory(p);});
        if(!folder){append_paths(expand_inputs(paths,operation()));return;}
        adding=true;auto op=operation();bool recursive=checked(L"recursive");begin_task();
        SetWindowTextW(controls[LOG],tr(L"正在扫描文件夹…"));
        worker=std::thread([paths,op,recursive]{Result result;std::vector<std::wstring> expanded;
            try{expanded=expand_inputs(paths,op,recursive,&result,&cancelled);result.succeeded=(int)expanded.size();}
            catch(const std::exception& e){if(cancelled)result.cancelled=true;else{++result.failed;result.errors.push_back(utf8_to_wide(e.what()));}}
            {std::lock_guard lock(task_mutex);added_paths=std::move(expanded);}
            publish_result(std::move(result));
        });
    }catch(const std::exception& e){KillTimer(window,TASK_TIMER);if(busy&&!worker.joinable())set_busy(false);adding=false;MessageBoxW(window,utf8_to_wide(e.what()).c_str(),tr(L"文件错误"),MB_OK|MB_ICONERROR);}
}
void add_files(){
    std::vector<wchar_t> buf(65536);OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=window;
    dialog.lpstrFilter=operation()==Operation::Images?tr(L"图片 (*.jpg;*.jpeg;*.png)\0*.jpg;*.jpeg;*.png\0\0"):tr(L"PDF 文档 (*.pdf)\0*.pdf\0\0");
    dialog.lpstrFile=buf.data();dialog.nMaxFile=(DWORD)buf.size();dialog.Flags=OFN_ALLOWMULTISELECT|OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR;
    if(!GetOpenFileNameW(&dialog))return;
    std::wstring first=buf.data();wchar_t* p=buf.data()+first.size()+1;
    std::vector<std::wstring> chosen;
    if(!*p)chosen.push_back(first);
    else while(*p){chosen.push_back((std::filesystem::path(first)/p).wstring());p+=wcslen(p)+1;}
    add_paths(chosen);
}
void add_folder(){
    IFileOpenDialog* dialog=nullptr;
    if(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))){
        dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);
        if(SUCCEEDED(dialog->Show(window))){
            IShellItem* item=nullptr;
            if(SUCCEEDED(dialog->GetResult(&item))){
                PWSTR p=nullptr;
                if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&p))){add_paths({p});CoTaskMemFree(p);}
                item->Release();
            }
        }
        dialog->Release();
    }
}
void browse(){
    std::vector<wchar_t> buf(32768);auto current=text(controls[OUTPUT]);
    if(current.starts_with(source_directory)){auto ins=inputs();current=(ins.empty()?std::filesystem::current_path():std::filesystem::path(ins[0]).parent_path())/std::filesystem::path(current.substr(source_directory.size()));}
    if(current.size()<buf.size())std::copy(current.begin(),current.end(),buf.begin());
    OPENFILENAMEW d{};d.lStructSize=sizeof(d);d.hwndOwner=window;d.lpstrFile=buf.data();d.nMaxFile=(DWORD)buf.size();
    d.lpstrFilter=L"PDF (*.pdf)\0*.pdf\0\0";d.lpstrDefExt=L"pdf";d.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
    if(GetSaveFileNameW(&d))SetWindowTextW(controls[OUTPUT],buf.data());
}
void layout(){
    RECT rect;GetClientRect(window,&rect);int w=MulDiv(rect.right,96,dpi),visible=MulDiv(rect.bottom,96,dpi),h=std::max(650,visible);
    scroll_range=std::max(0,h-visible);scroll_offset=std::clamp(scroll_offset,0,scroll_range);
    SCROLLINFO scrolling{sizeof(scrolling),SIF_RANGE|SIF_PAGE|SIF_POS,0,h-1,(UINT)std::max(1,visible),scroll_offset,0};SetScrollInfo(window,SB_VERT,&scrolling,TRUE);
    GetClientRect(window,&rect);w=MulDiv(rect.right,96,dpi);
    SetWindowTextW(field(L"pages").title,operation()==Operation::Delete?tr(L"删除页码（必填）"):operation()==Operation::Split?tr(L"分组（空为逐页）"):tr(L"页码（空为全部）"));
    int listheight=std::clamp(h-650,136,280),listbottom=36+listheight;
    move(controls[HINT],16,10,w-260,22);move(controls[LANGUAGE],w-236,8,128,24);move(controls[ABOUT],w-96,8,80,24);move(controls[LIST],16,36,w-174,listheight);
    int btn_x=w-146,btn_w=130;
    move(controls[ADD],btn_x,36,btn_w,24);
    move(controls[ADDFOLDER],btn_x,62,btn_w,24);
    move(field(L"recursive").edit,btn_x,88,btn_w,22);
    move(controls[REMOVE],btn_x,112,62,24);
    move(controls[CLEAR],btn_x+68,112,62,24);
    move(controls[UP],btn_x,138,62,24);
    move(controls[DOWN],btn_x+68,138,62,24);
    int tab_top=listbottom+8,tab_w=(w-32)/7-8;
    SendMessageW(controls[TAB],TCM_SETITEMSIZE,0,MAKELPARAM(unit(tab_w),unit(24)));
    move(controls[TAB],16,tab_top,w-32,56);
    int top=tab_top+62,index=0,colwidth=(w-48)/2;
    for(auto& f:fields){
        if(f.key==L"overwrite"||f.key==L"signed"||f.key==L"recursive"){ShowWindow(f.edit,SW_SHOW);continue;}
        bool show=(f.mask&mask(operation()))!=0;ShowWindow(f.edit,show?SW_SHOW:SW_HIDE);if(f.title)ShowWindow(f.title,show?SW_SHOW:SW_HIDE);
        if(show){int x=16+(index%2)*(colwidth+16),y=top+(index/2)*28;
            if(f.kind==1)move(f.edit,x,y,colwidth,24);
            else {move(f.title,x,y+3,125,22);move(f.edit,x+128,y,colwidth-128,f.kind==2?240:24);}++index;}}
    bool strict=(field(L"strict").mask&mask(operation()))&&checked(L"strict");
    if(!strict&&operation()==Operation::Cut)SendMessageW(field(L"half").edit,CB_SETCURSEL,0,0);
    EnableWindow(field(L"half").edit,!busy&&strict);
    EnableWindow(field(L"preserve").edit,!busy&&!strict);
    if(operation()==Operation::Cut){
        auto h=field(L"cutorder").edit;int order=std::max(0,selected(L"cutorder"));bool horizontal=selected(L"cutaxis")==1;
        SendMessageW(h,CB_RESETCONTENT,0,0);
        SendMessageW(h,CB_ADDSTRING,0,(LPARAM)tr(horizontal?L"上页在前":L"左页在前"));
        SendMessageW(h,CB_ADDSTRING,0,(LPARAM)tr(horizontal?L"下页在前":L"右页在前"));
        SendMessageW(h,CB_SETCURSEL,order,0);
        auto half=field(L"half").edit;
        int choice=std::max(0,selected(L"half"));
        auto first=tr(horizontal?L"仅上半页（仅选中页）":L"仅左半页（仅选中页）");
        auto second=tr(horizontal?L"仅下半页（仅选中页）":L"仅右半页（仅选中页）");
        if(order)std::swap(first,second);
        SendMessageW(half,CB_RESETCONTENT,0,0);
        for(auto label:{tr(L"两半均保留"),first,second})SendMessageW(half,CB_ADDSTRING,0,(LPARAM)label);
        SendMessageW(half,CB_SETCURSEL,choice,0);
    }
    int max_rows=(index+1)/2,y=top+max_rows*28+6;
    bool pdf=operation()!=Operation::Images,selection=(field(L"pages").mask&mask(operation()))!=0;
    ShowWindow(controls[10000],pdf?SW_SHOW:SW_HIDE);ShowWindow(controls[PASSWORD],pdf?SW_SHOW:SW_HIDE);
    ShowWindow(controls[10001],selection?SW_SHOW:SW_HIDE);
    SetWindowTextW(controls[10001],operation()==Operation::Split?tr(L"分组：1-3;4-6；留空逐页拆分（实际页序）"):tr(L"页码：1-3,5；奇偶筛选按实际页序"));
    if(pdf){move(controls[10000],16,y+3,70,22);move(controls[PASSWORD],90,y,180,24);if(selection)move(controls[10001],280,y+3,w-296,22);y+=28;}
    move(controls[10002],16,y+3,70,22);move(controls[OUTPUT],90,y,w-90-16-95-8,24);move(controls[BROWSE],w-16-95,y,95,24);y+=28;
    move(controls[PREVIEW],16,y+3,w-32,22);y+=28;
    move(field(L"overwrite").edit,16,y,240,24);ShowWindow(field(L"signed").edit,pdf?SW_SHOW:SW_HIDE);if(pdf)move(field(L"signed").edit,265,y,w-281,24);y+=28;
    move(controls[RUN],16,y,120,30);move(controls[CANCEL],146,y,100,30);move(controls[OPENOUTPUT],256,y,120,30);move(controls[BAR],388,y+3,w-404,24);y+=36;
    move(controls[LOG],16,y,w-32,std::max(40,h-y-10));
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
}
Options options(){
    Options o;o.operation=operation();o.inputs=inputs();o.batch_output=true;o.recursive=checked(L"recursive");
    read_output(o);
    o.password=secret(text(controls[PASSWORD]));
    unsigned selection=mask(Operation::Extract)|mask(Operation::Split)|mask(Operation::Delete)|mask(Operation::Rotate)|mask(Operation::Numbers)|mask(Operation::Watermark)|mask(Operation::Cut);
    if(mask(o.operation)&selection){o.pages=get(L"pages");o.parity=(Parity)selected(L"parity");}
    else {o.pages.clear();o.parity=Parity::All;}
    if(o.operation==Operation::Rotate)o.angle=90*(selected(L"angle")+1);
    if(o.operation==Operation::Nup)o.nup=selected(L"nup")==0?2:4;
    if(o.operation==Operation::Booklet||o.operation==Operation::Nup||o.operation==Operation::Images){o.landscape=selected(L"paper")==0;o.margin_mm=number(get(L"margin"));}
    if(o.operation==Operation::Cut){o.cut_horizontal=selected(L"cutaxis")==1;o.cut_reverse=selected(L"cutorder")==1;}
    o.strict_crop=(field(L"strict").mask&mask(o.operation))&&checked(L"strict");
    if(o.strict_crop&&o.operation==Operation::Cut){
        o.cut_half=selected(L"half");
        if(o.cut_half<0)throw std::runtime_error(tr("界面参数不存在"));
    }
    o.lines=checked(L"lines");o.enlarge=checked(L"enlarge");
    o.filename_bookmarks=checked(L"filenames");o.preserve_bookmarks=checked(L"preserve");
    if(o.operation==Operation::Numbers){o.first_page=integer(get(L"firstpage"));o.first_number=integer(get(L"firstnumber"));
        o.right=checked(L"right");o.number_format=get(L"format");o.font_size=number(get(L"numberfont"));}
    if(o.operation==Operation::Watermark){
        o.text=get(L"text");o.font_size=number(get(L"font"));o.opacity=number(get(L"opacity"));o.text_angle=number(get(L"tilt"));
        o.color=parse_color(get(L"color"));
        const wchar_t* positions[]={L"center",L"bottom-center",L"bottom-right",L"top-left",L"top-right"};o.position=positions[std::max(0,selected(L"position"))];
    }
    o.image_original_size=checked(L"original");o.overwrite=checked(L"overwrite");o.allow_signed=checked(L"signed");return o;
}
void set_busy(bool value){busy=value;for(HWND h:widgets)EnableWindow(h,!value);EnableWindow(controls[CANCEL],value);EnableWindow(controls[LOG],TRUE);EnableWindow(controls[BAR],TRUE);EnableWindow(controls[ABOUT],TRUE);EnableWindow(controls[LANGUAGE],TRUE);if(!value){layout();update_output_preview(false);}}
void start(){
    try{
        auto ins=inputs();if(ins.empty())throw std::runtime_error(tr("请先添加文件"));
        Options o=options();
        if(o.allow_signed&&MessageBoxW(window,tr(L"处理后数字签名将失效。是否继续？"),tr(L"数字签名"),MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        if(o.overwrite&&MessageBoxW(window,tr(L"是否覆盖已有输出文件？"),tr(L"覆盖输出"),MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        if(o.strict_crop){
            std::wstring prompt;
            if(o.operation==Operation::Cut)
                prompt=std::wstring(tr(L"导出范围"))+L"  "+get(L"half")+L"\n\n";
            prompt+=tr(L"严格裁剪将移除书签和文档附加信息，遇到不支持的内容将拒绝输出。两半导出到同一文件时均可读取。是否继续？");
            if(MessageBoxW(window,prompt.c_str(),tr(L"确认输出"),MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
        }
        if(!o.strict_crop&&(o.operation==Operation::Cut||o.operation==Operation::Booklet||o.operation==Operation::Nup)&&
           MessageBoxW(window,tr(L"裁剪只改变显示和打印范围，文件仍可能包含隐藏内容。请勿用于脱敏。"),
                       tr(L"确认输出"),MB_OKCANCEL|MB_ICONWARNING)!=IDOK)return;
        o.confirm_plaintext=[](){return SendMessageW(window,CONFIRM_PLAINTEXT,0,0)==IDYES;};
        adding=false;begin_task();SetWindowTextW(controls[LOG],tr(L"处理中…"));SetWindowTextW(controls[PASSWORD],L"");
        worker=std::thread([o=std::move(o)]() mutable {
            Result r;
            try{r=execute(o,cancelled,[](int done,int total,const std::wstring& message){
                std::lock_guard lock(task_mutex);task_progress.emplace(total?done*100/total:0,message);
            });}catch(const std::exception& e){r.failed=1;r.errors.push_back(utf8_to_wide(e.what()));}
            o.password.reset();
            publish_result(std::move(r));
        });
    }catch(const std::exception& e){KillTimer(window,TASK_TIMER);if(busy&&!worker.joinable())set_busy(false);MessageBoxW(window,utf8_to_wide(e.what()).c_str(),tr(L"参数错误"),MB_OK|MB_ICONERROR);}
}
void show_about(HWND owner){
    std::wstring title=std::wstring(tr(L"关于 "))+APP_WIDE(APP_NAME);
    std::wstring content=std::wstring(tr(L"轻巧的离线 PDF 工具，支持 Windows 10 / 11。"))+L"\n"+
        tr(L"提供 13 项 PDF 工具，支持批量处理。")+L"\n\n"+tr(L"主页：")+L"<a href=\"" APP_HOMEPAGE L"\">github.com/mings365/TinyPDFToolkit</a>";
    std::wstring footer=std::wstring(tr(L"页码和水印以图形添加，不可复制或搜索。"))+L"\n"+tr(L"第三方许可：")+L"\"" APP_WIDE(APP_FILE_NAME) L"\" --licenses";
    TASKDIALOGCONFIG dialog{sizeof(dialog)};dialog.hwndParent=owner;dialog.hInstance=GetModuleHandleW(nullptr);
    dialog.dwFlags=TDF_ENABLE_HYPERLINKS|TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
    dialog.dwCommonButtons=0;
    TASKDIALOG_BUTTON ok{IDOK,tr(L"确定")};dialog.cButtons=1;dialog.pButtons=&ok;dialog.nDefaultButton=IDOK;
    dialog.pszWindowTitle=title.c_str();dialog.pszMainIcon=MAKEINTRESOURCEW(1);dialog.pszMainInstruction=APP_TITLE;
    dialog.pszContent=content.c_str();dialog.pszFooter=footer.c_str();
    dialog.pfCallback=[](HWND h,UINT event,WPARAM,LPARAM,LONG_PTR)->HRESULT{
        if(event==TDN_HYPERLINK_CLICKED&&(INT_PTR)ShellExecuteW(h,L"open",APP_HOMEPAGE,nullptr,nullptr,SW_SHOWNORMAL)<=32)
            MessageBoxW(h,tr(L"无法打开浏览器，请访问 github.com/mings365/TinyPDFToolkit。"),tr(L"打开主页"),MB_OK|MB_ICONERROR);
        return S_OK;
    };
    if(FAILED(TaskDialogIndirect(&dialog,nullptr,nullptr,nullptr)))
        MessageBoxW(owner,APP_TITLE L"\n\n" APP_HOMEPAGE,title.c_str(),MB_OK|MB_ICONINFORMATION);
}
void create_ui(){
    refresh_font();
    control(HINT,L"STATIC",tr(L"添加文件或文件夹，也可直接拖入。"),0);
    control(ABOUT,L"BUTTON",tr(L"关于"),WS_TABSTOP);
    control(LANGUAGE,L"BUTTON",L"Languages",WS_TABSTOP);
    control(LIST,L"LISTBOX",L"",WS_TABSTOP|WS_VSCROLL|WS_HSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|LBS_EXTENDEDSEL);
    SetWindowSubclass(controls[LIST],file_list_procedure,1,0);
    control(ADD,L"BUTTON",tr(L"添加文件…"),WS_TABSTOP);control(ADDFOLDER,L"BUTTON",tr(L"添加文件夹…"),WS_TABSTOP);
    control(REMOVE,L"BUTTON",tr(L"移除选中"),WS_TABSTOP);control(CLEAR,L"BUTTON",tr(L"清空列表"),WS_TABSTOP);
    control(UP,L"BUTTON",tr(L"上移 ↑"),WS_TABSTOP);control(DOWN,L"BUTTON",tr(L"下移 ↓"),WS_TABSTOP);
    HWND tab=control(TAB,WC_TABCONTROLW,L"",WS_TABSTOP|TCS_MULTILINE|TCS_BUTTONS|TCS_FLATBUTTONS|TCS_FIXEDWIDTH);
    TCITEMW tie{};tie.mask=TCIF_TEXT;for(int i=0;i<operation_count;++i){tie.pszText=(LPWSTR)tr(operations[i]);TabCtrl_InsertItem(tab,i,&tie);}TabCtrl_SetCurSel(tab,0);
    unsigned selection=mask(Operation::Extract)|mask(Operation::Split)|mask(Operation::Delete)|mask(Operation::Rotate)|mask(Operation::Numbers)|mask(Operation::Watermark)|mask(Operation::Cut);
    unsigned impose=mask(Operation::Booklet)|mask(Operation::Nup),paper=impose|mask(Operation::Images),nums=mask(Operation::Numbers),wm=mask(Operation::Watermark);
    add_field(L"pages",tr(L"页码（空为全部）"),L"",0,selection);add_field(L"parity",tr(L"奇偶页"),L"",2,selection,{tr(L"全部页面"),tr(L"仅奇数页"),tr(L"仅偶数页")});
    add_field(L"strict",tr(L"严格裁剪（移除界外内容）"),L"0",1,mask(Operation::Cut)|mask(Operation::Booklet)|mask(Operation::Nup));
    add_field(L"half",tr(L"导出范围"),L"",2,mask(Operation::Cut),{tr(L"两半均保留"),tr(L"仅第一半（仅选中页）"),tr(L"仅第二半（仅选中页）")});
    add_field(L"cutaxis",tr(L"切分方向"),L"",2,mask(Operation::Cut),{tr(L"纵向：左右两页"),tr(L"横向：上下两页")});
    add_field(L"cutorder",tr(L"输出顺序"),L"",2,mask(Operation::Cut),{tr(L"左 / 上在前"),tr(L"右 / 下在前")});
    add_field(L"angle",tr(L"顺时针旋转"),L"",2,mask(Operation::Rotate),{L"90°",L"180°",L"270°"});
    add_field(L"nup",tr(L"每页布局"),L"",2,mask(Operation::Nup),{tr(L"2 合 1"),tr(L"4 合 1")});
    add_field(L"paper",tr(L"A4 纸张方向"),L"",2,paper,{tr(L"横向"),tr(L"纵向")});add_field(L"margin",tr(L"页边距（毫米）"),L"0",0,paper);
    add_field(L"lines",tr(L"添加分隔线"),L"0",1,impose);add_field(L"enlarge",tr(L"允许放大"),L"1",1,paper);
    add_field(L"filenames",tr(L"文件名作为一级书签"),L"1",1,mask(Operation::Merge));
    add_field(L"preserve",tr(L"保留原书签"),L"1",1,mask(Operation::Merge)|mask(Operation::Extract)|mask(Operation::Split)|mask(Operation::Delete)|mask(Operation::Reverse)|mask(Operation::Cut)|impose);
    add_field(L"firstpage",tr(L"起始页"),L"1",0,nums);add_field(L"firstnumber",tr(L"起始编号"),L"1",0,nums);
    add_field(L"right",tr(L"页码底部靠右"),L"0",1,nums);
    add_field(L"format",tr(L"格式 {n} / {total}"),L"{n} / {total}",0,nums);add_field(L"numberfont",tr(L"页码字号（pt）"),L"9",0,nums);
    add_field(L"text",tr(L"水印文字"),tr(L"仅供办理业务使用"),0,wm);add_field(L"font",tr(L"水印字号（pt）"),L"36",0,wm);
    add_field(L"opacity",tr(L"不透明度（0–1）"),L"0.28",0,wm);add_field(L"tilt",tr(L"水印角度（度）"),L"-45",0,wm);
    add_field(L"color",tr(L"颜色（RGB）"),L"999999",0,wm);add_field(L"position",tr(L"水印位置"),L"",2,wm,{tr(L"居中"),tr(L"底部居中"),tr(L"底部靠右"),tr(L"顶部靠左"),tr(L"顶部靠右")});
    add_field(L"original",tr(L"按图片原尺寸"),L"0",1,mask(Operation::Images));
    add_field(L"recursive",tr(L"包含子文件夹"),L"0",1,0);
    add_field(L"overwrite",tr(L"覆盖已有输出文件"),L"0",1,0);add_field(L"signed",tr(L"处理已签名文件（签名将失效）"),L"0",1,0);
    control(10000,L"STATIC",tr(L"已知密码"),0);control(PASSWORD,L"EDIT",L"",WS_TABSTOP|ES_PASSWORD|ES_AUTOHSCROLL);SendMessageW(controls[PASSWORD],EM_SETLIMITTEXT,1024,0);
    control(10001,L"STATIC",L"",SS_ENDELLIPSIS);
    control(10002,L"STATIC",tr(L"输出文件"),0);control(OUTPUT,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL);control(BROWSE,L"BUTTON",tr(L"另存为…"),WS_TABSTOP);
    SendMessageW(controls[OUTPUT],EM_SETLIMITTEXT,32767,0);
    control(PREVIEW,L"STATIC",L"",SS_PATHELLIPSIS);
    control(RUN,L"BUTTON",tr(L"开始处理"),WS_TABSTOP|BS_DEFPUSHBUTTON);control(CANCEL,L"BUTTON",tr(L"取消任务"),WS_TABSTOP);EnableWindow(controls[CANCEL],FALSE);
    control(OPENOUTPUT,L"BUTTON",tr(L"打开输出位置"),WS_TABSTOP);
    control(BAR,PROGRESS_CLASSW,L"",0);control(LOG,L"EDIT",tr(L"就绪。"),WS_TABSTOP|ES_MULTILINE|ES_READONLY|WS_VSCROLL|ES_AUTOVSCROLL);
    ShowWindow(field(L"recursive").edit,SW_SHOW);ShowWindow(field(L"overwrite").edit,SW_SHOW);ShowWindow(field(L"signed").edit,SW_SHOW);layout();update_output_preview();
}
std::optional<Result> displayed_result;
bool displayed_adding=false;
std::wstring message_text(const std::wstring& message){
    if(message.starts_with(L"页面选择：删除 ")||message.starts_with(L"Selection: delete ")){
        std::wstring output=message;
        for(auto token:{L"页面选择：删除 ",L" 页，保留 ",L" 页。"}){
            const wchar_t* opposite=nullptr;for(auto& entry:translations)if(!wcscmp(token,entry.zh)){opposite=entry.en;break;}
            auto from=english()?token:opposite;if(!from)continue;
            auto pos=output.find(from);if(pos!=output.npos)output.replace(pos,wcslen(from),tr(token));
        }
        return output;
    }
    for(auto& entry:translations)if(message==entry.zh||message==entry.en)return tr(message.c_str());
    auto separator=message.find(L"：");if(separator!=message.npos)return message.substr(0,separator)+L": "+message_text(message.substr(separator+1));
    return message;
}
void render_result(){
    if(!displayed_result)return;
    auto& result=*displayed_result;
    std::wstring log=std::wstring(result.cancelled?tr(L"任务已取消。"):displayed_adding?tr(L"添加完成。"):tr(L"处理完成。"))+tr(L"成功 ")+std::to_wstring(result.succeeded)+tr(L"，失败 ")+std::to_wstring(result.failed)+L".\r\n";
    for(auto& path:result.outputs)log+=std::wstring(tr(L"输出："))+path+L"\r\n";
    for(const auto& item:result.diagnostics)
        log+=std::wstring(tr(L"提示："))+item.input+L": "+tr(item.message.c_str())+L"\r\n";
    for(const auto& value:result.warnings){
        if(std::none_of(result.diagnostics.begin(),result.diagnostics.end(),
                        [&](const Diagnostic& d){return d.message==value;}))
            log+=std::wstring(tr(L"提示："))+message_text(value)+L"\r\n";
    }
    for(auto& value:result.errors)log+=std::wstring(tr(L"错误："))+message_text(value)+L"\r\n";
    SetWindowTextW(controls[LOG],log.c_str());
}
void apply_language(){
    for(auto& [h,label]:captions)SetWindowTextW(h,tr(label.c_str()));
    TCITEMW item{};item.mask=TCIF_TEXT;
    for(int i=0;i<operation_count;++i){item.pszText=(LPWSTR)tr(operations[i]);TabCtrl_SetItem(controls[TAB],i,&item);}
    for(auto& field:fields)if(field.kind==2){
        int selected=(int)SendMessageW(field.edit,CB_GETCURSEL,0,0);SendMessageW(field.edit,CB_RESETCONTENT,0,0);
        for(auto& value:field.choices)SendMessageW(field.edit,CB_ADDSTRING,0,(LPARAM)tr(value.c_str()));
        SendMessageW(field.edit,CB_SETCURSEL,selected,0);
    }
    layout();update_output_preview(false);render_result();
    if(busy)SetWindowTextW(controls[LOG],tr(L"处理中…"));
}
LRESULT CALLBACK procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CREATE:window=h;dpi=window_dpi(h);create_ui();return 0;
    case WM_SIZE:if(!fields.empty())layout();return 0;
    case WM_VSCROLL:{SCROLLINFO si{sizeof(si),SIF_ALL};GetScrollInfo(h,SB_VERT,&si);int pos=scroll_offset;
        switch(LOWORD(wp)){case SB_LINEUP:pos-=28;break;case SB_LINEDOWN:pos+=28;break;case SB_PAGEUP:pos-=(int)si.nPage;break;case SB_PAGEDOWN:pos+=(int)si.nPage;break;case SB_THUMBTRACK:pos=si.nTrackPos;break;case SB_TOP:pos=0;break;case SB_BOTTOM:pos=scroll_range;break;}
        scroll_offset=std::clamp(pos,0,scroll_range);layout();InvalidateRect(h,nullptr,TRUE);return 0;}
    case WM_MOUSEWHEEL:scroll_offset=std::clamp(scroll_offset-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA*56,0,scroll_range);layout();InvalidateRect(h,nullptr,TRUE);return 0;
    case WM_HELP:
    case WM_KEYDOWN:if(msg==WM_HELP||wp==VK_F1){show_about(h);return 0;}break;
    case WM_GETMINMAXINFO:{auto p=(MINMAXINFO*)lp;MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&monitor);
        p->ptMinTrackSize={std::min(unit(800),(int)(monitor.rcWork.right-monitor.rcWork.left)),std::min(unit(400),(int)(monitor.rcWork.bottom-monitor.rcWork.top))};return 0;}
    case WM_DPICHANGED:{dpi=HIWORD(wp);refresh_font();update_list_extent();auto r=(RECT*)lp;SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);layout();return 0;}
    case WM_DROPFILES:{
        auto drop=(HDROP)wp;
        if(!busy){
            UINT n=DragQueryFileW(drop,0xffffffff,nullptr,0);
            std::vector<std::wstring> paths;
            for(UINT i=0;i<n;++i){
                UINT len=DragQueryFileW(drop,i,nullptr,0);std::wstring path(len+1,0);
                DragQueryFileW(drop,i,path.data(),len+1);path.resize(len);paths.push_back(path);
            }
            add_paths(paths);
        }
        DragFinish(drop);return 0;
    }
    case WM_NOTIFY:{
        NMHDR* nm=(NMHDR*)lp;
        if(nm&&nm->idFrom==TAB&&nm->code==TCN_SELCHANGE){change_tool();layout();update_output_preview();return 0;}
        break;
    }
    case WM_COMMAND:{
        int id=LOWORD(wp);
        if(id==LANGUAGE){
            HMENU menu=CreatePopupMenu();if(!menu)return 0;
            AppendMenuW(menu,MF_STRING,1,L"跟随系统 / System");AppendMenuW(menu,MF_STRING,2,L"简体中文");AppendMenuW(menu,MF_STRING,3,L"English");
            CheckMenuRadioItem(menu,1,3,language.load()+1,MF_BYCOMMAND);
            RECT rect;GetWindowRect(controls[LANGUAGE],&rect);
            UINT choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTALIGN,rect.right,rect.bottom,0,h,nullptr);DestroyMenu(menu);
            if(choice>=1&&choice<=3){
                language=(int)choice-1;apply_language();
                if(!save_language())MessageBoxW(h,english()?L"Language changed, but the preference could not be saved.":L"语言已切换，但无法保存偏好设置。",tr(L"参数错误"),MB_OK|MB_ICONWARNING);
            }
            return 0;
        }
        if(id==ABOUT){show_about(h);return 0;}if(id==CANCEL){cancelled=true;SetWindowTextW(controls[CANCEL],tr(L"正在取消…"));EnableWindow(controls[CANCEL],FALSE);return 0;}if(busy)return 0;
        if(id==OPENOUTPUT&&!last_output.empty()){
            auto folder=std::filesystem::path(last_output).parent_path().wstring();
            if((INT_PTR)ShellExecuteW(h,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL)<=32)MessageBoxW(h,tr(L"无法打开输出文件夹，请检查输出路径。"),tr(L"打开输出位置"),MB_OK|MB_ICONERROR);
        }else if(id==ADD)add_files();else if(id==ADDFOLDER)add_folder();else if(id==BROWSE)browse();
        else if(id==LIST&&HIWORD(wp)==LBN_SELCHANGE)update_file_actions();
        else if(id==CLEAR){SendMessageW(controls[LIST],LB_RESETCONTENT,0,0);update_list_extent();update_output_preview();}
        else if(id==REMOVE){auto selected=selected_files();for(auto i=selected.rbegin();i!=selected.rend();++i)SendMessageW(controls[LIST],LB_DELETESTRING,*i,0);
            update_list_extent();update_output_preview();}
        else if(id==UP||id==DOWN){
            auto all=inputs();auto selected=selected_files();std::vector<bool> chosen(all.size());for(int i:selected)chosen[i]=true;
            if(id==UP){for(int i=1;i<(int)all.size();++i)if(chosen[i]&&!chosen[i-1]){std::swap(all[i],all[i-1]);chosen[i]=false;chosen[i-1]=true;}}
            else {for(int i=(int)all.size()-2;i>=0;--i)if(chosen[i]&&!chosen[i+1]){std::swap(all[i],all[i+1]);chosen[i]=false;chosen[i+1]=true;}}
            auto top=SendMessageW(controls[LIST],LB_GETTOPINDEX,0,0);SendMessageW(controls[LIST],LB_RESETCONTENT,0,0);
            for(int i=0;i<(int)all.size();++i){SendMessageW(controls[LIST],LB_ADDSTRING,0,(LPARAM)all[i].c_str());if(chosen[i])SendMessageW(controls[LIST],LB_SETSEL,TRUE,i);}
            SendMessageW(controls[LIST],LB_SETTOPINDEX,top,0);update_output_preview();
        }
        else if(field_event(L"strict",lp)&&HIWORD(wp)==BN_CLICKED)layout();
        else if((field_event(L"cutaxis",lp)||field_event(L"cutorder",lp))&&HIWORD(wp)==CBN_SELCHANGE)layout();
        else if(id==RUN)start();
        else if(((id==OUTPUT||field_event(L"pages",lp))&&HIWORD(wp)==EN_CHANGE)||(field_event(L"parity",lp)&&HIWORD(wp)==CBN_SELCHANGE)){update_output_preview(false);}
        return 0;
    }
    case CONFIRM_PLAINTEXT:
        if(closing||cancelled)return IDNO;
        return MessageBoxW(h,tr(L"此任务包含加密文件，生成的新 PDF 将没有密码保护。是否继续？"),
                           tr(L"确认输出"),MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2);
    case WM_TIMER:{
        if(wp!=TASK_TIMER)break;
        std::optional<std::pair<int,std::wstring>> progress;std::optional<Result> result;std::vector<std::wstring> paths;
        {std::lock_guard lock(task_mutex);progress.swap(task_progress);result.swap(task_result);if(result)paths.swap(added_paths);}
        if(progress){SendMessageW(controls[BAR],PBM_SETPOS,progress->first,0);SetWindowTextW(controls[HINT],progress->second.c_str());}
        if(result){KillTimer(h,TASK_TIMER);if(adding&&!closing&&!result->cancelled){append_paths(paths);}SendMessageW(h,DONE,0,(LPARAM)new Result(std::move(*result)));}
        return 0;
    }
    case DONE:{std::unique_ptr<Result> result((Result*)lp);if(worker.joinable())worker.join();if(!result->outputs.empty())last_output=result->outputs.front();set_busy(false);SetWindowTextW(controls[CANCEL],tr(L"取消任务"));
        displayed_result=*result;displayed_adding=adding;adding=false;update_output_preview();render_result();if(closing)DestroyWindow(h);return 0;}
    case WM_CLOSE:if(busy){closing=true;cancelled=true;SetWindowTextW(controls[HINT],tr(L"正在取消，请稍候…"));}else DestroyWindow(h);return 0;
    case WM_DESTROY:KillTimer(h,TASK_TIMER);if(font)DeleteObject(font);PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
int run(HINSTANCE instance){
    auto awareness=std::bit_cast<BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT)>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetProcessDpiAwarenessContext"));
    if(awareness)awareness(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);else SetProcessDPIAware();
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX common{sizeof(common),ICC_PROGRESS_CLASS|ICC_TAB_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&common);
    WNDCLASSEXW wc{sizeof(wc)};wc.hInstance=instance;wc.lpfnWndProc=procedure;wc.lpszClassName=L"PDFToolkitNativeCpp";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);wc.hIcon=(HICON)LoadImageW(instance,MAKEINTRESOURCEW(1),IMAGE_ICON,GetSystemMetrics(SM_CXICON),GetSystemMetrics(SM_CYICON),LR_SHARED);wc.hIconSm=(HICON)LoadImageW(instance,MAKEINTRESOURCEW(1),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED);RegisterClassExW(&wc);
    RECT area;SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);int w=std::min(1060,(int)(area.right-area.left)),h=std::min(850,(int)(area.bottom-area.top));
    HWND hwnd=CreateWindowExW(WS_EX_ACCEPTFILES,wc.lpszClassName,APP_TITLE,WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,w,h,nullptr,nullptr,instance,nullptr);
    if(!hwnd){CoUninitialize();return 1;}
    MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
    SetWindowPos(hwnd,nullptr,monitor.rcWork.left,monitor.rcWork.top,std::min(unit(1060),(int)(monitor.rcWork.right-monitor.rcWork.left)),std::min(unit(850),(int)(monitor.rcWork.bottom-monitor.rcWork.top)),SWP_NOZORDER|SWP_NOACTIVATE);
    ShowWindow(hwnd,SW_SHOWMAXIMIZED);UpdateWindow(hwnd);
    MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){if(!IsDialogMessageW(hwnd,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
    if(worker.joinable())worker.join();
    CoUninitialize();return 0;
}
}
