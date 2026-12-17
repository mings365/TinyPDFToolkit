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
using namespace toolkit::ui;
namespace {
const wchar_t* names[]={L"decrypt",L"merge",L"extract",L"split",L"delete",L"rotate",L"reverse",L"booklet",L"nup",L"numbers",L"watermark",L"images",L"cut"};
static_assert(std::size(names)==operation_count);
std::string json_string(const std::wstring& s){
    auto u=wide_to_utf8(s);std::string out="\"";
    for(unsigned char c:u){if(c=='"'||c=='\\'){out+='\\';out+=(char)c;}
        else if(c<32){const char* hex="0123456789abcdef";out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=(char)c;}
    return out+'"';
}
std::string json_array(const std::vector<std::wstring>& v){std::string s="[";for(auto& x:v){if(s.size()>1)s+=',';s+=json_string(x);}return s+"]";}
void print_result(const Result& r){
    std::string s="{\"succeeded\":"+std::to_string(r.succeeded)+",\"failed\":"+std::to_string(r.failed)+",\"cancelled\":"+(r.cancelled?"true":"false")+",\"outputs\":"+json_array(r.outputs)+",\"warnings\":"+json_array(r.warnings)+",\"errors\":"+json_array(r.errors);
    s+=",\"output_encrypted\":[";
    for(size_t i=0;i<r.output_encrypted.size();++i){
        if(i)s+=',';
        s+=r.output_encrypted[i]?"true":"false";
    }
    s+="],\"diagnostics\":[";
    for(size_t i=0;i<r.diagnostics.size();++i){
        const auto& item=r.diagnostics[i];
        if(i)s+=',';
        s+="{\"code\":"+json_string(item.code)+",\"input\":"+json_string(item.input)+
           ",\"message\":"+json_string(item.message)+"}";
    }
    s+="]}\n";
    DWORD wrote;HANDLE out=GetStdHandle(STD_OUTPUT_HANDLE);
    if(out&&out!=INVALID_HANDLE_VALUE)WriteFile(out,s.data(),(DWORD)s.size(),&wrote,nullptr);
}
int cli(int argc,wchar_t** argv){
    Result result;
    try {
        Options o;bool specified=false,font_specified=false,mode_set=false,half_set=false;int cancel_after=-1;
        for(int i=1;i<argc;++i){std::wstring a=argv[i];auto value=[&](){if(i+1>=argc)throw std::runtime_error(tr("参数缺少值"));return std::wstring(argv[++i]);};
            if(a==L"--cli")continue;
            else if(a==L"--language"){auto v=value();if(v!=L"zh"&&v!=L"en"&&v!=L"system")throw std::runtime_error("Invalid language: use zh, en, or system");}
            else if(a==L"--operation"){auto v=value();bool found=false;for(int j=0;j<operation_count;++j)if(v==names[j]){o.operation=(Operation)j;specified=true;found=true;}if(!found)throw std::runtime_error(tr("未知操作"));}
            else if(a==L"--input")o.inputs.push_back(value());
            else if(a==L"--output")o.output=value();
            else if(a==L"--batch-output")o.batch_output=true;
            else if(a==L"--output-name")o.output_name=value();
            else if(a==L"--recursive")o.recursive=true;
            else if(a==L"--pages")o.pages=value();
            else if(a==L"--parity"){auto v=value();if(v==L"odd")o.parity=Parity::Odd;else if(v==L"even")o.parity=Parity::Even;else if(v==L"all")o.parity=Parity::All;else throw std::runtime_error(tr("奇偶页参数无效"));}
            else if(a==L"--angle")o.angle=integer(value());
            else if(a==L"--nup")o.nup=integer(value());
            else if(a==L"--crop-mode"){
                if(mode_set)throw std::runtime_error("Duplicate --crop-mode");
                mode_set=true;
                auto mode=value();
                if(mode!=L"strict"&&mode!=L"visual")throw std::runtime_error("--crop-mode visual|strict");
                o.strict_crop=mode==L"strict";
            }else if(a==L"--cut-half"){
                if(half_set)throw std::runtime_error("Duplicate --cut-half");
                half_set=true;
                auto half=value();
                if(half!=L"both"&&half!=L"first"&&half!=L"second")throw std::runtime_error("--cut-half both|first|second");
                o.cut_half=half==L"first"?1:half==L"second"?2:0;
            }
            else if(a==L"--cut-horizontal")o.cut_horizontal=true;
            else if(a==L"--cut-reverse")o.cut_reverse=true;
            else if(a==L"--lines")o.lines=true;
            else if(a==L"--portrait")o.landscape=false;
            else if(a==L"--margin-mm")o.margin_mm=number(value());
            else if(a==L"--no-enlarge")o.enlarge=false;
            else if(a==L"--no-filename-bookmarks")o.filename_bookmarks=false;
            else if(a==L"--no-preserve-bookmarks")o.preserve_bookmarks=false;
            else if(a==L"--first-page")o.first_page=integer(value());
            else if(a==L"--first-number")o.first_number=integer(value());
            else if(a==L"--right")o.right=true;
            else if(a==L"--number-format")o.number_format=value();
            else if(a==L"--text")o.text=value();
            else if(a==L"--font-size"){o.font_size=number(value());font_specified=true;}
            else if(a==L"--opacity")o.opacity=number(value());
            else if(a==L"--text-angle")o.text_angle=number(value());
            else if(a==L"--color")o.color=parse_color(value());
            else if(a==L"--position")o.position=value();
            else if(a==L"--image-original-size")o.image_original_size=true;
            else if(a==L"--overwrite")o.overwrite=true;
            else if(a==L"--allow-signed")o.allow_signed=true;
            else if(a==L"--cancel-after")cancel_after=integer(value());
            else if(a==L"--password-file"){
                std::ifstream in(std::filesystem::path(value()),std::ios::binary);if(!in)throw std::runtime_error(tr("无法打开密码文件"));
                std::string p;
                struct Wipe {std::string& data;~Wipe(){SecureZeroMemory(data.data(),data.size());}} wipe{p};
                p.reserve(4097);char c;while(p.size()<=4096&&in.get(c)&&c!='\n')p+=c;if(p.size()>4096)throw std::runtime_error(tr("密码过长"));if(!p.empty()&&p.back()=='\r')p.pop_back();
                if(p.starts_with("\xef\xbb\xbf"))p.erase(0,3);
                o.password=secret(utf8_to_wide(p));
            }else throw std::runtime_error(tr("未知命令行参数"));
        }
        if(half_set&&o.operation!=Operation::Cut)throw std::runtime_error("--cut-half requires cut");
        if(!specified)throw std::runtime_error(tr("需要 --operation 参数"));
        if(o.output.empty())o.batch_output=true;
        if(o.batch_output&&o.output_name.empty())o.output_name=L"{name}_output.pdf";
        if(o.operation==Operation::Numbers&&!font_specified)o.font_size=9;
        std::atomic_bool cancel{cancel_after==0};int callbacks=0;
        result=execute(o,cancel,[&](int,int,const std::wstring&){if(cancel_after>=0&&++callbacks>=cancel_after)cancel=true;});
        o.password.reset();
    }catch(const std::exception& e){result.failed=1;result.errors.push_back(utf8_to_wide(e.what()));}
    print_result(result);return result.cancelled?3:result.failed?2:0;
}

}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int){
    load_language();
    int argc=0;wchar_t** argv=CommandLineToArgvW(GetCommandLineW(),&argc);bool command=false;
    for(int i=1;i+1<argc;++i)if(wcscmp(argv[i],L"--language")==0){
        std::wstring value=argv[i+1];language=value==L"zh"?1:value==L"en"?2:0;
    }
    if(argc==2&&wcscmp(argv[1],L"--version")==0){
        const char* version=APP_NAME " " APP_VERSION "\n";DWORD written;
        BOOL ok=WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),version,(DWORD)strlen(version),&written,nullptr);
        LocalFree(argv);return ok?0:1;
    }
    if(argc==2&&wcscmp(argv[1],L"--licenses")==0){
        auto resource=FindResourceW(instance,MAKEINTRESOURCEW(100),RT_RCDATA);
        auto loaded=LoadResource(instance,resource);void* data=LockResource(loaded);DWORD written;
        BOOL ok=data&&WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),data,SizeofResource(instance,resource),&written,nullptr);
        LocalFree(argv);return ok?0:1;
    }
    for(int i=1;i<argc;++i)if(wcscmp(argv[i],L"--cli")==0)command=true;
    if(command){int code=cli(argc,argv);LocalFree(argv);return code;}
    if(argc>1){const char* help=APP_NAME " " APP_VERSION "\n\"" APP_FILE_NAME "\" --cli --operation <decrypt|merge|extract|split|delete|rotate|reverse|booklet|nup|numbers|watermark|images|cut> --input <path> [--input <path> ...] [--output <path>] [--batch-output] [--output-name <template>] [--recursive] [--crop-mode visual|strict] [--cut-half both|first|second] [--pages 1-3,5] [--parity all|odd|even] [--angle 90|180|270]\nAll options: README.md. Version: --version. Licenses: --licenses.\n";DWORD wrote;WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),help,(DWORD)strlen(help),&wrote,nullptr);LocalFree(argv);return 0;}LocalFree(argv);
    return toolkit::ui::run(instance);
}
