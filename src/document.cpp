#define NOMINMAX
#include <windows.h>
#include "toolkit.h"
#include "language.h"
#include "graphics.h"
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFOutlineDocumentHelper.hh>
#include <qpdf/QPDFOutlineObjectHelper.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFPageLabelDocumentHelper.hh>
#include "document.h"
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

namespace toolkit::detail {
void checkpoint(std::atomic_bool& c){if(c.load())throw Cancelled();}
void progress(const Progress& fn,std::atomic_bool& c,int done,int total,const std::wstring& message){checkpoint(c);if(fn)fn(done,total,message);checkpoint(c);}
std::string num(double n){return OH::newReal(n,6).unparse();}
void warning(Result& r,const std::wstring& s){if(std::find(r.warnings.begin(),r.warnings.end(),s)==r.warnings.end())r.warnings.push_back(s);}
void diagnostic(Result& r,const Diagnostic& item){
    if(std::find(r.diagnostics.begin(),r.diagnostics.end(),item)!=r.diagnostics.end())return;
    r.diagnostics.push_back(item);
    warning(r,item.message);
}
void collect(QPDF& pdf,Result& r){for(auto& w:pdf.getWarnings())warning(r,utf8_to_wide(w.what()));}
std::vector<Outline> outlines(std::vector<QPDFOutlineObjectHelper> nodes,int depth=0){
    if(depth>64)throw std::runtime_error(tr("书签嵌套超过 64 层"));
    std::vector<Outline> out;
    for(auto& node:nodes){
        Outline n;n.title=node.getTitle();n.state=node.getCount();auto dest=node.getDest();auto page=node.getDestPage();
        if(!page.isNull())n.page=page.getObjGen();
        if(dest.isArray())for(int i=1;i<dest.getArrayNItems();++i)n.tail.push_back(dest.getArrayItem(i));
        n.children=outlines(node.getKids(),depth+1);out.push_back(std::move(n));
    }
    return out;
}
int attach_outlines(QPDF& pdf,OH parent,const std::vector<Outline>& nodes,const PageMap& pages,bool fit){
    std::vector<OH> items;int descendants=0;
    for(auto& n:nodes){
        auto found=pages.find(n.page);bool target=found!=pages.end();
        auto item=pdf.makeIndirectObject(OH::newDictionary());
        item.replaceKey("/Title",OH::newUnicodeString(n.title));item.replaceKey("/Parent",parent);
        if(target){
            std::vector<OH> dest={found->second};
            if(fit||n.tail.empty())dest.push_back(OH::newName("/Fit"));
            else for(auto v:n.tail)dest.push_back(OH::parse(v.unparseResolved()));
            item.replaceKey("/Dest",OH::newArray(dest));
        }
        int children=attach_outlines(pdf,item,n.children,pages,fit);
        if(!target&&!children)continue;
        if(children)item.replaceKey("/Count",OH::newInteger(n.state<0?-children:children));
        items.push_back(item);descendants+=1+(n.state<0?0:children);
    }
    if(!items.empty()){
        parent.replaceKey("/First",items.front());parent.replaceKey("/Last",items.back());
        for(size_t i=0;i<items.size();++i){if(i)items[i].replaceKey("/Prev",items[i-1]);if(i+1<items.size())items[i].replaceKey("/Next",items[i+1]);}
    }
    return descendants;
}
OH outline_root(QPDF& pdf){auto root=pdf.makeIndirectObject(OH::newDictionary());root.replaceKey("/Type",OH::newName("/Outlines"));pdf.getRoot().replaceKey("/Outlines",root);return root;}
void rebuild(QPDF& pdf,const std::vector<Outline>& tree,const PageMap& pages,bool fit){
    auto root=outline_root(pdf);int n=attach_outlines(pdf,root,tree,pages,fit);
    if(n)root.replaceKey("/Count",OH::newInteger(n));else pdf.getRoot().removeKey("/Outlines");
}
std::vector<Outline> snapshot(QPDF& pdf){return outlines(QPDFOutlineDocumentHelper::get(pdf).getTopLevelOutlines());}
// Build labels while the original page indices and ranges are still valid.
void remap_labels(QPDF& input,QPDF& output,const std::vector<int>& selected,std::atomic_bool& cancel){
    if(!input.getRoot().hasKey("/PageLabels"))return;
    auto& labels=QPDFPageLabelDocumentHelper::get(input);
    std::vector<OH> nums;
    for(size_t i=0;i<selected.size();++i){
        checkpoint(cancel);
        labels.getLabelsForPageRange(selected[i]-1,selected[i]-1,i,nums);
    }
    if(&input!=&output){
        // Label values may be indirect references owned by the source PDF.
        for(size_t i=1;i<nums.size();i+=2){
            auto label=OH::newDictionary();
            for(auto key:{"/S","/P","/St"}){
                auto value=nums[i].getKey(key);
                if(value.isName()||value.isString()||value.isInteger())
                    label.replaceKey(key,OH::parse(value.unparseResolved()));
            }
            nums[i]=label;
        }
    }
    auto root=output.getRoot();
    if(nums.empty())root.removeKey("/PageLabels");
    else root.replaceKey("/PageLabels",OH::newDictionary({{"/Nums",OH::newArray(nums)}}));
}
void subset(QPDF& pdf,const std::vector<int>& selected,const Options& o,Result& result,std::atomic_bool& cancel){
    remap_labels(pdf,pdf,selected,cancel);
    auto tree=o.preserve_bookmarks?snapshot(pdf):std::vector<Outline>{};auto& helper=QPDFPageDocumentHelper::get(pdf);auto all=helper.getAllPages();
    std::set<QPDFObjGen> widgets;
    for(int i:selected){checkpoint(cancel);for(auto annotation:all.at(i-1).getAnnotations("/Widget"))widgets.insert(annotation.getObjectHandle().getObjGen());}
    auto acro=pdf.getRoot().getKey("/AcroForm");
    if(acro.isDictionary()){
        std::set<QPDFObjGen> seen;
        std::function<bool(OH,int)> prune=[&](OH item,int depth){
            checkpoint(cancel);
            if(depth>64)throw std::runtime_error(tr("表单字段嵌套过深"));
            if(item.isIndirect()&&!seen.insert(item.getObjGen()).second)throw std::runtime_error(tr("表单字段树包含重复或循环节点"));
            if(item.getKey("/Subtype").isNameAndEquals("/Widget"))return widgets.count(item.getObjGen())!=0;
            auto kids=item.getKey("/Kids");if(!kids.isArray())return true;
            std::vector<OH> retained;for(auto kid:kids.getArrayAsVector())if(prune(kid,depth+1))retained.push_back(kid);
            item.replaceKey("/Kids",OH::newArray(retained));return !retained.empty();
        };
        auto fields=acro.getKey("/Fields");if(fields.isArray()){
            std::vector<OH> retained;for(auto item:fields.getArrayAsVector())if(prune(item,0))retained.push_back(item);
            acro.replaceKey("/Fields",OH::newArray(retained));
            if(retained.empty())pdf.getRoot().removeKey("/AcroForm");
        }
    }
    pdf.pushInheritedAttributesToPage();for(auto p:all){checkpoint(cancel);helper.removePage(p);}
    PageMap map;for(int i:selected){checkpoint(cancel);helper.addPage(all.at(i-1),false);map[all.at(i-1).getObjectHandle().getObjGen()]=all.at(i-1).getObjectHandle();}
    if(o.preserve_bookmarks)rebuild(pdf,tree,map);else pdf.getRoot().removeKey("/Outlines");
    if(selected.size()!=all.size())warning(result,tr(L"已删除或提取页面：指向未保留页面的书签已移除，请检查内部链接及表单。"));
}
QPDFPageObjectHelper blank_page(QPDF& pdf,double w,double h){
    auto d=OH::newDictionary();d.replaceKey("/Type",OH::newName("/Page"));
    d.replaceKey("/MediaBox",OH::newArray(OH::Rectangle(0,0,w,h)));
    d.replaceKey("/Resources",OH::newDictionary({{"/XObject",OH::newDictionary()}}));
    d.replaceKey("/Contents",pdf.newStream(""));return QPDFPageObjectHelper(pdf.makeIndirectObject(d));
}
void place(QPDF& pdf,QPDFPageObjectHelper& page,OH form,const std::string& name,OH::Rectangle rect,bool enlarge){
    auto resources=page.getAttribute("/Resources",true);
    resources.getKey("/XObject").replaceKey(name,form);
    page.addPageContents(pdf.newStream(page.placeFormXObject(form,name,rect,true,true,enlarge)),false);
}
void clip_annotations(QPDF& pdf,QPDFPageObjectHelper& page,OH::Rectangle crop,Result& result){
    auto annotations=page.getObjectHandle().getKey("/Annots");if(!annotations.isArray())return;
    std::vector<OH> retained;
    for(auto annotation:page.getAnnotations()){
        auto r=annotation.getRect();double x=std::max(r.llx,crop.llx),y=std::max(r.lly,crop.lly),right=std::min(r.urx,crop.urx),top=std::min(r.ury,crop.ury);
        if(x>=right||y>=top)continue;
        auto object=annotation.getObjectHandle();bool inside=x==r.llx&&y==r.lly&&right==r.urx&&top==r.ury;
        if(!inside&&annotation.getSubtype()!="/Link"){
            auto appearance=annotation.getAppearanceStream("/N");
            if(!appearance.isStream())throw std::runtime_error(tr("跨裁剪边界的批注缺少可用外观，无法安全拼版"));
            auto resources=page.getAttribute("/Resources",true);resources.mergeResources(OH::parse("<< /XObject << >> >>"));
            int suffix=1;auto name=resources.getUniqueResourceName("/ClippedAnnotation",suffix);resources.getKey("/XObject").replaceKey(name,appearance);
            auto drawing=annotation.getPageContentForAppearance(name,page.getAttribute("/Rotate",false).isInteger()?page.getAttribute("/Rotate",false).getIntValueAsInt():0);
            page.addPageContents(pdf.newStream("q\n"),true);
            page.addPageContents(pdf.newStream("\nQ\nq\n"+num(x)+" "+num(y)+" "+num(right-x)+" "+num(top-y)+" re W n\n"+drawing+"Q\n"),false);
            warning(result,tr(L"跨裁剪边界的批注已保留可见外观并转为静态内容。"));continue;
        }
        if(!inside){object.replaceKey("/Rect",OH::newArray(OH::Rectangle(x,y,right,top)));object.removeKey("/QuadPoints");}
        retained.push_back(object);
    }
    page.getObjectHandle().replaceKey("/Annots",OH::newArray(retained));
}
OH::Rectangle visible_area(QPDFPageObjectHelper& page){
    auto crop=page.getCropBox().getArrayAsRectangle(),media=page.getMediaBox().getArrayAsRectangle();
    crop.llx=std::max(crop.llx,media.llx);crop.lly=std::max(crop.lly,media.lly);
    crop.urx=std::min(crop.urx,media.urx);crop.ury=std::min(crop.ury,media.ury);
    if(crop.urx<=crop.llx||crop.ury<=crop.lly)throw std::runtime_error(tr("页面可见区域无效"));
    return crop;
}
void cut_pages(QPDF& in,QPDF& out,const Options& o,std::atomic_bool& cancel,const Progress& fn,Result& result){
    auto source=QPDFPageDocumentHelper::get(in).getAllPages();
    auto selected=select_pages(o.pages,(int)source.size(),o.parity,&cancel);std::set<int> chosen(selected.begin(),selected.end());
    auto tree=o.preserve_bookmarks?snapshot(in):std::vector<Outline>{};PageMap map;out.emptyPDF();
    QPDFAcroFormDocumentHelper forms(out),source_forms(in);
    for(int i=0;i<(int)source.size();++i){
        progress(fn,cancel,i,(int)source.size(),tr(L"正在切分页面"));auto& original=source[i];
        bool divide=chosen.count(i+1)!=0;
        if(!divide&&o.cut_half)continue;
        if(!divide&&!o.strict_crop){
            QPDFPageDocumentHelper::get(out).addPage(original,false);auto added=QPDFPageObjectHelper(out.getAllPages().back());
            forms.fixCopiedAnnotations(added.getObjectHandle(),original.getObjectHandle(),source_forms);
            map[original.getObjectHandle().getObjGen()]=added.getObjectHandle();continue;
        }
        auto crop=visible_area(original);QPDFMatrix display(original.getMatrixForTransformations());auto bounds=display.transformRectangle(crop);
        double det=display.a*display.d-display.b*display.c;if(std::abs(det)<1e-12)throw std::runtime_error(tr("页面变换矩阵无效"));
        QPDFMatrix inverse(display.d/det,-display.b/det,-display.c/det,display.a/det,
            (display.c*display.f-display.d*display.e)/det,(display.b*display.e-display.a*display.f)/det);
        for(int half=0;half<(divide?2:1);++half){
            if(o.cut_half&&o.cut_half!=half+1)continue;
            checkpoint(cancel);int side=o.cut_reverse?1-half:half;auto area=bounds;
            if(divide&&o.cut_horizontal){double middle=(bounds.lly+bounds.ury)/2;if(side==0)area.lly=middle;else area.ury=middle;}
            else if(divide){double middle=(bounds.llx+bounds.urx)/2;if(side==0)area.urx=middle;else area.llx=middle;}
            auto source_area=inverse.transformRectangle(area);double width=area.urx-area.llx,height=area.ury-area.lly;
            auto page=blank_page(out,width,height);
            OH form;
            if(o.strict_crop)form=strict_form(out,original,source_area,i+1,cancel);
            else {
                form=original.getFormXObjectForPage();
                form.getDict().replaceKey("/BBox",OH::newArray(source_area));
                form=out.copyForeignObject(form);
            }
            page.getAttribute("/Resources",true).getKey("/XObject").replaceKey("/Half",form);
            QPDFMatrix matrix;auto content=page.placeFormXObject(form,"/Half",OH::Rectangle(0,0,width,height),matrix,true,true,false);
            page.addPageContents(out.newStream(content),false);auto fm=form.getDict().getKey("/Matrix");if(fm.isMatrix())matrix.concat(QPDFMatrix(fm.getArrayAsMatrix()));
            if(!o.strict_crop){
                page.copyAnnotations(original,matrix,&forms,&source_forms);
                clip_annotations(out,page,OH::Rectangle(0,0,width,height),result);
            }
            QPDFPageDocumentHelper::get(out).addPage(page,false);
            if(half==0)map[original.getObjectHandle().getObjGen()]=page.getObjectHandle();
        }
    }
    if(o.strict_crop){
        if(in.anyWarnings())throw std::runtime_error(tr("文件有解析警告或输出未通过核验"));
        diagnostic(result,{L"STRICT_CROP",o.inputs.front(),tr(L"严格裁剪已重建页面，未保留原书签及文档附加信息。")});
        return;
    }
    std::vector<int> all(out.getAllPages().size());std::iota(all.begin(),all.end(),1);subset(out,all,o,result,cancel);
    if(o.preserve_bookmarks)rebuild(out,tree,map,true);
    diagnostic(result,{L"CLIPPED_CONTENT_RETAINED",o.inputs.front(),tr(L"裁剪只改变显示和打印范围，文件仍可能包含隐藏内容。请勿用于脱敏。")});
    warning(result,tr(L"切分后的书签指向原页面的首个输出页；请检查交互链接和阅读顺序。"));
}
void impose(QPDF& in,QPDF& out,const Options& o,std::atomic_bool& cancel,const Progress& fn,Result& r){
    auto source=QPDFPageDocumentHelper::get(in).getAllPages();int total=(int)source.size();
    if(!total)throw std::runtime_error(tr("文档没有页面"));
    out.emptyPDF();
    if(!o.strict_crop)diagnostic(r,{L"CLIPPED_CONTENT_RETAINED",o.inputs.front(),tr(L"裁剪只改变显示和打印范围，文件仍可能包含隐藏内容。请勿用于脱敏。")});
    auto tree=o.preserve_bookmarks?snapshot(in):std::vector<Outline>{};PageMap map;double w=o.landscape?841.8898:595.2756,h=o.landscape?595.2756:841.8898,m=o.margin_mm*72/25.4;
    int cells=o.operation==Operation::Booklet?2:o.nup,cols=2,rows=cells/2;
    double cw=(w-2*m)/cols,ch=(h-2*m)/rows;
    if(cw<=0||ch<=0)throw std::runtime_error(tr("页边距过大"));
    int output_pages=o.operation==Operation::Booklet?((total+3)/4)*2:(total+cells-1)/cells;
    QPDFAcroFormDocumentHelper forms(out),source_forms(in);
    for(int i=0;i<output_pages;++i){
        progress(fn,cancel,i,output_pages,tr(L"正在拼版"));auto page=blank_page(out,w,h);
        for(int cell=0;cell<cells;++cell){
            int n=i*cells+cell;
            if(o.operation==Operation::Booklet){int padded=((total+3)/4)*4,k=i/2;
                n=(i%2==0)?(cell==0?padded-1-2*k:2*k):(cell==0?2*k+1:padded-2-2*k);}
            if(n>=total)continue;
            // A page's visible area is CropBox intersected with MediaBox. TrimBox
            // may still describe a full spread after its halves were cropped.
            auto crop=visible_area(source[n]);
            OH form;
            if(o.strict_crop)form=strict_form(out,source[n],crop,n+1,cancel);
            else{
                clip_annotations(in,source[n],crop,r);
                auto source_form=source[n].getFormXObjectForPage();
                source_form.getDict().replaceKey("/BBox",OH::newArray(crop));
                form=out.copyForeignObject(source_form);
            }
            auto resources=page.getAttribute("/Resources",true);int suffix=1;auto name=resources.getUniqueResourceName("/Page",suffix);
            resources.getKey("/XObject").replaceKey(name,form);
            double x=m+(cell%cols)*cw,y=h-m-(cell/cols+1)*ch;
            QPDFMatrix matrix;auto content=page.placeFormXObject(form,name,OH::Rectangle(x,y,x+cw,y+ch),matrix,true,true,o.enlarge);
            page.addPageContents(out.newStream(content),false);
            QPDFMatrix annotation_matrix=matrix;
            auto form_matrix=form.getDict().getKey("/Matrix");
            if(form_matrix.isMatrix())annotation_matrix.concat(QPDFMatrix(form_matrix.getArrayAsMatrix()));
            if(!o.strict_crop)page.copyAnnotations(source[n],annotation_matrix,&forms,&source_forms);
            map[source[n].getObjectHandle().getObjGen()]=page.getObjectHandle();
        }
        if(o.lines){std::string line="q 0.8 G 0.35 w [3 4] 0 d "+num(w/2)+" 0 m "+num(w/2)+" "+num(h)+" l ";
            if(rows==2)line+="0 "+num(h/2)+" m "+num(w)+" "+num(h/2)+" l ";
            page.addPageContents(out.newStream(line+"S Q\n"),false);}
        QPDFPageDocumentHelper::get(out).addPage(page,false);
    }
    if(o.preserve_bookmarks)rebuild(out,tree,map,true);
    if(o.operation==Operation::Booklet)warning(r,tr(L"骑马订打印：A4 横向、双面短边翻转，沿中缝对折；其他方向请确认翻转方式。"));
    if(o.strict_crop){
        if(in.anyWarnings())throw std::runtime_error(tr("文件有解析警告或输出未通过核验"));
        diagnostic(r,{L"STRICT_CROP",o.inputs.front(),tr(L"严格裁剪已重建页面，未保留原书签及文档附加信息。")});
        return;
    }
    warning(r,tr(L"拼版书签指向对应纸张，请检查交互链接和阅读顺序。"));collect(in,r);
}
std::wstring replace_all(std::wstring s,const std::wstring& from,const std::wstring& to){size_t p=0;while((p=s.find(from,p))!=s.npos){s.replace(p,from.size(),to);p+=to.size();}return s;}
void stamp(QPDF& pdf,const Options& o,std::atomic_bool& cancel,const Progress& fn,Result& result){
    auto pages=QPDFPageDocumentHelper::get(pdf).getAllPages();auto chosen=select_pages(o.pages,(int)pages.size(),o.parity,&cancel);
    if(o.operation==Operation::Numbers&&(o.first_page<1||o.first_page>(int)pages.size()))throw std::runtime_error(tr("起始页面超出范围"));
    if(o.operation==Operation::Numbers){
        std::erase_if(chosen,[&](int page){return page<o.first_page;});
        if(chosen.empty())throw std::runtime_error(tr("没有符合条件的页面，请检查页码范围和起始页"));
    }
    Glyphs watermark;if(o.operation==Operation::Watermark)watermark=glyphs(o.text,o.font_size);
    OH shared_text;
    if(o.operation==Operation::Watermark){
        shared_text=pdf.newStream(watermark.path);auto dict=shared_text.getDict();
        dict.replaceKey("/Type",OH::newName("/XObject"));dict.replaceKey("/Subtype",OH::newName("/Form"));
        dict.replaceKey("/BBox",OH::newArray(OH::Rectangle(-o.font_size,-o.font_size,watermark.width+o.font_size,watermark.height+o.font_size)));
        dict.replaceKey("/Resources",OH::newDictionary());
    }
    auto gs=pdf.makeIndirectObject(OH::newDictionary({{"/Type",OH::newName("/ExtGState")},{"/ca",OH::newReal(o.operation==Operation::Numbers?1:o.opacity,4)}}));
    for(size_t j=0;j<chosen.size();++j){
        int index=chosen[j]-1;progress(fn,cancel,(int)j,(int)chosen.size(),tr(L"正在添加文字"));
        auto page=pages[index];auto rect=visible_area(page);
        QPDFMatrix display(page.getMatrixForTransformations());auto visible=display.transformRectangle(rect);
        double w=visible.urx-visible.llx,h=visible.ury-visible.lly;
        Glyphs number_glyphs;const Glyphs& g=o.operation==Operation::Numbers?number_glyphs:watermark;std::string commands;
        if(o.operation==Operation::Numbers){
            int first=o.first_page;
            auto text=replace_all(o.number_format,L"{n}",std::to_wstring(o.first_number+index+1-first));
            text=replace_all(text,L"{total}",std::to_wstring((int)pages.size()-first+1));number_glyphs=glyphs(text,o.font_size);
        }
        double angle=o.operation==Operation::Numbers?0:o.text_angle;
        std::wstring position=o.operation==Operation::Numbers?(o.right?L"bottom-right":L"bottom-center"):o.position;
        double a=angle*3.141592653589793/180,c=cos(a),s=sin(a);
        auto bounds=QPDFMatrix(c,s,-s,c,0,0).transformRectangle(OH::Rectangle(g.xmin,g.ymin,g.xmax,g.ymax));
        double bw=bounds.urx-bounds.llx,bh=bounds.ury-bounds.lly;
        if(w<=0||h<=0)throw std::runtime_error(tr("页面可见区域无效"));
        double padding=std::min({24.,w*.05,h*.05}),fit=1;
        if(bw>0&&bh>0)fit=std::min({1.,(w-2*padding)/bw,(h-2*padding)/bh});
        if(fit<.999)warning(result,tr(L"部分文字超出页面，已自动缩小。"));
        bw*=fit;bh*=fit;double x=(w-bw)/2,y=(h-bh)/2;
        if(position==L"bottom-center")y=padding;
        else if(position==L"bottom-right"){x=w-padding-bw;y=padding;}
        else if(position==L"top-left"){x=padding;y=h-padding-bh;}
        else if(position==L"top-right"){x=w-padding-bw;y=h-padding-bh;}
        QPDFMatrix text(c*fit,s*fit,-s*fit,c*fit,x-fit*bounds.llx,y-fit*bounds.lly);
        // Invert the actual forward transform. Merely negating a 90-degree rotation's
        // angle uses the unswapped page dimensions and displaces text off the page.
        double det=display.a*display.d-display.b*display.c;
        if(std::abs(det)<1e-12)throw std::runtime_error(tr("页面变换矩阵无效"));
        QPDFMatrix inverse(display.d/det,-display.b/det,-display.c/det,display.a/det,
            (display.c*display.f-display.d*display.e)/det,(display.b*display.e-display.a*display.f)/det);
        commands="q\n"+inverse.unparse()+" cm\n1 0 0 1 "+num(visible.llx)+" "+num(visible.lly)+" cm\n";
        auto resources=page.getAttribute("/Resources",true);resources.mergeResources(OH::parse("<< /ExtGState << >> >>"));
        int suffix=1;auto gsname=resources.getUniqueResourceName("/ToolkitAlpha",suffix);resources.getKey("/ExtGState").replaceKey(gsname,gs);
        unsigned color=o.operation==Operation::Numbers?0x333333:o.color;
        std::string drawing=std::move(number_glyphs.path);
        if(o.operation==Operation::Watermark){
            resources.mergeResources(OH::parse("<< /XObject << >> >>"));int suffix=1;
            auto name=resources.getUniqueResourceName("/ToolkitText",suffix);resources.getKey("/XObject").replaceKey(name,shared_text);
            drawing=name+" Do\n";
        }
        commands+=gsname+" gs\n"+num(((color>>16)&255)/255.)+" "+num(((color>>8)&255)/255.)+" "+num((color&255)/255.)+" rg\n"+text.unparse()+" cm\n"+drawing+"Q\n";
        // Original content may leave graphics state altered; isolate it before appending overlay.
        page.addPageContents(pdf.newStream("q\n"),true);page.addPageContents(pdf.newStream("\nQ\n"+commands),false);
    }
}
}
