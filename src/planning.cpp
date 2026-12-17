#define NOMINMAX
#include "toolkit.h"
#include "language.h"
#include <filesystem>
#include <algorithm>
#include <stdexcept>

namespace toolkit {
namespace fs=std::filesystem;
unsigned parse_color(const std::wstring& value){
    if(value.size()!=6||value.find_first_not_of(L"0123456789abcdefABCDEF")!=value.npos)
        throw std::runtime_error(tr("颜色应为六位 RGB 十六进制数"));
    return std::stoul(value,nullptr,16);
}

static std::wstring replace_all(std::wstring text,const std::wstring& token,const std::wstring& value){
    for(size_t pos=0;(pos=text.find(token,pos))!=text.npos;pos+=value.size())
        text.replace(pos,token.size(),value);
    return text;
}

std::wstring output_filename(std::wstring pattern,const std::wstring& input){
    if(pattern.empty())pattern=L"{name}_output.pdf";
    if(pattern.find_first_of(L"<>:\"/\\|?*\r\n")!=pattern.npos||pattern.back()==L'.'||pattern.back()==L' ')
        throw std::runtime_error(tr("输出文件名不能包含路径或 Windows 非法字符"));
    if(replace_all(pattern,L"{name}",L"").find_first_of(L"{}")!=pattern.npos)throw std::runtime_error(tr("文件名只支持 {name} 占位符"));
    auto name=replace_all(pattern,L"{name}",fs::path(input).stem().wstring());
    auto extension=fs::path(pattern).extension();
    if(!extension.empty()&&_wcsicmp(extension.c_str(),L".pdf")!=0&&
       extension.wstring().find(L"{name}")==std::wstring::npos)
        throw std::runtime_error(tr("输出文件必须使用 .pdf 扩展名"));
    if(_wcsicmp(fs::path(name).extension().c_str(),L".pdf")!=0)name+=L".pdf";
    return name;
}
std::wstring default_output(const std::vector<std::wstring>& inputs,Operation op){
    if(inputs.empty())return {};
    auto source=fs::path(inputs[0]);bool aggregate=op==Operation::Merge||op==Operation::Images;
    bool batch=inputs.size()>1;
    auto dir=source.parent_path();if(batch)dir/=L"output";
    if(!aggregate&&inputs.size()>1){bool same=std::all_of(inputs.begin(),inputs.end(),[&](const auto& p){return _wcsicmp(fs::path(p).parent_path().c_str(),source.parent_path().c_str())==0;});
        if(!same)dir=fs::path(L"{dir}")/(batch?L"output":L"");
    }
    return (dir/((aggregate||inputs.size()==1)?output_filename(L"",inputs[0]):L"{name}_output.pdf")).wstring();
}

std::wstring planned_output(const Options& o,const std::wstring& input,bool multiple){
    fs::path directory=fs::path(input).parent_path();
    if(o.output.empty()){
        if(multiple)directory/=L"output";
    }else if(o.output==L"{dir}"||o.output.starts_with(L"{dir}\\")||o.output.starts_with(L"{dir}/")){
        if(o.output.size()>6)directory/=o.output.substr(6);
    }else directory=fs::absolute(o.output);
    return (directory/output_filename(o.output_name,input)).wstring();
}

std::wstring split_filename(const std::wstring& stem,bool grouped,size_t index){
    return stem+(grouped?L"_part_":L"_page_")+std::to_wstring(index)+L".pdf";
}
}
