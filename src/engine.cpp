#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <shlwapi.h>
#include <io.h>
#include <fcntl.h>
#include "toolkit.h"
#include "language.h"
#include "graphics.h"
#include "document.h"
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFOutlineDocumentHelper.hh>
#include <qpdf/QPDFOutlineObjectHelper.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>
#include <qpdf/QPDFMatrix.hh>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <array>
#include <optional>
#include <stdexcept>

namespace toolkit {
using OH=QPDFObjectHandle;
namespace fs=std::filesystem;
std::string wide_to_utf8(const std::wstring& s) {
    if(s.empty())return {};
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),(int)s.size(),nullptr,0,nullptr,nullptr);
    if(!n)throw std::runtime_error(tr("无效的 Unicode 字符串"));
    std::string out(n,0);WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),(int)s.size(),out.data(),n,nullptr,nullptr);return out;
}
std::wstring utf8_to_wide(const std::string& s) {
    if(s.empty())return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),(int)s.size(),nullptr,0);
    if(!n)throw std::runtime_error(tr("无效的 UTF-8 字符串"));
    std::wstring out(n,0);MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),(int)s.size(),out.data(),n);return out;
}

std::vector<int> select_pages(const std::wstring& rule,int total,Parity parity,std::atomic_bool* cancel) {
    if(total<=0)throw std::runtime_error(tr("文档没有有效页面"));
    std::wstring s;bool space=false;for(auto c:rule){if(iswspace(c)){space=true;continue;}
        if(space&&!s.empty()&&iswdigit(s.back())&&iswdigit(c))throw std::runtime_error(tr("页码数字之间不能插入空格"));
        s+=c;space=false;}
    std::vector<int> out;std::set<int> seen;
    auto add=[&](int n){
        if(cancel&&cancel->load())throw detail::Cancelled();
        if(n<1||n>total)throw std::runtime_error(tr("页码超出文档范围"));
        if(parity==Parity::Odd&&n%2==0)return;
        if(parity==Parity::Even&&n%2!=0)return;
        if(!seen.insert(n).second)throw std::runtime_error(tr("页码不能重复"));
        out.push_back(n);
    };
    if(s.empty()){for(int i=1;i<=total;++i)add(i);if(out.empty())throw std::runtime_error(tr("筛选后没有页面"));return out;}
    size_t p=0;
    auto number=[&](){
        if(p>=s.size()||s[p]<L'0'||s[p]>L'9')throw std::runtime_error(tr("页码规则格式错误"));
        long long n=0;while(p<s.size()&&s[p]>=L'0'&&s[p]<=L'9'){
            n=n*10+s[p++]-L'0';if(n>total)throw std::runtime_error(tr("页码超出文档范围"));
        }
        if(n<1)throw std::runtime_error(tr("页码从 1 开始"));
        return (int)n;
    };
    while(p<s.size()){
        int a=number(),b=a;if(p<s.size()&&s[p]==L'-'){++p;b=number();}
        int step=a<=b?1:-1;for(int i=a;;i+=step){add(i);if(i==b)break;}
        if(p==s.size())break;
        if(s[p++]!=L','||p==s.size())throw std::runtime_error(tr("页码规则格式错误"));
    }
    if(out.empty())throw std::runtime_error(tr("筛选后没有页面"));
    return out;
}
using namespace detail;
namespace {
bool signed_pdf(QPDF& pdf,std::atomic_bool& cancel){
    for(auto object:pdf.getAllObjects()){checkpoint(cancel);if(object.isDictionary()&&
       (object.getKey("/Type").isNameAndEquals("/Sig")||
        (object.getKey("/FT").isNameAndEquals("/Sig")&&!object.getKey("/V").isNull())||
        (object.hasKey("/ByteRange")&&object.hasKey("/Contents"))))return true;}
    return false;
}
std::unique_ptr<QPDF> load(const std::wstring& p,const Options& o,Result& r,std::atomic_bool& cancel){
    checkpoint(cancel);
    auto pdf=std::make_unique<QPDF>();pdf->setSuppressWarnings(true);
    if(o.strict_crop)pdf->setAttemptRecovery(false);
    auto password=o.password?wide_to_utf8(*o.password):std::string{};
    try {pdf->processFile(wide_to_utf8(p).c_str(),password.c_str());}
    catch(...){SecureZeroMemory(password.data(),password.size());throw;}
    SecureZeroMemory(password.data(),password.size());
    if(signed_pdf(*pdf,cancel)){
        if(!o.allow_signed)throw std::runtime_error(tr("文件含数字签名，请勾选允许处理后重试；处理将使签名失效"));
        diagnostic(r,{L"SIGNATURE_INVALIDATED",p,tr(L"输出文件的原数字签名已失效。")});
    }
    bool creates_new=o.operation==Operation::Split||o.operation==Operation::Cut||
        o.operation==Operation::Booklet||o.operation==Operation::Nup||o.operation==Operation::Merge;
    if(creates_new&&pdf->isEncrypted()){
        diagnostic(r,{L"OUTPUT_UNENCRYPTED",p,tr(L"加密输入将生成无密码保护的 PDF。")});
        if(o.confirm_plaintext&&!o.confirm_plaintext())throw Cancelled();
        checkpoint(cancel);
    }
    if(pdf->getRoot().hasKey("/StructTreeRoot"))warning(r,tr(L"页面重组或拼版可能影响文档标签与辅助阅读顺序，请检查输出。"));
    if(o.strict_crop&&pdf->getRoot().hasKey("/OCProperties"))throw std::runtime_error(tr("存在批注、图层或透明效果"));
    if(o.strict_crop&&pdf->anyWarnings())throw std::runtime_error(tr("文件有解析警告或输出未通过核验"));
    collect(*pdf,r);return pdf;
}
struct PathLess {bool operator()(const std::wstring& a,const std::wstring& b)const{return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;}};
using FileId=std::array<DWORD,3>;
std::optional<FileId> file_id(const fs::path& p){
    HANDLE h=CreateFileW(p.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(h==INVALID_HANDLE_VALUE)return {};
    BY_HANDLE_FILE_INFORMATION info{};bool ok=GetFileInformationByHandle(h,&info);CloseHandle(h);
    if(!ok)return {};
    return FileId{info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow};
}
struct OutputGuard {
    std::set<std::wstring,PathLess> names;
    std::set<FileId> identities;
    std::vector<std::wstring> unresolved;
    explicit OutputGuard(const std::vector<std::wstring>& inputs,std::atomic_bool* cancel=nullptr){
        for(auto& p:inputs){if(cancel)checkpoint(*cancel);names.insert(fs::weakly_canonical(p).wstring());
            if(auto id=file_id(p))identities.insert(*id);else unresolved.push_back(p);}
    }
    void validate(const fs::path& target,bool overwrite,bool missing_directory=false)const{
        if(target.empty()||(!missing_directory&&!fs::is_directory(target.parent_path())))throw std::runtime_error(tr("输出目录不存在"));
        if(names.count(fs::weakly_canonical(target).wstring()))throw std::runtime_error(tr("输出不能覆盖任何输入文件"));
        if(fs::exists(target)){
            if(auto id=file_id(target)){if(identities.count(*id))throw std::runtime_error(tr("输出不能覆盖任何输入文件"));}
            else throw std::runtime_error(tr("无法确认目标文件身份，请另存到新文件"));
            for(auto& p:unresolved){std::error_code ec;bool same=fs::equivalent(target,p,ec);
                if(same||ec)throw std::runtime_error(tr("无法排除输出与输入文件冲突，请另存到新文件"));}
            if(!overwrite||!fs::is_regular_file(target))throw std::runtime_error(tr("输出文件已存在，请另存或允许覆盖"));
        }
    }
};
void validate_output(const fs::path& target,const Options& o){OutputGuard(o.inputs).validate(target,o.overwrite);}
void validate_outputs(const std::vector<fs::path>& paths,const Options& o,std::atomic_bool* cancel=nullptr,bool missing_directory=false,const OutputGuard* guard=nullptr){
    std::optional<OutputGuard> local;if(!guard){local.emplace(o.inputs,cancel);guard=&*local;}
    std::set<std::wstring,PathLess> names;
    for(const auto& path:paths){if(cancel)checkpoint(*cancel);guard->validate(path,o.overwrite,missing_directory);
        if(!names.insert(fs::weakly_canonical(path).wstring()).second)throw std::runtime_error(tr("输出文件重名，请修改文件名或输出文件夹"));}
}
class AtomicOutput {
    fs::path temporary,target;FILE* file=nullptr;
public:
    AtomicOutput(const AtomicOutput&)=delete;
    AtomicOutput& operator=(const AtomicOutput&)=delete;
    AtomicOutput(const fs::path& out):target(out){
        for(int attempt=0;attempt<8;++attempt){
            unsigned char random[16];if(BCryptGenRandom(nullptr,random,sizeof(random),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
                throw std::runtime_error(tr("无法生成安全临时文件名"));
            std::wstring name=L".pdf-toolkit-";for(auto c:random){name+=L"0123456789abcdef"[c>>4];name+=L"0123456789abcdef"[c&15];}
            temporary=target.parent_path()/(name+L".tmp");
            HANDLE h=CreateFileW(temporary.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr);
            if(h==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_EXISTS)continue;throw std::runtime_error(tr("无法创建输出临时文件"));}
            int fd=_open_osfhandle((intptr_t)h,_O_BINARY|_O_RDWR);
            if(fd<0){CloseHandle(h);DeleteFileW(temporary.c_str());throw std::runtime_error(tr("无法初始化文件句柄"));}
            file=_fdopen(fd,"w+b");if(!file){_close(fd);DeleteFileW(temporary.c_str());throw std::runtime_error(tr("无法初始化文件流"));}
            return;
        }
        throw std::runtime_error(tr("无法创建唯一临时文件"));
    }
    ~AtomicOutput(){if(file)fclose(file);if(!temporary.empty())DeleteFileW(temporary.c_str());}
    void write(QPDF& pdf,const Options& o,std::atomic_bool& cancel,const Progress& fn,Result& r,const OutputGuard* guard=nullptr){
        QPDFWriter writer(pdf,"Tiny PDF Toolkit output",file,false);
        writer.setObjectStreamMode(o.strict_crop?qpdf_o_disable:qpdf_o_generate);writer.setCompressStreams(true);
        if(o.operation==Operation::Decrypt)writer.setPreserveEncryption(false);
        else if(pdf.isEncrypted())writer.setPreserveEncryption(true);
        writer.registerProgressReporter(std::make_shared<QPDFWriter::FunctionProgressReporter>([&](int percent){progress(fn,cancel,std::min(percent,99),100,tr(L"正在写入结果"));}));
        writer.write();
        if(o.strict_crop&&pdf.anyWarnings())throw std::runtime_error(tr("文件有解析警告或输出未通过核验"));
        collect(pdf,r);checkpoint(cancel);
        if(fflush(file)||_commit(_fileno(file)))throw std::runtime_error(tr("结果写入失败，原文件未改变"));
        int closed=fclose(file);file=nullptr;if(closed)throw std::runtime_error(tr("关闭结果文件失败"));
        if(o.strict_crop)verify_strict(pdf,temporary.wstring(),cancel);
        if(guard)guard->validate(target,o.overwrite);else validate_output(target,o);checkpoint(cancel);
        DWORD flags=MOVEFILE_WRITE_THROUGH|(o.overwrite?MOVEFILE_REPLACE_EXISTING:0);
        if(!MoveFileExW(temporary.c_str(),target.c_str(),flags))throw std::runtime_error(tr("提交输出失败：目标已存在、被占用或没有写权限"));
        temporary.clear();
        r.outputs.push_back(target.wstring());
        r.output_encrypted.push_back(pdf.isEncrypted()&&o.operation!=Operation::Decrypt);
        ++r.succeeded;
    }
};

}

struct SourceVersion {
    FileId identity;
    uintmax_t bytes;
    fs::file_time_type modified;
    bool operator==(const SourceVersion&) const = default;
};
static SourceVersion source_version(const fs::path& path){
    auto identity=file_id(path);
    if(!identity)throw std::runtime_error(tr("拆分源文件已变化，请重新开始。"));
    return {*identity,fs::file_size(path),fs::last_write_time(path)};
}
struct SplitPlan {
    SourceVersion version;
    int total=0;
    std::vector<std::vector<int>> groups;
    std::vector<fs::path> targets;
};
static SplitPlan split_plan(QPDF& pdf,const Options& o,const SourceVersion& version,std::atomic_bool& cancel){
    SplitPlan plan;
    plan.version=version;
    plan.total=(int)QPDFPageDocumentHelper::get(pdf).getAllPages().size();
    auto add=[&](std::vector<int> pages,size_t index){
        checkpoint(cancel);
        auto name=split_filename(o.output_name,!o.pages.empty(),index);
        plan.groups.push_back(std::move(pages));
        plan.targets.push_back(fs::path(o.output)/name);
    };
    if(o.pages.empty()){
        for(int n:select_pages(L"",plan.total,o.parity,&cancel))add({n},n);
    }else{
        size_t start=0;
        for(;;){
            checkpoint(cancel);
            auto end=o.pages.find(L';',start);
            auto rule=o.pages.substr(start,end==o.pages.npos?end:end-start);
            if(rule.find_first_not_of(L" \t\r\n")==rule.npos)
                throw std::runtime_error(tr("拆分规则包含空分组"));
            add(select_pages(rule,plan.total,o.parity,&cancel),plan.groups.size()+1);
            if(end==o.pages.npos)break;
            start=end+1;
        }
    }
    return plan;
}
static Result execute_single(const Options& o,std::atomic_bool& cancel,const Progress& fn,const OutputGuard* protection=nullptr,const SplitPlan* planned=nullptr,std::unique_ptr<QPDF> prepared={}){
    Result result;HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    struct Uninit{bool active;~Uninit(){if(active)CoUninitialize();}}uninit{SUCCEEDED(com)};
    try {
        if(o.inputs.empty())throw std::runtime_error(tr("请先添加文件"));
        bool multi=o.operation==Operation::Merge||o.operation==Operation::Images;
        if(!multi&&o.inputs.size()!=1)throw std::runtime_error(tr("此操作只接受一个输入文件"));
        if(o.operation==Operation::Merge&&o.inputs.size()<2)throw std::runtime_error(tr("合并至少需要两个 PDF"));
        if(o.output.empty())throw std::runtime_error(tr("请选择输出位置"));
        for(auto& path:o.inputs)if(!fs::is_regular_file(path))throw std::runtime_error(tr("输入文件不存在或不是普通文件"));
        if(!std::isfinite(o.margin_mm)||o.margin_mm<0||o.margin_mm>100||!std::isfinite(o.opacity)||o.opacity<0||o.opacity>1||
           !std::isfinite(o.font_size)||o.font_size<=0||o.font_size>1000||!std::isfinite(o.text_angle)||o.text_angle<-360||o.text_angle>360)
            throw std::runtime_error(tr("页边距、不透明度、字号或角度无效"));
        if(o.nup!=2&&o.nup!=4)throw std::runtime_error(tr("缩印仅支持 2 合 1 或 4 合 1"));
        if(o.angle!=90&&o.angle!=180&&o.angle!=270)throw std::runtime_error(tr("旋转角度必须是 90、180 或 270"));
        if(o.first_number<0||o.first_number>1000000000||o.first_page<1)throw std::runtime_error(tr("编号参数无效"));
        if(o.position!=L"center"&&o.position!=L"bottom-center"&&o.position!=L"bottom-right"&&o.position!=L"top-left"&&o.position!=L"top-right")throw std::runtime_error(tr("文字位置参数无效"));
        checkpoint(cancel);
        fs::path output=fs::absolute(o.output);
        if(o.operation!=Operation::Split)validate_outputs({output},o,&cancel,false,protection);
        if(o.operation==Operation::Decrypt){
            progress(fn,cancel,0,1,tr(L"正在解密"));
            auto pdf=load(o.inputs.front(),o,result,cancel);
            AtomicOutput file(output);
            file.write(*pdf,o,cancel,fn,result,protection);
        }else if(o.operation==Operation::Images){
            if(FAILED(com))throw std::runtime_error(tr("无法初始化 Windows 图片组件"));
            QPDF pdf;pdf.emptyPDF();size_t image_data=0;
            for(size_t i=0;i<o.inputs.size();++i){
                progress(fn,cancel,(int)i,(int)o.inputs.size(),tr(L"正在转换图片"));auto image=image_form(pdf,o.inputs[i],cancel,256ull*1024*1024-image_data);
                image_data+=image.data_bytes;if(image_data>256ull*1024*1024)throw std::runtime_error(tr("图片集合压缩后超过 256 MiB，请分批处理"));
                double w=o.image_original_size?image.width:(o.landscape?841.8898:595.2756),h=o.image_original_size?image.height:(o.landscape?595.2756:841.8898);
                auto page=blank_page(pdf,w,h);double margin=o.image_original_size?0:o.margin_mm*72/25.4;
                if(w<=2*margin||h<=2*margin)throw std::runtime_error(tr("图片页面边距过大"));
                place(pdf,page,image.form,"/Photo",OH::Rectangle(margin,margin,w-margin,h-margin),o.enlarge);QPDFPageDocumentHelper::get(pdf).addPage(page,false);
            }
            AtomicOutput file(output);file.write(pdf,o,cancel,fn,result,protection);
        }else if(o.operation==Operation::Merge){
            std::vector<std::unique_ptr<QPDF>> inputs;QPDF out;out.emptyPDF();auto root=outline_root(out);int count=0;
            QPDFAcroFormDocumentHelper forms(out);
            for(size_t i=0;i<o.inputs.size();++i){
                progress(fn,cancel,(int)i,(int)o.inputs.size(),tr(L"正在合并 PDF"));auto pdf=load(o.inputs[i],o,result,cancel);
                auto source=QPDFPageDocumentHelper::get(*pdf).getAllPages();if(source.empty())throw std::runtime_error(tr("输入文档没有页面"));
                PageMap map;
                for(auto page:source){checkpoint(cancel);QPDFPageDocumentHelper::get(out).addPage(page,false);
                    auto added=QPDFPageObjectHelper(out.getAllPages().back());
                    map[page.getObjectHandle().getObjGen()]=added.getObjectHandle();
                    forms.fixCopiedAnnotations(added.getObjectHandle(),page.getObjectHandle(),QPDFAcroFormDocumentHelper::get(*pdf));
                }
                auto tree=o.preserve_bookmarks?snapshot(*pdf):std::vector<Outline>{};
                if(o.filename_bookmarks){Outline file;file.title=wide_to_utf8(fs::path(o.inputs[i]).stem().wstring());file.page=source.front().getObjectHandle().getObjGen();file.children=std::move(tree);tree={std::move(file)};}
                // Attach all roots together after collecting per-document remapped destinations.
                auto segment=out.makeIndirectObject(OH::newDictionary());int n=attach_outlines(out,segment,tree,map);
                if(n){auto first=segment.getKey("/First"),last=segment.getKey("/Last");
                    if(root.hasKey("/Last")){auto prev=root.getKey("/Last");prev.replaceKey("/Next",first);first.replaceKey("/Prev",prev);}else root.replaceKey("/First",first);
                    for(auto item=first;!item.isNull();item=item.getKey("/Next")){item.replaceKey("/Parent",root);if(item.isSameObjectAs(last))break;}
                    root.replaceKey("/Last",last);count+=n;
                }
                if(!pdf->getRoot().getKey("/Names").isNull()||pdf->getRoot().hasKey("/StructTreeRoot"))warning(result,tr(L"合并保留页面和书签；文档级附件、命名目标或标签需检查。"));
                collect(*pdf,result);inputs.push_back(std::move(pdf));
            }
            if(count)root.replaceKey("/Count",OH::newInteger(count));else out.getRoot().removeKey("/Outlines");
            AtomicOutput file(output);file.write(out,o,cancel,fn,result,protection);
        }else if(o.operation==Operation::Split){
            if(!fs::is_directory(output))throw std::runtime_error(tr("拆分请选择已存在的输出文件夹"));
            // Deny modification or replacement during this source's execution.
            struct ReadLease {
                HANDLE handle;
                ~ReadLease(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
            } lease{CreateFileW(o.inputs[0].c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)};
            if(!planned||lease.handle==INVALID_HANDLE_VALUE||source_version(o.inputs[0])!=planned->version)
                throw std::runtime_error(tr("拆分源文件已变化，请重新开始。"));
            auto original=prepared?std::move(prepared):load(o.inputs[0],o,result,cancel);
            const auto& groups=planned->groups;
            validate_outputs(planned->targets,o,&cancel,false,protection);
            auto source=QPDFPageDocumentHelper::get(*original).getAllPages();
            if((int)source.size()!=planned->total)
                throw std::runtime_error(tr("拆分源文件已变化，请重新开始。"));
            auto tree=o.preserve_bookmarks?snapshot(*original):std::vector<Outline>{};
            for(size_t i=0;i<groups.size();++i){
                progress(fn,cancel,(int)i,(int)groups.size(),tr(L"正在拆分 PDF"));
                QPDF out;out.emptyPDF();PageMap map;QPDFAcroFormDocumentHelper forms(out);
                for(int index:groups[i]){
                    checkpoint(cancel);auto page=source.at(index-1);QPDFPageDocumentHelper::get(out).addPage(page,false);
                    auto added=QPDFPageObjectHelper(out.getAllPages().back());map[page.getObjectHandle().getObjGen()]=added.getObjectHandle();
                    forms.fixCopiedAnnotations(added.getObjectHandle(),page.getObjectHandle(),QPDFAcroFormDocumentHelper::get(*original));
                }
                remap_labels(*original,out,groups[i],cancel);
                if(o.preserve_bookmarks)rebuild(out,tree,map);
                AtomicOutput file(planned->targets[i]);
                file.write(out,o,cancel,[&](int done,int total,const std::wstring& message){
                    // Reserve the last percent of each part for the atomic move.
                    double fraction=std::clamp(double(done)/total,0.,.99);
                    if(fn)fn((int)(1000000*(i+fraction)/groups.size()),1000000,message);
                },result,protection);
            }
            if(original->getRoot().hasKey("/Names")||original->getRoot().hasKey("/StructTreeRoot"))warning(result,tr(L"拆分保留页面、表单和书签；文档级附件、命名目标和标签请检查。"));
        }else {
            auto pdf=load(o.inputs[0],o,result,cancel);auto pages=QPDFPageDocumentHelper::get(*pdf).getAllPages();int total=(int)pages.size();
            if(!total)throw std::runtime_error(tr("文档没有页面"));
            if(o.operation==Operation::Cut){QPDF out;cut_pages(*pdf,out,o,cancel,fn,result);AtomicOutput file(output);file.write(out,o,cancel,fn,result,protection);}
            else if(o.operation==Operation::Booklet||o.operation==Operation::Nup){QPDF out;impose(*pdf,out,o,cancel,fn,result);AtomicOutput file(output);file.write(out,o,cancel,fn,result,protection);}
            else {
                if(o.operation==Operation::Extract)subset(*pdf,select_pages(o.pages,total,o.parity,&cancel),o,result,cancel);
                else if(o.operation==Operation::Delete){if(o.pages.find_first_not_of(L" \t\r\n")==o.pages.npos)throw std::runtime_error(tr("请指定要删除的页码"));
                    auto remove=select_pages(o.pages,total,o.parity,&cancel);std::set<int> removed(remove.begin(),remove.end());std::vector<int> keep;
                    for(int i=1;i<=total;++i)if(!removed.count(i))keep.push_back(i);
                    if(keep.empty())throw std::runtime_error(tr("不能删除全部页面"));
                    warning(result,tr(L"页面选择：删除 ")+std::to_wstring(remove.size())+tr(L" 页，保留 ")+std::to_wstring(keep.size())+tr(L" 页。"));subset(*pdf,keep,o,result,cancel);}
                else if(o.operation==Operation::Reverse){std::vector<int> order(total);std::iota(order.rbegin(),order.rend(),1);subset(*pdf,order,o,result,cancel);}
                else if(o.operation==Operation::Rotate){auto selected=select_pages(o.pages,total,o.parity,&cancel);for(size_t i=0;i<selected.size();++i){progress(fn,cancel,(int)i,(int)selected.size(),tr(L"正在旋转页面"));pages[selected[i]-1].rotatePage(o.angle,true);}}
                else if(o.operation==Operation::Numbers||o.operation==Operation::Watermark)stamp(*pdf,o,cancel,fn,result);
                AtomicOutput file(output);file.write(*pdf,o,cancel,fn,result,protection);
            }
        }
    }catch(const Cancelled&){result.cancelled=true;}
    catch(const std::exception& e){if(cancel)result.cancelled=true;else{++result.failed;result.errors.push_back(utf8_to_wide(e.what()));}}
    return result;
}

std::vector<std::wstring> expand_inputs(const std::vector<std::wstring>& paths,Operation op,bool recursive,Result* issues,std::atomic_bool* cancel){
    std::vector<std::wstring> result;std::set<std::wstring,PathLess> seen;
    auto check=[&](){if(cancel)checkpoint(*cancel);};
    auto supported=[&](const fs::path& p){auto e=p.extension().wstring();std::transform(e.begin(),e.end(),e.begin(),towlower);
        return op==Operation::Images?(e==L".jpg"||e==L".jpeg"||e==L".png"):e==L".pdf";};
    auto add=[&](const fs::path& p){check();auto full=fs::weakly_canonical(fs::absolute(p)).wstring();if(seen.insert(full).second)result.push_back(full);};
    for(auto& path:paths){check();try {
        if(fs::is_directory(path)){
            std::vector<std::wstring> files;
            auto visit=[&](const auto& entry){check();if(entry.is_regular_file()&&supported(entry.path()))files.push_back(entry.path().wstring());};
            if(recursive){for(auto it=fs::recursive_directory_iterator(path);it!=fs::recursive_directory_iterator();++it){
                check();if(it->is_directory()&&_wcsicmp(it->path().filename().c_str(),L"output")==0)it.disable_recursion_pending();
                else visit(*it);
            }}else for(auto& entry:fs::directory_iterator(path))visit(entry);
            std::sort(files.begin(),files.end(),[](const auto& a,const auto& b){int c=StrCmpLogicalW(a.c_str(),b.c_str());return c<0||(c==0&&a<b);});
            for(auto& p:files)add(p);
        }else {
            if(!fs::is_regular_file(path))throw std::runtime_error(tr("输入文件不存在或不是普通文件"));
            if(!supported(path))throw std::runtime_error(op==Operation::Images?tr("图片工具只接受 JPG / JPEG / PNG"):tr("此功能只接受 PDF 文件"));
            add(path);
        }
    }catch(const Cancelled&){throw;}catch(const std::exception& e){if(!issues)throw;++issues->failed;issues->errors.push_back(path+L"："+utf8_to_wide(e.what()));}}
    if(result.empty()&&(!issues||!issues->failed))throw std::runtime_error(tr("没有找到此功能支持的输入文件"));
    return result;
}
Result execute(const Options& requested,std::atomic_bool& cancel,const Progress& fn){
    Result result;
    try {
        checkpoint(cancel);Options o=requested;
        if((o.strict_crop&&o.operation!=Operation::Cut&&o.operation!=Operation::Booklet&&o.operation!=Operation::Nup)||
           (o.cut_half&&(!o.strict_crop||o.operation!=Operation::Cut||o.cut_half<1||o.cut_half>2)))
            throw std::runtime_error(tr("严格裁剪仅支持切分、骑马订和多页合一。单侧导出仅支持严格切分。"));
        if(o.strict_crop)o.preserve_bookmarks=false;
        if(o.confirm_plaintext){
            auto approved=std::make_shared<bool>(false);
            o.confirm_plaintext=[ask=o.confirm_plaintext,approved](){
                if(!*approved)*approved=ask();
                return *approved;
            };
        }
        bool folder=std::any_of(o.inputs.begin(),o.inputs.end(),[](const auto& p){return fs::is_directory(p);});
        bool aggregate=o.operation==Operation::Merge||o.operation==Operation::Images;
        o.inputs=expand_inputs(o.inputs,o.operation,o.recursive,&result,&cancel);
        if(o.inputs.empty()||(aggregate&&result.failed))return result;
        bool default_batch=o.inputs.size()>1;
        // Adapt legacy directory commands once, then use the same planner as the UI.
        if(!o.batch_output&&!o.output.empty()&&!folder&&
           (o.operation==Operation::Decrypt||o.operation==Operation::Split)){
            if(!fs::is_directory(o.output))throw std::runtime_error(tr("输出目录不存在"));
            if(o.output_name.empty())o.output_name=o.operation==Operation::Decrypt?L"{name}_decrypted.pdf":L"{name}.pdf";
            o.batch_output=true;
        }
        bool batch=o.batch_output||o.output.empty()||folder||(!aggregate&&o.operation!=Operation::Decrypt&&o.inputs.size()>1);
        if(!batch){
            if(!o.output_name.empty())throw std::runtime_error(tr("批量处理请选择输出目录或使用文件名模板"));
            if(_wcsicmp(fs::path(o.output).extension().c_str(),L".pdf")!=0)
                throw std::runtime_error(tr("输出文件必须使用 .pdf 扩展名"));
            auto r=execute_single(o,cancel,fn);r.failed+=result.failed;r.errors.insert(r.errors.end(),result.errors.begin(),result.errors.end());return r;}
        if(!o.batch_output&&!o.output.empty()&&_wcsicmp(fs::path(o.output).extension().c_str(),L".pdf")==0)
            throw std::runtime_error(tr("批量处理请选择输出目录或使用文件名模板"));
        auto pattern=o.output_name.empty()?L"{name}_output.pdf":o.output_name;
        output_filename(pattern,o.inputs[0]);
        if(!aggregate&&o.inputs.size()>1&&pattern.find(L"{name}")==pattern.npos)throw std::runtime_error(tr("批量文件名必须包含 {name}，例如 {name}_output.pdf"));
        OutputGuard guard(o.inputs,&cancel);
        struct Job {Options options;SplitPlan split;std::unique_ptr<QPDF> prepared;};
        std::vector<Job> jobs;std::vector<fs::path> targets;Options common=o;common.inputs.clear();
        for(size_t i=0;i<(aggregate?1:o.inputs.size());++i){
            checkpoint(cancel);Job job;job.options=common;auto& opt=job.options;opt.batch_output=false;
            fs::path source=o.inputs[i],target=planned_output(o,o.inputs[i],default_batch);
            auto dir=target.parent_path();
            opt.output_name=target.stem().wstring();
            opt.inputs=aggregate?o.inputs:std::vector<std::wstring>{source.wstring()};
            opt.output=(o.operation==Operation::Split)?dir.wstring():target.wstring();
            if(o.operation==Operation::Split){
                try {
                    auto version=source_version(source);
                    auto pdf=load(source.wstring(),opt,result,cancel);
                    job.split=split_plan(*pdf,opt,version,cancel);
                    if(o.inputs.size()==1)job.prepared=std::move(pdf);
                    // Batch split reopens each source after preflight to bound open files and memory.
                    targets.insert(targets.end(),job.split.targets.begin(),job.split.targets.end());
                }catch(const Cancelled&){throw;}catch(const std::exception& e){++result.failed;result.errors.push_back(source.filename().wstring()+L"："+utf8_to_wide(e.what()));continue;}
            }else targets.push_back(target);
            jobs.push_back(std::move(job));
        }
        validate_outputs(targets,o,&cancel,true,&guard);
        // In a mixed GUI batch obtain consent before committing even the first file.
        if(o.confirm_plaintext&&jobs.size()>1&&(o.operation==Operation::Cut||
           o.operation==Operation::Nup||o.operation==Operation::Booklet)){
            for(auto& job:jobs){
                try{
                    Result inspection;
                    auto pdf=load(job.options.inputs.front(),job.options,inspection,cancel);
                    if(pdf->isEncrypted())break;
                }catch(const Cancelled&){throw;}
                catch(const std::exception&){/* The normal execution path reports per-file failures. */}
            }
        }
        int last=0;
        for(size_t i=0;i<jobs.size();++i){
            checkpoint(cancel);auto& job=jobs[i];Result r;
            try {
                auto dir=(o.operation==Operation::Split)?fs::path(job.options.output):fs::path(job.options.output).parent_path();
                fs::create_directories(dir);
                r=execute_single(job.options,cancel,[&](int done,int total,const std::wstring& message){
                    int value=(int)((i+std::clamp(total?double(done)/total:0.,0.,1.))*1000000/jobs.size());last=std::max(last,value);
                    if(fn)fn(last,1000000,fs::path(job.options.inputs[0]).filename().wstring()+L"："+message);
                },&guard,o.operation==Operation::Split?&job.split:nullptr,std::move(job.prepared));
            }catch(const Cancelled&){throw;}catch(const std::exception& e){r.failed=1;r.errors.push_back(utf8_to_wide(e.what()));}
            result.succeeded+=r.succeeded;result.failed+=r.failed;result.outputs.insert(result.outputs.end(),r.outputs.begin(),r.outputs.end());
            result.output_encrypted.insert(result.output_encrypted.end(),r.output_encrypted.begin(),r.output_encrypted.end());
            for(const auto& item:r.diagnostics)diagnostic(result,item);
            for(auto& w:r.warnings)warning(result,w);
            for(auto& e:r.errors)result.errors.push_back(fs::path(job.options.inputs[0]).filename().wstring()+L"："+e);
            if(r.cancelled){result.cancelled=true;break;}
            last=(int)((i+1)*1000000/jobs.size());if(fn)fn(last,1000000,tr(L"已完成 ")+std::to_wstring(i+1)+L" / "+std::to_wstring(jobs.size())+tr(L" 个任务"));
        }
    }catch(const Cancelled&){result.cancelled=true;}
    catch(const std::exception& e){if(cancel)result.cancelled=true;else{++result.failed;result.errors.push_back(utf8_to_wide(e.what()));}}
    return result;
}
}

