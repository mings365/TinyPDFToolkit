#define NOMINMAX
#include "document.h"
#include <qpdf/QPDFMatrix.hh>
#include <qpdf/Buffer.hh>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <utility>

namespace toolkit::detail {
namespace {
#include "standard_widths.h"
using R=OH::Rectangle;
using M=QPDFMatrix;
using std::string;
constexpr auto unsupported="不支持的绘制状态或指令";
constexpr auto bad_image="图片格式不支持或边界未对齐像素";
constexpr auto bad_font="不支持的字体或文字编码";
constexpr auto bad_vector="无法可靠裁剪跨界矢量图形";
constexpr auto complex_page="存在批注、图层或透明效果";
constexpr auto limit="超出严格裁剪资源限制";
constexpr auto invalid="文件有解析警告或输出未通过核验";
void require(bool ok,const char* reason=unsupported){
    if(!ok)throw std::runtime_error(tr(reason));
}
double checked(double x){
    require(std::isfinite(x)&&std::abs(x)<=1e8);
    return x;
}
double value(OH o){require(o.isNumber());return checked(o.getNumericValue());}
string fmt(double x){return OH::newReal(checked(x),10).unparse();}
string pair(double x,double y){return fmt(x)+" "+fmt(y);}
string matrix(const M& m){return pair(m.a,m.b)+" "+pair(m.c,m.d)+" "+pair(m.e,m.f);}
R intersect(R r,R s){
    return {std::max(r.llx,s.llx),std::max(r.lly,s.lly),std::min(r.urx,s.urx),std::min(r.ury,s.ury)};
}
bool empty(R r){return r.llx>=r.urx||r.lly>=r.ury;}
bool inside(R r,R box){return r.llx>=box.llx&&r.lly>=box.lly&&r.urx<=box.urx&&r.ury<=box.ury;}
R expand(R r,double d){return {r.llx-d,r.lly-d,r.urx+d,r.ury+d};}
string rect(R r){return pair(r.llx,r.lly)+" "+pair(r.urx-r.llx,r.ury-r.lly)+" re ";}
void orthogonal(const M& m){
    require((m.b==0&&m.c==0)||(m.a==0&&m.d==0));
    for(double x:{m.a,m.b,m.c,m.d,m.e,m.f})checked(x);
    require(std::abs(m.a*m.d-m.b*m.c)>1e-12);
}
M inverse(const M& m){
    orthogonal(m);
    double d=m.a*m.d-m.b*m.c;
    return {m.d/d,-m.b/d,-m.c/d,m.a/d,(m.c*m.f-m.d*m.e)/d,(m.b*m.e-m.a*m.f)/d};
}
struct State {
    M ctm;
    R clip;
    string fill="0 g ",stroke="0 G ",stroke_fill="0 g ";
    double width=1,cap=0,join=0,miter=10;
    OH font=OH::newNull();
    double size=0,leading=0,space=0,word=0,scale=1,rise=0;
};
// Only the predefined horizontal GB1 profile is accepted. Recreate the
// dictionary from constants; in particular no source font program or CMap
// is attached. Its Latin widths occupy CIDs 1..95, not the supported Han set.
constexpr auto song_widths="[ 1 [ 207 270 342 467 462 797 710 239 374 ] 10 [ 374 423 605 238 375 238 334 462 ] 18 26 462 27 28 238 29 31 605 32 [ 344 748 684 560 695 739 563 511 729 793 318 312 666 526 896 758 772 544 772 628 465 607 753 711 972 647 620 607 374 333 374 606 500 239 417 503 427 529 415 264 444 518 241 230 495 228 793 527 524 ] 81 [ 524 504 338 336 277 517 450 652 466 452 407 370 258 370 605 ] ]";
void check_song(OH f){
    auto children=f.getKey("/DescendantFonts");
    require(f.getKey("/BaseFont").isNameAndEquals("/STSong-Light")&&
            f.getKey("/Encoding").isNameAndEquals("/UniGB-UCS2-H")&&!f.hasKey("/ToUnicode")&&
            children.isArray()&&children.getArrayNItems()==1,bad_font);
    auto child=children.getArrayItem(0);
    require(child.isDictionary()&&child.getKey("/Subtype").isNameAndEquals("/CIDFontType0")&&
            child.getKey("/BaseFont").isNameAndEquals("/STSong-Light")&&
            !child.hasKey("/CIDToGIDMap")&&!child.hasKey("/W2")&&
            (!child.hasKey("/DW")||value(child.getKey("/DW"))==1000)&&
            (!child.hasKey("/W")||child.getKey("/W").unparseResolved()==OH::parse(song_widths).unparse()),bad_font);
    auto descriptor=child.getKey("/FontDescriptor"),info=child.getKey("/CIDSystemInfo");
    require(descriptor.isDictionary()&&!descriptor.hasKey("/FontFile")&&!descriptor.hasKey("/FontFile2")&&
            !descriptor.hasKey("/FontFile3")&&info.isDictionary()&&
            info.getKey("/Ordering").getStringValue()=="GB1"&&info.getKey("/Registry").getStringValue()=="Adobe",bad_font);
}
struct Output {
    QPDF& pdf;
    std::atomic_bool& cancel;
    OH fonts=OH::newDictionary(),images=OH::newDictionary();
    string commands;
    size_t operators=0,image_bytes=0,image_count=0;
    std::set<QPDFObjGen> active;
    void emit(string command){
        require(commands.size()+command.size()<=64u*1024*1024,limit);
        commands+="q "+command+" Q\n";
    }
    string song(){
        if(!fonts.hasKey("/Song")){
            auto desc=pdf.makeIndirectObject(OH::parse("<< /Type /FontDescriptor /FontName /STSongStd-Light /Flags 6 /FontBBox [-25 -254 1000 880] /ItalicAngle 0 /Ascent 752 /Descent -271 /CapHeight 737 /StemV 58 >>"));
            auto child=OH::parse("<< /Type /Font /Subtype /CIDFontType0 /BaseFont /STSong-Light /DW 1000 /CIDSystemInfo << /Registry (Adobe) /Ordering (GB1) /Supplement 0 >> >>");
            child.replaceKey("/FontDescriptor",desc);
            child.replaceKey("/W",OH::parse(song_widths));
            auto font=OH::parse("<< /Type /Font /Subtype /Type0 /BaseFont /STSong-Light /Encoding /UniGB-UCS2-H >>");
            font.replaceKey("/DescendantFonts",OH::newArray(std::vector<OH>{pdf.makeIndirectObject(child)}));
            fonts.replaceKey("/Song",pdf.makeIndirectObject(font));
        }
        return "/Song";
    }
    string font(int index,bool win){
        string name="/F"+std::to_string(2*index+int(win));
        if(!fonts.hasKey(name)){
            auto d=OH::newDictionary();
            d.replaceKey("/Type",OH::newName("/Font"));
            d.replaceKey("/Subtype",OH::newName("/Type1"));
            d.replaceKey("/BaseFont",OH::newName(metrics[index].name));
            if(win)d.replaceKey("/Encoding",OH::newName("/WinAnsiEncoding"));
            fonts.replaceKey(name,pdf.makeIndirectObject(d));
        }
        return name;
    }
};

// Source objects never become output resources. Interpret each invocation with
// its own inherited graphics state and clip, including repeated uses of a Form.
class Interpreter final:public OH::ParserCallbacks {
    Output& out;
    OH resources;
    State state;
    std::vector<State> saved;
    std::vector<OH> args;
    bool text=false,clipping=false;
    M text_line,tm;
    struct Segment {string op;std::vector<double> v;};
    std::vector<Segment> path;

    void count(size_t n){require(args.size()==n);}
    double n(size_t i){return value(args.at(i));}
    M transform(){count(6);return {n(0),n(1),n(2),n(3),n(4),n(5)};}
    OH resource(const char* category){
        require(args.at(0).isName());
        auto group=resources.getKey(category);
        require(group.isDictionary());
        auto obj=group.getKey(args[0].getName());
        require(!obj.isNull());
        return obj;
    }
    R local_clip() const{
        if(empty(state.clip))return {};
        return inverse(state.ctm).transformRectangle(state.clip);
    }
    void image(OH obj){
        auto d=obj.getDict();
        require(!d.hasKey("/SMask")&&!d.hasKey("/Mask")&&!d.hasKey("/Decode")&&
                !d.hasKey("/ImageMask")&&!d.hasKey("/Alternates")&&!d.hasKey("/SMaskInData")&&
                !d.hasKey("/F")&&!d.hasKey("/OPI")&&!d.hasKey("/Intent"),bad_image);
        auto cs=d.getKey("/ColorSpace");
        int channels=cs.isNameAndEquals("/DeviceRGB")?3:cs.isNameAndEquals("/DeviceGray")?1:0;
        require(channels&&value(d.getKey("/BitsPerComponent"))==8,bad_image);
        auto width=d.getKey("/Width"),height=d.getKey("/Height");
        require(width.isInteger()&&height.isInteger(),bad_image);
        int w=(int)value(width),h=(int)value(height);
        require(w>0&&h>0&&size_t(w)*h<=100000000,limit);
        R keep=intersect(local_clip(),{0,0,1,1});
        if(empty(keep))return;
        auto pixel=[](double v){
            require(std::abs(v-std::round(v))<1e-8,bad_image);
            return int(std::round(v));
        };
        int x=pixel(w*keep.llx),y=h-pixel(h*keep.ury);
        int cols=pixel(w*keep.urx)-x,rows=h-pixel(h*keep.lly)-y;
        require(cols>0&&rows>0&&x>=0&&y>=0&&x+cols<=w&&y+rows<=h,bad_image);
        auto filter=d.getKey("/Filter");
        auto filters=filter.isArray()?filter.getArrayAsVector():std::vector<OH>{filter};
        for(auto f:filters)
            require(f.isNull()||f.isNameAndEquals("/ASCII85Decode")||f.isNameAndEquals("/ASCIIHexDecode")||
                    f.isNameAndEquals("/FlateDecode")||f.isNameAndEquals("/DCTDecode"),bad_image);
        auto pixels=obj.getStreamData(qpdf_dl_all);
        require(pixels->getSize()==size_t(w)*h*channels,bad_image);
        size_t stride=size_t(cols)*channels;
        out.image_bytes+=stride*rows;
        require(out.image_bytes<=256ull*1024*1024,limit);
        string bytes;bytes.reserve(stride*rows);
        for(int i=0;i<rows;++i){
            checkpoint(out.cancel);
            bytes.append(reinterpret_cast<const char*>(pixels->getBuffer())+(size_t(i+y)*w+x)*channels,stride);
        }
        auto image=out.pdf.newStream(bytes);
        auto dict=image.getDict();
        dict.replaceKey("/Type",OH::newName("/XObject"));
        dict.replaceKey("/Subtype",OH::newName("/Image"));
        dict.replaceKey("/Width",OH::newInteger(cols));
        dict.replaceKey("/Height",OH::newInteger(rows));
        dict.replaceKey("/ColorSpace",OH::newName(channels==3?"/DeviceRGB":"/DeviceGray"));
        dict.replaceKey("/BitsPerComponent",OH::newInteger(8));
        if(d.hasKey("/Interpolate")){
            auto interpolate=d.getKey("/Interpolate");
            require(interpolate.isBool(),bad_image);
            dict.replaceKey("/Interpolate",OH::newBool(interpolate.getBoolValue()));
        }
        string name="/I"+std::to_string(++out.image_count);
        out.images.replaceKey(name,image);
        M placed=state.ctm;
        placed.concat(M(double(cols)/w,0,0,double(rows)/h,double(x)/w,double(h-y-rows)/h));
        out.emit(matrix(placed)+" cm "+name+" Do");
    }
    void invoke(){
        count(1);
        auto obj=resource("/XObject");
        require(obj.isStream()&&obj.isIndirect());
        auto d=obj.getDict();
        require(!d.hasKey("/OC")&&!d.hasKey("/Group")&&!d.hasKey("/Ref")&&!d.hasKey("/F"),complex_page);
        if(d.getKey("/Subtype").isNameAndEquals("/Image")){image(obj);return;}
        require(d.getKey("/Subtype").isNameAndEquals("/Form"));
        require(out.active.size()<24&&out.active.insert(obj.getObjGen()).second,limit);
        State child=state;
        if(d.hasKey("/Matrix")){
            auto m=d.getKey("/Matrix");require(m.isMatrix());
            child.ctm.concat(M(m.getArrayAsMatrix()));
            orthogonal(child.ctm);
        }
        auto bbox=d.getKey("/BBox");
        require(bbox.isRectangle()&&!empty(bbox.getArrayAsRectangle()));
        child.clip=intersect(child.clip,child.ctm.transformRectangle(bbox.getArrayAsRectangle()));
        Interpreter nested(out,d.hasKey("/Resources")?d.getKey("/Resources"):resources,child);
        obj.parseAsContents(&nested);
        out.active.erase(obj.getObjGen());
    }

    void show(OH token){
        auto font=state.font;
        require(token.isString()&&font.isDictionary()&&state.size>0,bad_font);
        bool song=font.getKey("/Subtype").isNameAndEquals("/Type0");
        int index=-1;
        bool win=false;
        if(song)check_song(font);
        else{
            require(font.getKey("/Subtype").isNameAndEquals("/Type1")&&!font.hasKey("/FontDescriptor")&&
                    !font.hasKey("/Widths")&&!font.hasKey("/ToUnicode"),bad_font);
            auto enc=font.getKey("/Encoding");
            win=enc.isNameAndEquals("/WinAnsiEncoding");
            require(enc.isNull()||win||enc.isNameAndEquals("/StandardEncoding"),bad_font);
            for(size_t i=0;i<std::size(metrics);++i)
                if(font.getKey("/BaseFont").isNameAndEquals(metrics[i].name))index=(int)i;
            require(index>=0,bad_font);
        }
        string run;
        M start;
        auto flush=[&](){
            if(run.empty())return;
            string cmd=state.fill+"BT "+(song?out.song():out.font(index,win))+" "+fmt(state.size)+" Tf "+
                       fmt(state.space)+" Tc "+fmt(state.word)+" Tw "+fmt(100*state.scale)+" Tz "+
                       matrix(start)+" Tm "+OH::newString(run).unparse()+" Tj ET";
            out.emit(cmd);run.clear();
        };
        // Conservative ink envelope, including overhangs. Never copy a whole
        // source string just because its origin is on the retained side.
        auto bytes=token.getStringValue();
        size_t step=song?2:1;
        require(bytes.size()%step==0,bad_font);
        for(size_t i=0;i<bytes.size();i+=step){
            checkpoint(out.cancel);
            unsigned c=static_cast<unsigned char>(bytes[i]);
            if(song){
                c=(c<<8)|static_cast<unsigned char>(bytes[i+1]);
                require(c>=0x4e00&&c<=0x9fa5,bad_font);
            }else require(c>=32&&c<=126,bad_font);
            int units=song?1000:metrics[index].advance[c-32];
            if(!song&&!win&&(c==39||c==96)){
                // StandardEncoding uses quoteright/quoteleft at these slots.
                static constexpr int quotes[]={600,600,600,600,222,278,222,278,333,333,333,333};
                units=quotes[index];
            }
            double advance=units*state.size/1000.;
            M position=state.ctm;
            position.concat(tm);
            position.translate(0,state.rise);
            double em=state.size;
            R bounds=position.transformRectangle({-.32*em*state.scale,-.36*em,
                                                   (advance+.42*em)*state.scale,1.08*em});
            require(!empty(bounds)&&state.size*state.scale>=1e-6,bad_font);
            bool keep=!empty(state.clip)&&inside(bounds,state.clip);
            if(!keep&&c!=32)require(empty(intersect(bounds,state.clip)),"裁剪线可能穿过字形");
            if(keep){
                if(run.empty())start=position;
                run.append(bytes,i,step);
            }else flush();
            tm.translate((advance+state.space+(c==32?state.word:0))*state.scale,0);
        }
        flush();
    }
    void text_op(const string& op){
        if(op=="ET"){count(0);text=false;return;}
        if(op=="Tf"){count(2);state.font=resource("/Font");state.size=n(1);return;}
        if(op=="Tm"){text_line=tm=transform();orthogonal(tm);return;}
        if(op=="Td"||op=="TD"){
            count(2);if(op=="TD")state.leading=-n(1);
            text_line.translate(n(0),n(1));tm=text_line;return;
        }
        if(op=="T*"||op=="'"){
            text_line.translate(0,-state.leading);tm=text_line;
            if(op=="T*"){count(0);return;}
        }
        count(1);
        if(op=="Tj"||op=="'")show(args[0]);
        else if(op=="TJ"){
            require(args[0].isArray());
            for(auto item:args[0].getArrayAsVector()){
                if(item.isNumber())tm.translate(-state.size*state.scale*value(item)/1000.,0);
                else show(item);
            }
        }else if(op=="TL")state.leading=n(0);
        else if(op=="Tc")state.space=n(0);
        else if(op=="Tw")state.word=n(0);
        else if(op=="Tz"){state.scale=n(0)/100;require(state.scale>=1e-6);}
        else if(op=="Ts")state.rise=n(0);
        else if(op=="Tr")require(n(0)==0);
        else require(false);
    }
    void paint(const string& op){
        count(0);
        bool box=path.size()==1&&path.front().op=="re";
        if(clipping){
            require(box&&op=="n");
            auto& v=path.front().v;
            auto area=state.ctm.transformRectangle({v[0],v[1],v[0]+v[2],v[1]+v[3]});
            state.clip=intersect(state.clip,area);
            clipping=false;
        }
        if(op=="n"||path.empty()||empty(state.clip)){path.clear();return;}
        bool stroke=op=="S"||op=="s"||op=="B"||op=="B*"||op=="b"||op=="b*";
        bool fill=op!="S"&&op!="s";
        R clip=local_clip(),bounds{1e10,1e10,-1e10,-1e10};
        string drawing;
        auto include=[&](double x,double y){
            bounds.llx=std::min(bounds.llx,x);bounds.urx=std::max(bounds.urx,x);
            bounds.lly=std::min(bounds.lly,y);bounds.ury=std::max(bounds.ury,y);
        };
        for(auto& seg:path){
            auto& v=seg.v;
            if(seg.op=="re"){include(v[0],v[1]);include(v[0]+v[2],v[1]+v[3]);}
            else for(size_t i=0;i<v.size();i+=2)include(v[i],v[i+1]);
            for(double x:v)drawing+=fmt(x)+" ";
            drawing+=seg.op+" ";
        }
        double half=state.width/2;
        require(!stroke||half>0,bad_vector);
        auto ink=expand(bounds,stroke?half*std::max(2.,state.miter):0.);
        string prefix=matrix(state.ctm)+" cm ";
        auto solid=[&](R region,const string& color){
            auto visible=intersect(region,clip);
            if(!empty(visible))out.emit(prefix+color+rect(visible)+"f");
        };
        if(empty(intersect(ink,clip))){path.clear();return;}
        if(inside(ink,clip)){
            string style=fill?state.fill:"";
            if(stroke)style+=state.stroke+fmt(state.width)+" w "+fmt(state.cap)+" J "+
                            fmt(state.join)+" j "+fmt(state.miter)+" M ";
            out.emit(prefix+style+drawing+op);
        }else if(box){
            if(fill)solid(bounds,state.fill);
            if(stroke){
                require(state.join==0&&state.miter>=2&&!empty(bounds),bad_vector);
                auto outer=expand(bounds,half),inner=expand(bounds,-half);
                if(empty(inner))solid(outer,state.stroke_fill);
                else{
                    solid({outer.llx,outer.lly,outer.urx,inner.lly},state.stroke_fill);
                    solid({outer.llx,inner.ury,outer.urx,outer.ury},state.stroke_fill);
                    solid({outer.llx,inner.lly,inner.llx,inner.ury},state.stroke_fill);
                    solid({inner.urx,inner.lly,outer.urx,inner.ury},state.stroke_fill);
                }
            }
        }else if(op=="S"&&path.size()==2&&path[0].op=="m"&&path[1].op=="l"&&state.cap==0){
            // Keep a butt-ended segment as a stroke where possible. A cut
            // through its thickness needs the intersection of its ink area.
            bool vertical=bounds.llx==bounds.urx;
            require(vertical||bounds.lly==bounds.ury,bad_vector);
            R band=bounds;
            if(vertical){band.llx-=half;band.urx+=half;}
            else{band.lly-=half;band.ury+=half;}
            R part=intersect(clip,band);
            if(!empty(part)){
                if(vertical?(part.llx==band.llx&&part.urx==band.urx):(part.lly==band.lly&&part.ury==band.ury)){
                    string a=vertical?pair(bounds.llx,part.lly):pair(part.llx,bounds.lly);
                    string b=vertical?pair(bounds.llx,part.ury):pair(part.urx,bounds.lly);
                    out.emit(prefix+state.stroke+fmt(state.width)+" w "+a+" m "+b+" l S");
                }else solid(part,state.stroke_fill);
            }
        }else require(false,bad_vector);
        path.clear();
    }
    void op(const string& name){
        if(clipping)require(name=="n");
        if(name=="g"||name=="G"||name=="rg"||name=="RG"||name=="k"||name=="K"){
            count(name=="rg"||name=="RG"?3:name=="g"||name=="G"?1:4);
            string color;
            for(size_t i=0;i<args.size();++i){require(n(i)>=0&&n(i)<=1);color+=fmt(n(i))+" ";}
            if(name[0]<'a'){
                state.stroke=color+name+" ";
                state.stroke_fill=color+(name=="RG"?"rg":name=="G"?"g":"k")+" ";
            }else state.fill=color+name+" ";
            return;
        }
        if(text){text_op(name);return;}
        if(name=="m"||name=="l"||name=="c"||name=="v"||name=="y"||name=="h"||name=="re"){
            require(path.size()<100000,limit);
            require(!path.empty()||name=="m"||name=="re");
            count(name=="h"?0:name=="c"?6:name=="m"||name=="l"?2:4);
            Segment seg{name,{}};
            for(auto item:args)seg.v.push_back(value(item));
            path.push_back(std::move(seg));return;
        }
        if(name=="W"||name=="W*"){count(0);clipping=true;return;}
        if(name=="S"||name=="s"||name=="f"||name=="F"||name=="f*"||name=="n"||
           name=="B"||name=="B*"||name=="b"||name=="b*"){paint(name);return;}
        require(path.empty());
        if(name=="q"){count(0);require(saved.size()<128,limit);saved.push_back(state);}
        else if(name=="Q"){count(0);require(!saved.empty());state=saved.back();saved.pop_back();}
        else if(name=="cm"){state.ctm.concat(transform());orthogonal(state.ctm);}
        else if(name=="BT"){count(0);text=true;text_line=tm=M();}
        else if(name=="Do")invoke();
        else if(name=="w"){count(1);state.width=n(0);require(state.width>=0);}
        else if(name=="M"){count(1);state.miter=n(0);require(state.miter>=1);}
        else if(name=="J"||name=="j"){
            count(1);require(args[0].isInteger()&&n(0)>=0&&n(0)<=2);
            (name=="J"?state.cap:state.join)=n(0);
        }else if(name=="d"){count(2);require(args[0].isArray()&&args[0].getArrayNItems()==0&&n(1)==0);}
        else require(false);
    }
public:
    Interpreter(Output& o,OH resources,State initial):out(o),resources(resources),state(initial){
        require(resources.isDictionary()||resources.isNull());
        if(resources.isDictionary()&&resources.hasKey("/ColorSpace")){
            auto cs=resources.getKey("/ColorSpace");
            require(cs.isDictionary()&&!cs.hasKey("/DefaultGray")&&!cs.hasKey("/DefaultRGB")&&!cs.hasKey("/DefaultCMYK"));
        }
    }
    void handleObject(OH obj) override{
        checkpoint(out.cancel);
        require(++out.operators<=2000000,limit);
        if(obj.isOperator()){op(obj.getOperatorValue());args.clear();}
        else{require(!obj.isInlineImage()&&args.size()<12);args.push_back(obj);}
    }
    void handleEOF() override{require(saved.empty()&&path.empty()&&args.empty()&&!text&&!clipping);}
};


// The writer may renumber objects and change stream compression. Compare the
// complete reachable graph instead of trusting page counts or substring scans.
struct Verifier {
    std::atomic_bool& cancel;
    std::map<QPDFObjGen,QPDFObjGen> seen;
    void compare(OH expected,OH saved,int depth=0){
        checkpoint(cancel);
        require(depth<128,invalid);
        if(saved.isIndirect()){
            require(expected.isIndirect(),invalid);
            auto [it,added]=seen.emplace(saved.getObjGen(),expected.getObjGen());
            if(!added){require(it->second==expected.getObjGen(),invalid);return;}
        }
        require(expected.getTypeCode()==saved.getTypeCode()||(expected.isNumber()&&saved.isNumber()),invalid);
        if(saved.isArray()){
            require(expected.getArrayNItems()==saved.getArrayNItems(),invalid);
            for(int i=0;i<saved.getArrayNItems();++i)
                compare(expected.getArrayItem(i),saved.getArrayItem(i),depth+1);
        }else if(saved.isStream()||saved.isDictionary()){
            bool stream=saved.isStream();
            if(stream){
                auto a=expected.getStreamData(),b=saved.getStreamData();
                require(a->getSize()==b->getSize()&&(!a->getSize()||
                        !std::memcmp(a->getBuffer(),b->getBuffer(),a->getSize())),invalid);
                expected=expected.getDict();saved=saved.getDict();
                require(!saved.hasKey("/Filter")||saved.getKey("/Filter").isNameAndEquals("/FlateDecode"),invalid);
            }
            auto keys=saved.getKeys(),wanted=expected.getKeys();
            if(stream)for(auto k:{"/Length","/Filter"}){keys.erase(k);wanted.erase(k);}
            require(keys==wanted,invalid);
            for(const auto& k:keys){
                require(k!="/Metadata"&&k!="/Annots"&&k!="/Names"&&k!="/Outlines"&&k!="/AcroForm"&&
                        k!="/OpenAction"&&k!="/AA"&&k!="/PieceInfo"&&k!="/EmbeddedFiles",invalid);
                compare(expected.getKey(k),saved.getKey(k),depth+1);
            }
        }else if(saved.isNumber())require(value(expected)==value(saved),invalid);
        else if(saved.isString()){
            auto data=saved.getStringValue();
            require((data=="Adobe"||data=="GB1")&&expected.getStringValue()==data,invalid);
        }else require(expected.unparseResolved()==saved.unparseResolved(),invalid);
    }
};
} // namespace

OH strict_form(QPDF& out,QPDFPageObjectHelper& page,R area,int page_number,std::atomic_bool& cancel){
    try{
        require(!empty(area));
        auto obj=page.getObjectHandle(),annots=obj.getKey("/Annots");
        require((annots.isNull()||(annots.isArray()&&annots.getArrayNItems()==0))&&
                !obj.hasKey("/Group")&&!obj.hasKey("/PresSteps"),complex_page);
        auto rotation=page.getAttribute("/Rotate",false);
        require(rotation.isNull()||(rotation.isInteger()&&rotation.getIntValue()%90==0));
        auto unit=obj.getKey("/UserUnit");
        require(unit.isNull()||(value(unit)>0&&value(unit)<=75000));
        State state;state.clip=area;
        Output clean{out,cancel};
        Interpreter parser(clean,page.getAttribute("/Resources",false),state);
        if(!obj.getKey("/Contents").isNull())page.parseContents(&parser);
        auto resources=OH::newDictionary();
        if(!clean.fonts.getKeys().empty())resources.replaceKey("/Font",clean.fonts);
        if(clean.image_count)resources.replaceKey("/XObject",clean.images);
        auto form=out.newStream(clean.commands);
        auto d=form.getDict();
        d.replaceKey("/Type",OH::newName("/XObject"));
        d.replaceKey("/Subtype",OH::newName("/Form"));
        d.replaceKey("/BBox",OH::newArray(area));
        d.replaceKey("/Resources",resources);
        M display(page.getMatrixForTransformations());
        orthogonal(display);
        d.replaceKey("/Matrix",OH::newArray(display.getAsMatrix()));
        return form;
    }catch(const Cancelled&){throw;}
    catch(const std::exception& e){
        throw std::runtime_error(string(tr("严格裁剪拒绝输出"))+" ["+std::to_string(page_number)+"] "+e.what());
    }
}

void verify_strict(QPDF& original,const std::wstring& path,std::atomic_bool& cancel){
    QPDF saved;
    saved.setSuppressWarnings(true);saved.setAttemptRecovery(false);
    saved.processFile(wide_to_utf8(path).c_str());
    auto trailer=saved.getTrailer();
    for(const auto& key:trailer.getKeys())
        require(key=="/ID"||key=="/Size"||key=="/Root",invalid);
    Verifier v{cancel};
    v.compare(original.getRoot(),saved.getRoot());
    for(auto obj:saved.getAllObjects()){
        require(v.seen.count(obj.getObjGen())!=0,invalid);
        if(!obj.isStream()||!obj.getDict().getKey("/Subtype").isNameAndEquals("/Form"))continue;
        // Re-process the serialized cell in isolation. Re-clipping must remove
        // nothing, change no samples and introduce no additional resources.
        QPDF scratch;scratch.emptyPDF();
        Output replay{scratch,cancel};
        State state;
        auto d=obj.getDict(),resources=d.getKey("/Resources");
        require(d.getKey("/BBox").isRectangle(),invalid);
        state.clip=d.getKey("/BBox").getArrayAsRectangle();
        Interpreter parser(replay,resources,state);
        obj.parseAsContents(&parser);
        auto bytes=obj.getStreamData();
        require(bytes->getSize()==replay.commands.size()&&
                (!bytes->getSize()||!std::memcmp(bytes->getBuffer(),replay.commands.data(),bytes->getSize())),invalid);
        Verifier resources_check{cancel};
        for(auto [key,rebuilt]:std::vector<std::pair<string,OH>>{{"/XObject",replay.images},{"/Font",replay.fonts}}){
            if(rebuilt.getKeys().empty())require(!resources.hasKey(key),invalid);
            else resources_check.compare(rebuilt,resources.getKey(key));
        }
    }
    require(!original.anyWarnings()&&!saved.anyWarnings(),invalid);
}
}


