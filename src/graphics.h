#pragma once
#include "toolkit.h"
#include <qpdf/QPDF.hh>
namespace toolkit {
struct Glyphs { std::string path; double width = 0; double height = 0; double xmin=0,ymin=0,xmax=0,ymax=0; };
Glyphs glyphs(const std::wstring&, double size);
struct ImageForm { QPDFObjectHandle form; double width; double height; size_t data_bytes; };
ImageForm image_form(QPDF&, const std::wstring&, std::atomic_bool&, size_t remaining);
}
