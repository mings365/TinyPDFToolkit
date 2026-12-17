#pragma once
#include "toolkit.h"
#include "language.h"
#include <stdexcept>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <map>

namespace toolkit::detail {
using OH=QPDFObjectHandle;
struct Cancelled:std::runtime_error {Cancelled():std::runtime_error(tr("任务已取消")) {}};
void checkpoint(std::atomic_bool& c);
void progress(const Progress& fn,std::atomic_bool& c,int done,int total,const std::wstring& message);
void warning(Result& r,const std::wstring& s);
void diagnostic(Result&,const Diagnostic&);
void collect(QPDF& pdf,Result& r);
struct Outline {std::string title;QPDFObjGen page;std::vector<OH> tail;std::vector<Outline> children;int state=0;};
using PageMap=std::map<QPDFObjGen,OH>;
int attach_outlines(QPDF& pdf,OH parent,const std::vector<Outline>& nodes,const PageMap& pages,bool fit=false);
OH outline_root(QPDF& pdf);
void rebuild(QPDF& pdf,const std::vector<Outline>& tree,const PageMap& pages,bool fit=false);
std::vector<Outline> snapshot(QPDF& pdf);
void remap_labels(QPDF& input,QPDF& output,const std::vector<int>& selected,std::atomic_bool& cancel);
void subset(QPDF& pdf,const std::vector<int>& selected,const Options& o,Result& result,std::atomic_bool& cancel);
QPDFPageObjectHelper blank_page(QPDF& pdf,double w,double h);
void place(QPDF& pdf,QPDFPageObjectHelper& page,OH form,const std::string& name,OH::Rectangle rect,bool enlarge);
OH strict_form(QPDF&,QPDFPageObjectHelper&,OH::Rectangle,int,std::atomic_bool&);
void verify_strict(QPDF&,const std::wstring&,std::atomic_bool&);
void cut_pages(QPDF& in,QPDF& out,const Options& o,std::atomic_bool& cancel,const Progress& fn,Result& result);
void impose(QPDF& in,QPDF& out,const Options& o,std::atomic_bool& cancel,const Progress& fn,Result& r);
void stamp(QPDF& pdf,const Options& o,std::atomic_bool& cancel,const Progress& fn,Result& result);
}
