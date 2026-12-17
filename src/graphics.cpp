#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <propidl.h>
#include "graphics.h"
#include "language.h"
#include <qpdf/QPDFMatrix.hh>
#include <qpdf/Buffer.hh>
#include <zlib.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <filesystem>
#include <sstream>
#include <stdexcept>

namespace toolkit {
namespace {
void check(HRESULT hr, const char* message) { if (FAILED(hr)) throw std::runtime_error(message); }
template<class T> struct Com {
    Com()=default;
    Com(const Com&)=delete;
    Com& operator=(const Com&)=delete;
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** put() { return &p; }
    T* operator->() { return p; }
};
struct Deflater {
    z_stream state{};std::string data;
    Deflater(){if(deflateInit(&state,Z_DEFAULT_COMPRESSION)!=Z_OK)throw std::runtime_error(tr("无法初始化图片压缩"));}
    Deflater(const Deflater&)=delete;
    ~Deflater(){deflateEnd(&state);}
    void append(const BYTE* input,size_t size,bool finish=false){
        state.next_in=const_cast<BYTE*>(input);state.avail_in=(uInt)size;std::array<BYTE,65536> buffer;int code;
        do {state.next_out=buffer.data();state.avail_out=(uInt)buffer.size();code=deflate(&state,finish?Z_FINISH:Z_NO_FLUSH);
            if(code!=Z_OK&&code!=Z_STREAM_END)throw std::runtime_error(tr("图片压缩失败"));
            data.append((char*)buffer.data(),buffer.size()-state.avail_out);
        }while(state.avail_in||state.avail_out==0||(finish&&code!=Z_STREAM_END));
    }
};
void set_image_data(QPDFObjectHandle stream,std::string data,bool compressed){
    stream.replaceStreamData(std::make_shared<Buffer>(std::move(data)),compressed?QPDFObjectHandle::newName("/FlateDecode"):QPDFObjectHandle::newName("/DCTDecode"),QPDFObjectHandle::newNull());
}

}

Glyphs glyphs(const std::wstring& text, double size) {
    if (text.empty() || text.size() > 2048 || !std::isfinite(size) || size <= 0 || size > 1000)
        throw std::runtime_error(tr("文字长度或字号无效"));
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) throw std::runtime_error(tr("无法创建字体绘制上下文"));
    std::unique_ptr<std::remove_pointer_t<HDC>,decltype(&DeleteDC)> own_dc(dc,DeleteDC);
    HFONT font = CreateFontW(-1024, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
        DEFAULT_PITCH, L"Microsoft YaHei");
    if (!font) throw std::runtime_error(tr("无法加载系统中文字体"));
    std::unique_ptr<std::remove_pointer_t<HFONT>,decltype(&DeleteObject)> own_font(font,DeleteObject);
    HGDIOBJ old = SelectObject(dc, font);
    struct Restore {HDC dc;HGDIOBJ old;~Restore(){SelectObject(dc,old);}}restore{dc,old};
    SetTextAlign(dc, TA_LEFT | TA_BASELINE);
    SetBkMode(dc, TRANSPARENT);
    SIZE extent{}; TEXTMETRICW metric{};
    bool ok = GetTextExtentPoint32W(dc, text.data(), (int)text.size(), &extent) && GetTextMetricsW(dc, &metric);
    ok = ok && BeginPath(dc) && TextOutW(dc, 0, 0, text.data(), (int)text.size()) && EndPath(dc);
    int count = ok ? GetPath(dc, nullptr, nullptr, 0) : -1;
    std::vector<POINT> points(count > 0 ? count : 0);
    std::vector<BYTE> types(count > 0 ? count : 0);
    if (count > 0 && GetPath(dc, points.data(), types.data(), count) != count) ok = false;
    if (!ok || count < 0) throw std::runtime_error(tr("无法生成文字矢量轮廓"));
    double scale = size / 1024.0;
    Glyphs out; out.width = extent.cx * scale; out.height = metric.tmHeight * scale;
    if(count>0){out.xmin=out.xmax=points[0].x*scale;out.ymin=out.ymax=-points[0].y*scale;
        for(auto p:points){out.xmin=std::min(out.xmin,p.x*scale);out.xmax=std::max(out.xmax,p.x*scale);out.ymin=std::min(out.ymin,-p.y*scale);out.ymax=std::max(out.ymax,-p.y*scale);}}
    std::ostringstream s; s.imbue(std::locale::classic()); s.precision(8);
    for (int i = 0; i < count; ++i) {
        BYTE kind = types[i] & ~PT_CLOSEFIGURE;
        if (kind == PT_MOVETO) s << points[i].x * scale << ' ' << -points[i].y * scale << " m\n";
        else if (kind == PT_LINETO) s << points[i].x * scale << ' ' << -points[i].y * scale << " l\n";
        else if (kind == PT_BEZIERTO) {
            if (i + 2 >= count) throw std::runtime_error(tr("字体曲线数据无效"));
            for (int j = 0; j < 3; ++j) s << points[i+j].x * scale << ' ' << -points[i+j].y * scale << ' ';
            s << "c\n"; i += 2;
        } else throw std::runtime_error(tr("未知字体轮廓类型"));
        if (types[i] & PT_CLOSEFIGURE) s << "h\n";
    }
    s << "f*\n"; out.path = s.str(); return out;
}

ImageForm image_form(QPDF& pdf, const std::wstring& path, std::atomic_bool& cancel, size_t remaining) {
    Com<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_IWICImagingFactory, (void**)factory.put()), tr("无法创建 Windows 图片解码器"));
    Com<IWICBitmapDecoder> decoder;
    check(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnLoad, decoder.put()), tr("无法读取图片，支持 JPEG 和 PNG"));
    GUID container{}; check(decoder->GetContainerFormat(&container), tr("图片容器无效"));
    if (container != GUID_ContainerFormatJpeg && container != GUID_ContainerFormatPng)
        throw std::runtime_error(tr("仅支持 JPEG 和 PNG 图片"));
    Com<IWICBitmapFrameDecode> frame; check(decoder->GetFrame(0, frame.put()), tr("图片没有有效画面"));
    UINT w = 0, h = 0; check(frame->GetSize(&w, &h), tr("无法读取图片尺寸"));
    if (!w || !h || uint64_t(w) * h > 100000000)
        throw std::runtime_error(tr("图片尺寸无效或超过一亿像素限制"));
    int orientation = 1;
    Com<IWICMetadataQueryReader> metadata;
    if (SUCCEEDED(frame->GetMetadataQueryReader(metadata.put()))) {
        PROPVARIANT value{};
        if (SUCCEEDED(metadata->GetMetadataByName(L"/app1/ifd/{ushort=274}", &value))) {
            if (value.vt == VT_UI2) orientation = value.uiVal;
            PropVariantClear(&value);
        }
    }
    if (orientation < 1 || orientation > 8) orientation = 1;
    double dpiX = 96, dpiY = 96; frame->GetResolution(&dpiX, &dpiY);
    if (!std::isfinite(dpiX) || dpiX < 1 || dpiX > 100000) dpiX = 96;
    if (!std::isfinite(dpiY) || dpiY < 1 || dpiY > 100000) dpiY = 96;
    WICPixelFormatGUID format{}; check(frame->GetPixelFormat(&format), tr("图片像素格式无效"));
    auto image = pdf.newStream(""); auto dict = image.getDict();
    dict.replaceKey("/Type", QPDFObjectHandle::newName("/XObject"));
    dict.replaceKey("/Subtype", QPDFObjectHandle::newName("/Image"));
    bool pass = container == GUID_ContainerFormatJpeg && orientation == 1 &&
        (format == GUID_WICPixelFormat24bppBGR || format == GUID_WICPixelFormat24bppRGB || format == GUID_WICPixelFormat8bppGray);
    size_t data_bytes=0;
    if (pass) {
        if(std::filesystem::file_size(path)>remaining)throw std::runtime_error(tr("图片文件过大，请分批处理"));
        std::ifstream file(std::filesystem::path(path), std::ios::binary);
        if (!file) throw std::runtime_error(tr("无法打开 JPEG 文件"));
        std::string bytes((std::istreambuf_iterator<char>(file)), {});
        if (bytes.empty() || file.bad()) throw std::runtime_error(tr("JPEG 读取失败"));
        data_bytes=bytes.size();set_image_data(image,std::move(bytes),false);
        dict.replaceKey("/ColorSpace", QPDFObjectHandle::newName(format == GUID_WICPixelFormat8bppGray ? "/DeviceGray" : "/DeviceRGB"));
    } else {
        Com<IWICFormatConverter> converter;
        check(factory->CreateFormatConverter(converter.put()), tr("无法创建图片格式转换器"));
        check(converter->Initialize(frame.p, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
            nullptr, 0, WICBitmapPaletteTypeCustom), tr("无法转换图片颜色空间"));
        bool transpose=orientation>=5;
        UINT ow=transpose?h:w,oh=transpose?w:h;
        std::vector<BYTE> pixels(transpose?size_t(w)*h*4:size_t(w)*4),rgb(size_t(ow)*3),alpha(ow);
        if(transpose)check(converter->CopyPixels(nullptr,w*4,(UINT)pixels.size(),pixels.data()),tr("图片像素解码失败"));
        Deflater rgb_data,alpha_data;bool transparent=false;
        for(UINT y=0;y<oh;++y){
            if(cancel)throw std::runtime_error(tr("任务已取消"));
            if(!transpose){WICRect rect{0,(INT)((orientation==3||orientation==4)?h-1-y:y),(INT)w,1};
                check(converter->CopyPixels(&rect,w*4,(UINT)pixels.size(),pixels.data()),tr("图片像素解码失败"));}
            for(UINT x=0;x<ow;++x){UINT sx=x,sy=0;
                switch(orientation){
                case 2:case 3:sx=w-1-x;break;
                case 5:sx=y;sy=x;break;
                case 6:sx=y;sy=h-1-x;break;
                case 7:sx=w-1-y;sy=h-1-x;break;
                case 8:sx=w-1-y;sy=x;break;
                }
                auto src=(size_t(sy)*w+sx)*4;std::copy_n(pixels.data()+src,3,rgb.data()+size_t(x)*3);alpha[x]=pixels[src+3];transparent|=alpha[x]!=255;
            }
            rgb_data.append(rgb.data(),rgb.size());alpha_data.append(alpha.data(),alpha.size());
            if(rgb_data.data.size()+(transparent?alpha_data.data.size():0)>remaining)
                throw std::runtime_error(tr("图片集合压缩后超过 256 MiB，请分批处理"));
        }
        rgb_data.append(nullptr,0,true);alpha_data.append(nullptr,0,true);
        if(transpose)std::swap(dpiX,dpiY);
        w=ow;h=oh;
        data_bytes=rgb_data.data.size()+(transparent?alpha_data.data.size():0);
        if(data_bytes>remaining)throw std::runtime_error(tr("图片集合压缩后超过 256 MiB，请分批处理"));
        set_image_data(image,std::move(rgb_data.data),true);
        dict.replaceKey("/ColorSpace",QPDFObjectHandle::newName("/DeviceRGB"));
        if(transparent){
            auto mask=pdf.newStream();set_image_data(mask,std::move(alpha_data.data),true);auto md=mask.getDict();
            md.replaceKey("/Type",QPDFObjectHandle::newName("/XObject"));
            md.replaceKey("/Subtype",QPDFObjectHandle::newName("/Image"));
            md.replaceKey("/Width",QPDFObjectHandle::newInteger(w));
            md.replaceKey("/Height",QPDFObjectHandle::newInteger(h));
            md.replaceKey("/BitsPerComponent",QPDFObjectHandle::newInteger(8));
            md.replaceKey("/ColorSpace",QPDFObjectHandle::newName("/DeviceGray"));
            dict.replaceKey("/SMask",mask);
        }
    }
    if (cancel) throw std::runtime_error(tr("任务已取消"));
    dict.replaceKey("/Width",QPDFObjectHandle::newInteger(w));dict.replaceKey("/Height",QPDFObjectHandle::newInteger(h));
    dict.replaceKey("/BitsPerComponent",QPDFObjectHandle::newInteger(8));
    double pw=w*72/dpiX,ph=h*72/dpiY;
    auto form=pdf.newStream(QPDFMatrix(pw,0,0,ph,0,0).unparse()+" cm /Image Do\n");
    auto fd=form.getDict();fd.replaceKey("/Type",QPDFObjectHandle::newName("/XObject"));
    fd.replaceKey("/Subtype",QPDFObjectHandle::newName("/Form"));
    fd.replaceKey("/BBox",QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(0,0,pw,ph)));
    fd.replaceKey("/Resources",QPDFObjectHandle::newDictionary({{"/XObject",QPDFObjectHandle::newDictionary({{"/Image",image}})}}));
    return {form,pw,ph,data_bytes};
}
}
