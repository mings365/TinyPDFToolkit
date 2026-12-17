"""Integration tests. All inputs/outputs are disposable generated fixtures under build/."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'.deps/test-packages'))
from PIL import Image, ImageChops
from pypdf import PdfReader, PdfWriter
from pypdf.generic import ArrayObject, DictionaryObject, NameObject, NumberObject, ByteStringObject
from reportlab.pdfgen import canvas

EXE=Path(os.environ.get('PDFTOOLKIT_EXE',ROOT/'bin/Tiny PDF Toolkit.exe'))
QPDF=Path(os.environ.get('QPDF_VALIDATOR',ROOT/'.deps/validator/qpdf.exe')) # Developer-only independent validator.

PDFTOPPM=Path(os.environ.get('PDFTOPPM') or shutil.which('pdftoppm') or str(Path(os.environ['USERPROFILE'])/'.cache/codex-runtimes/codex-primary-runtime/dependencies/native/poppler/Library/bin/pdftoppm.exe'))

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()

from strict_cases import StrictCases

class ToolkitTests(StrictCases,unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.root=Path(tempfile.mkdtemp(prefix='regression-',dir=ROOT/'build'))
        cls.base=cls.root/'原始 文档 & [一].pdf'
        def document(path,prefix):
            c=canvas.Canvas(str(path),pagesize=(400,600))
            for i in range(1,9):
                c.bookmarkPage('p'+str(i))
                if i in (1,5):c.addOutlineEntry(f'{prefix} chapter {i}','p'+str(i),0)
                if i in (2,3,6):c.addOutlineEntry(f'{prefix} section {i}','p'+str(i),1)
                c.setFillColorRGB(.1,.3,.8);c.rect(20,40,60,140,fill=1)
                c.setFillColorRGB(0,0,0);c.drawString(100,300,f'{prefix} PAGE {i}')
                if i==1:c.acroForm.textfield(name=prefix+'_field',x=100,y=100,width=150,height=25,value='editable')
                if i==2:c.linkRect('go to first','p1',(100,350,200,375),relative=0)
                c.showPage()
            c.save()
        document(cls.base,'A');cls.other=cls.root/'second.pdf';document(cls.other,'B')
        cls.geometry=cls.root/'geometry.pdf';w=PdfWriter(clone_from=cls.base)
        w.pages[1].rotate(90);w.pages[3].rotate(180);w.pages[3][NameObject('/UserUnit')]=NumberObject(2)
        w.pages[5].mediabox=ArrayObject([NumberObject(v) for v in [-10,20,390,620]])
        w.pages[5].cropbox=ArrayObject([NumberObject(v) for v in [50,40,350,580]])
        w.write(cls.geometry)
        cls.encrypted=cls.root/'encrypted.pdf';w=PdfWriter(clone_from=cls.base);w.encrypt('known-secret','owner-secret',algorithm='AES-256');w.write(cls.encrypted)
        cls.password=cls.root/'password.txt';cls.password.write_text('known-secret\n',encoding='utf8')
        cls.signed=cls.root/'signed.pdf';w=PdfWriter(clone_from=cls.base)
        sig=DictionaryObject({NameObject('/Type'):NameObject('/Sig'),NameObject('/ByteRange'):ArrayObject([NumberObject(0),NumberObject(1),NumberObject(2),NumberObject(3)]),NameObject('/Contents'):ByteStringObject(b'fake-test-signature')})
        w._root_object[NameObject('/FixtureSignature')]=w._add_object(sig);w.write(cls.signed)
        cls.jpg=cls.root/'photo.jpg';Image.new('RGB',(80,120),(10,80,200)).save(cls.jpg)
        cls.gray=cls.root/'gray.jpg';Image.new('L',(100,50),128).save(cls.gray)
        cls.cmyk=cls.root/'cmyk.jpg';Image.new('CMYK',(100,50),(0,128,128,0)).save(cls.cmyk)
        cls.png=cls.root/'透明图片.png';Image.new('RGBA',(100,60),(255,0,0,128)).save(cls.png)
        cls.exif=cls.root/'exif.jpg';im=Image.new('RGB',(40,80),(0,255,0));exif=Image.Exif();exif[274]=6;im.save(cls.exif,exif=exif)
        cls.bad=cls.root/'invalid.png';cls.bad.write_text('not an image')
        cls.originals={p:sha(p) for p in [cls.base,cls.other,cls.geometry,cls.encrypted,cls.jpg,cls.gray,cls.cmyk,cls.png,cls.exif]}
        print('Disposable test workspace:',cls.root,flush=True)

    def setUp(self):
        self.work=self.root/self._testMethodName;self.work.mkdir();self.counter=0

    def invoke(self,op,*extra,inputs=None,output=None,code=0,exe=EXE,env=None):
        self.counter+=1;output=Path(output or self.work/f'out-{self.counter}.pdf')
        args=[str(exe),'--cli','--language','zh','--operation',op]
        for p in (inputs or [self.base]):args+=['--input',str(p)]
        args+=['--output',str(output),*map(str,extra)]
        p=subprocess.run(args,capture_output=True,timeout=45,env=env)
        self.assertEqual(p.returncode,code,(args,p.stdout.decode('utf8','replace'),p.stderr.decode('utf8','replace')))
        result=json.loads(p.stdout)
        self.assertNotIn('known-secret',p.stdout.decode());self.assertNotIn('owner-secret',p.stdout.decode())
        if code==0:self.assertEqual(result['failed'],0,result)
        return output,result

    def validate(self,p):
        r=PdfReader(p);self.assertGreater(len(r.pages),0)
        if QPDF.exists():
            # The old external validator lacks long-path awareness; validate an identical short-path copy.
            checkpath=Path(p)
            if len(str(checkpath))>240:
                checkpath=self.work/'validator-copy.pdf';shutil.copy2(p,checkpath)
            run=subprocess.run([str(QPDF),'--check',str(checkpath)],capture_output=True,timeout=30)
            self.assertEqual(run.returncode,0,run.stderr.decode('utf8','replace'))
        return r

    def test_01_rotate_odd_even_and_range(self):
        for parity,expected in [('odd',[90,90,90,180,90,0,90,0]),('even',[0,180,0,270,0,90,0,90])]:
            p,_=self.invoke('rotate','--parity',parity,inputs=[self.geometry]);r=self.validate(p)
            self.assertEqual([p.rotation for p in r.pages],expected)
        p,_=self.invoke('rotate','--pages','2-6','--parity','odd','--angle','270',inputs=[self.geometry])
        self.assertEqual([pg.rotation for pg in PdfReader(p).pages],[0,90,270,180,270,0,0,0])

    def test_02_extract_spaces_and_order(self):
        p,_=self.invoke('extract','--pages',' 3, 1-2 ');r=self.validate(p)
        self.assertEqual(len(r.pages),3);self.assertIn('PAGE 3',r.pages[0].extract_text())
        destinations=[]
        def walk(nodes):
            for node in nodes:
                if isinstance(node,list):walk(node)
                else:destinations.append(r.get_destination_page_number(node))
        walk(r.outline);self.assertTrue(destinations);self.assertTrue(all(0<=n<3 for n in destinations))

    def test_03_delete(self):
        p,_=self.invoke('delete','--pages','2, 4-6');r=self.validate(p)
        self.assertEqual(len(r.pages),4);self.assertEqual([p.extract_text().strip().splitlines()[0] for p in r.pages],['A PAGE 1','A PAGE 3','A PAGE 7','A PAGE 8'])
        self.assertIn('A_field',r.get_fields())

    def test_04_reverse(self):
        p,_=self.invoke('reverse');r=self.validate(p)
        self.assertIn('PAGE 8',r.pages[0].extract_text());self.assertIn('PAGE 1',r.pages[-1].extract_text())
        self.assertIn('A_field',r.get_fields())

    def test_05_merge_nested_outlines_and_forms(self):
        p,_=self.invoke('merge',inputs=[self.base,self.other]);r=self.validate(p)
        self.assertEqual(len(r.pages),16);self.assertEqual(len(r.outline),4)
        self.assertEqual(r.get_destination_page_number(r.outline[0]),0)
        self.assertEqual(r.get_destination_page_number(r.outline[2]),8)
        self.assertIsInstance(r.outline[1],list);self.assertEqual(r.outline[1][0].title,'A chapter 1')
        self.assertEqual(r.get_destination_page_number(r.outline[3][1][0]),9)
        self.assertEqual(set(r.get_fields()),{'A_field','B_field'})

    def test_06_merge_options(self):
        p,_=self.invoke('merge','--no-filename-bookmarks','--no-preserve-bookmarks',inputs=[self.base,self.other]);self.assertEqual(PdfReader(p).outline,[])

    def test_07_split(self):
        _,r=self.invoke('split',output=self.work);self.assertEqual(r['succeeded'],8)
        for p in r['outputs']:self.assertEqual(len(self.validate(p).pages),1)

    def test_08_split_groups(self):
        _,r=self.invoke('split','--pages','1-3; 5,7-8',output=self.work);self.assertEqual(r['succeeded'],2)
        self.assertEqual([len(PdfReader(p).pages) for p in r['outputs']],[3,3])

    def test_09_decrypt_batch_and_password(self):
        _,r=self.invoke('decrypt','--password-file',self.password,inputs=[self.base,self.encrypted],output=self.work)
        self.assertEqual(r['succeeded'],2)
        for p in r['outputs']:self.assertFalse(self.validate(p).is_encrypted)

    def test_10_wrong_password_batch_failure(self):
        _,r=self.invoke('decrypt',inputs=[self.base,self.encrypted],output=self.work,code=2)
        self.assertEqual(r['succeeded'],1);self.assertEqual(r['failed'],1)

    def test_11_booklet_and_padding(self):
        three=self.work/'three.pdf';w=PdfWriter();reader=PdfReader(self.base)
        for pg in reader.pages[:3]:w.add_page(pg)
        w.write(three);p,_=self.invoke('booklet','--lines',inputs=[three]);r=self.validate(p)
        self.assertEqual(len(r.pages),2)
        forms=r.pages[0]['/Resources']['/XObject'];self.assertEqual(len(forms),1)
        self.assertAlmostEqual(float(r.pages[0].mediabox.width),841.8898,places=2)
        self.assertIn(b' Do',r.pages[0].get_contents().get_data())

    def test_12_nup_geometry_annotations(self):
        for n,expected in [(2,4),(4,2)]:
            p,_=self.invoke('nup','--nup',n,'--margin-mm','8','--portrait','--no-enlarge',inputs=[self.geometry]);r=self.validate(p)
            self.assertEqual(len(r.pages),expected);self.assertAlmostEqual(float(r.pages[0].mediabox.width),595.2756,places=2)
            self.assertTrue(r.pages[0].get('/Annots'));self.assertTrue(r.get_fields())
            forms=r.pages[0]['/Resources']['/XObject'];second=list(forms.values())[1].get_object()
            self.assertIn('/Matrix',second);self.assertNotEqual(list(second['/Matrix']),[1,0,0,1,0,0])
            matrices=[];current=None
            for operands,operator in r.pages[0].get_contents().operations:
                if operator==b'cm':current=list(map(float,operands))
                if operator==b'Do':matrices.append((str(operands[0]),current))
            name,placement=matrices[1];fm=list(map(float,forms[name].get_object()['/Matrix']))
            def apply(m,x,y):return (m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5])
            corners=[apply(placement,*apply(fm,x,y)) for x,y in [(100,350),(100,375),(200,350),(200,375)]]
            expected=[min(p[0] for p in corners),min(p[1] for p in corners),max(p[0] for p in corners),max(p[1] for p in corners)]
            link=next(a.get_object() for a in r.pages[0]['/Annots'] if a.get_object().get('/Subtype')=='/Link')
            # Placement matrices are serialized with limited decimal precision; allow
            # 0.005 PDF points (under 0.002 mm) when reconstructing their product.
            for actual,want in zip(link['/Rect'],expected):self.assertAlmostEqual(float(actual),want,delta=.005)

    def test_13_numbers(self):
        p,_=self.invoke('numbers','--first-page','2','--first-number','10','--right','--number-format','第 {n} 页 / 共 {total} 页',inputs=[self.geometry]);r=self.validate(p)
        self.assertEqual(len(r.pages),8)
        self.assertNotIn(b'ToolkitAlpha',r.pages[0].get_contents().get_data())
        for pg in r.pages[1:]:self.assertIn(b'ToolkitAlpha',pg.get_contents().get_data())

    def test_14_watermark_unicode_escape_and_scope(self):
        p,_=self.invoke('watermark','--text','中文 (签证) \\ watermark','--pages','2-7','--parity','even','--opacity','.35','--text-angle','30','--position','top-right','--color','2080A0',inputs=[self.geometry]);r=self.validate(p)
        for i,pg in enumerate(r.pages,1):self.assertEqual(b'ToolkitAlpha' in pg.get_contents().get_data(),i in (2,4,6))
        self.assertIn('A_field',r.get_fields())

    def test_15_images_alpha_gray_cmyk_exif(self):
        p,_=self.invoke('images','--portrait',inputs=[self.jpg,self.png,self.gray,self.cmyk,self.exif]);r=self.validate(p)
        self.assertEqual(len(r.pages),5)
        def image(page):
            form=next(iter(page['/Resources']['/XObject'].values())).get_object()
            return next(iter(form['/Resources']['/XObject'].values())).get_object()
        self.assertEqual(image(r.pages[0]).get_data(),self.jpg.read_bytes())
        self.assertIn('/SMask',image(r.pages[1]));self.assertEqual(image(r.pages[2])['/ColorSpace'],'/DeviceGray')
        self.assertEqual((image(r.pages[4])['/Width'],image(r.pages[4])['/Height']),(80,40))
        p,_=self.invoke('images','--image-original-size',inputs=[self.jpg,self.png]);r=self.validate(p)
        self.assertNotAlmostEqual(float(r.pages[0].mediabox.width),595.2756)

    def test_16_invalid_image_is_atomic(self):
        p,_=self.invoke('images',inputs=[self.jpg,self.bad],code=2);self.assertFalse(p.exists())

    def test_17_existing_output_and_input_protection(self):
        target=self.work/'existing.pdf';target.write_bytes(b'untouched')
        self.invoke('rotate',output=target,code=2);self.assertEqual(target.read_bytes(),b'untouched')
        self.invoke('rotate','--overwrite',output=target);self.validate(target)
        original=sha(self.base);self.invoke('rotate','--overwrite',output=self.base,code=2);self.assertEqual(sha(self.base),original)
        alias=self.work/'hardlink.pdf';os.link(self.base,alias);self.invoke('rotate','--overwrite',output=alias,code=2);self.assertEqual(sha(self.base),original)

    def test_18_output_collision_preflight(self):
        (self.work/(self.base.stem+'_page_4.pdf')).write_bytes(b'keep')
        self.invoke('split',output=self.work,code=2)
        self.assertEqual(len(list(self.work.glob('*.pdf'))),1)

    def test_19_cancel(self):
        for n in [0,1,3,9,15]:
            p,r=self.invoke('rotate','--cancel-after',n,code=3);self.assertTrue(r['cancelled']);self.assertFalse(p.exists())
        self.assertFalse(list(self.work.glob('.pdf-toolkit-*')))

    def test_20_invalid_rules(self):
        for rule in ['0','9','1,','1-','1,,2','1;2','1,1','1,2-3,3','1 2','abc','999999999999999999']:
            with self.subTest(rule=rule):p,_=self.invoke('rotate','--pages',rule,code=2);self.assertFalse(p.exists())
        self.invoke('delete','--pages','1-8',code=2)
        self.invoke('rotate',inputs=[self.base,self.other],code=2)
        self.invoke('merge',inputs=[self.base],code=2)

    def test_21_invalid_parameters(self):
        for extra in [('--angle','45'),('--nup','3'),('--font-size','0'),('--opacity','nan'),('--margin-mm','-1'),('--unknown','x'),('--color','FF'),('--position','nonsense')]:
            with self.subTest(extra=extra):self.invoke('watermark',*extra,code=2)

    def test_22_signed_input(self):
        p,r=self.invoke('rotate',inputs=[self.signed],code=2);self.assertFalse(p.exists());self.assertTrue(r['errors'])
        _,r=self.invoke('rotate','--allow-signed',inputs=[self.signed]);self.assertTrue(r['warnings'])

    def test_23_standalone_without_payload(self):
        isolated=self.work/'standalone';isolated.mkdir();exe=isolated/'Tiny PDF Toolkit.exe';shutil.copy2(EXE,exe)
        env=os.environ.copy();env['PATH']=str(Path(os.environ['SystemRoot'])/'System32')
        p,_=self.invoke('rotate',exe=exe,env=env);self.validate(p)
        self.assertEqual([p.name for p in isolated.iterdir()],['Tiny PDF Toolkit.exe'])

    def test_24_long_unicode_path(self):
        folder=self.work
        for i in range(6):folder=folder/('长路径-'+str(i)+'-'+'x'*35)
        folder.mkdir(parents=True);source=folder/'输入.pdf';shutil.copy2(self.base,source)
        p,_=self.invoke('rotate',inputs=[source],output=folder/'输出.pdf');self.validate(p)

    def test_25_no_original_modified(self):
        for p,expected in self.originals.items():self.assertEqual(sha(p),expected)

    def test_26_rendered_numbers_and_watermark_fit(self):
        pop=PDFTOPPM
        if not pop.exists():self.skipTest('Set PDFTOPPM to Poppler pdftoppm.exe for visual regression')
        def render(path,page,name):
            prefix=self.work/name
            run=subprocess.run([str(pop),'-cropbox','-f',str(page),'-singlefile','-scale-to','700','-png',str(path),str(prefix)],capture_output=True,timeout=30)
            self.assertEqual(run.returncode,0,run.stderr.decode('utf8','replace'))
            return Image.open(prefix.with_suffix('.png')).convert('RGB')
        numbers,_=self.invoke('numbers','--right',inputs=[self.geometry])
        watermark,_=self.invoke('watermark','--text','中文 (签证) watermark','--text-angle','30','--position','top-right',inputs=[self.geometry])
        for page in [2,4,6]:
            original=render(self.geometry,page,f'original{page}')
            for kind,path in [('numbers',numbers),('watermark',watermark)]:
                im=render(path,page,f'{kind}{page}');diff=ImageChops.difference(original,im)
                bounds=diff.getbbox();self.assertIsNotNone(bounds,(kind,page))
                x0,y0,x1,y1=bounds
                self.assertGreater(x0,3);self.assertGreater(y0,3);self.assertLess(x1,im.width-3);self.assertLess(y1,im.height-3)
                if kind=='numbers':self.assertGreater(x0,im.width*.5);self.assertGreater(y0,im.height*.8)

    def test_27_removed_page_fields_and_preserved_links(self):
        p,_=self.invoke('delete','--pages','1');r=self.validate(p)
        self.assertFalse(r.get_fields())
        p,_=self.invoke('merge',inputs=[self.base,self.other]);r=PdfReader(p)
        for page_index,target in [(1,0),(9,8)]:
            link=next(a.get_object() for a in r.pages[page_index]['/Annots'] if a.get_object().get('/Subtype')=='/Link')
            dest=link.get('/Dest') or link['/A']['/D']
            self.assertEqual(dest[0].idnum,r.pages[target].indirect_reference.idnum)

    def test_28_encrypted_mutation_keeps_password(self):
        p,_=self.invoke('rotate','--password-file',self.password,inputs=[self.encrypted]);r=PdfReader(p)
        self.assertTrue(r.is_encrypted);self.assertTrue(r.decrypt('known-secret'))
        self.assertEqual([pg.rotation for pg in r.pages],[90]*8)

    def test_29_native_gui_component_integration(self):
        native=ROOT/'build/ui_selftest.exe'
        self.assertTrue(native.exists(),'Build native GUI tests: python build.py --tests')
        target=self.work/'native.pdf'
        result=subprocess.run([str(native),str(self.base),str(target),str(self.encrypted)],capture_output=True,timeout=40)
        self.assertEqual(result.returncode,0,result.stdout.decode('utf8','replace')+result.stderr.decode('utf8','replace'))
        self.assertIn(b'104 layouts',result.stdout)
        self.assertEqual([p.rotation for p in PdfReader(target).pages],[0,0,90,0,90,0,90,0])
        self.assertFalse(list(self.work.glob('.pdf-toolkit-*')))

    def test_31_booklet_cropbox_fills_a4(self):
        # Reproduce a cropped spread whose TrimBox still covers both halves.
        # Full-page colors expose any hidden half that leaks into the result.
        spread=self.work/'spread.pdf';c=canvas.Canvas(str(spread),pagesize=(841.8898,595.2756))
        for i in range(4):
            c.setFillColorRGB(1,0,0);c.rect(0,0,420.9449,595.2756,fill=1,stroke=0)
            c.setFillColorRGB(0,0,1);c.rect(420.9449,0,420.9449,595.2756,fill=1,stroke=0)
            c.showPage()
        c.save();w=PdfWriter();reader=PdfReader(spread)
        for i,page in enumerate(reader.pages):
            page.cropbox.lower_left=(420.9449 if i%2==0 else 0,0)
            page.cropbox.upper_right=(841.8898 if i%2==0 else 420.9449,595.2756)
            page.trimbox=page.mediabox;w.add_page(page)
        cropped=self.work/'cropped.pdf';w.write(cropped)
        for op,colors in [('booklet',[(255,0,0),(0,0,255)]),('nup',[(0,0,255),(255,0,0)])]:
            target,_=self.invoke(op,inputs=[cropped]);r=self.validate(target)
            self.assertEqual(len(r.pages),2)
            page=r.pages[0];self.assertAlmostEqual(float(page.mediabox.width),841.8898,places=3)
            self.assertAlmostEqual(float(page.mediabox.height),595.2756,places=3)
            for f in page['/Resources']['/XObject'].values():
                bbox=f.get_object()['/BBox'];self.assertAlmostEqual(float(bbox[2]-bbox[0]),420.9449,places=3)
            pop=PDFTOPPM
            prefix=self.work/(op+'-crop')
            run=subprocess.run([str(pop),'-f','1','-singlefile','-scale-to','1000','-png',str(target),str(prefix)],capture_output=True,timeout=20)
            self.assertEqual(run.returncode,0,run.stderr)
            im=Image.open(prefix.with_suffix('.png')).convert('RGB')
            for side,color in enumerate(colors):
                for fx,fy in [(0.05,.05),(.95,.05),(.05,.95),(.95,.95),(.5,.5)]:
                    self.assertEqual(im.getpixel((int((side+fx)*im.width/2),int(fy*im.height))),color)

    def default_invoke(self,op,inputs,extra=(),code=0):
        args=[str(EXE),'--cli','--language','zh','--operation',op]
        for source in inputs:args+=['--input',str(source)]
        run=subprocess.run(args+list(map(str,extra)),capture_output=True,timeout=45)
        r=json.loads(run.stdout);self.assertEqual(run.returncode,code,(args,r,run.stderr))
        return r

    def test_32_default_editable_output_and_input_protection(self):
        source=self.work/'original.pdf';shutil.copy2(self.base,source);original=sha(source)
        r=self.default_invoke('rotate',[source]);self.assertEqual(r['outputs'],[str(source.with_stem('original_output'))])
        self.assertEqual([p.rotation for p in PdfReader(r['outputs'][0]).pages],[90]*8)
        self.assertEqual(sha(source),original)
        r=self.default_invoke('reverse',[source],['--output-name','custom.pdf'])
        self.assertEqual(Path(r['outputs'][0]).name,'custom.pdf')
        self.default_invoke('rotate',[source],['--output-name','{name}.pdf','--overwrite'],code=2)
        self.default_invoke('rotate',[source],['--output-name','../bad.pdf'],code=2)
        self.assertEqual(sha(source),original)
        self.default_invoke('rotate',[source],code=2) # Existing result is protected.

    def test_33_folder_batch_all_independent_tools(self):
        sources=self.work/'sources';sources.mkdir()
        for name in ['doc10.pdf','doc2.pdf']:shutil.copy2(self.base,sources/name)
        (sources/'ignore.txt').write_text('unrelated')
        nested=sources/'nested';nested.mkdir();shutil.copy2(self.other,nested/'other.pdf')
        for op in ['decrypt','extract','split','delete','rotate','reverse','booklet','nup','numbers','watermark']:
            dest=self.work/op;dest.mkdir();extra=['--batch-output']
            if op=='delete':extra+=['--pages','1']
            _,r=self.invoke(op,*extra,inputs=[sources],output=dest)
            self.assertEqual(r['succeeded'],16 if op=='split' else 2,(op,r))
            if op!='split':self.assertEqual([Path(p).name for p in r['outputs']],['doc2_output.pdf','doc10_output.pdf'])
            for p in r['outputs']:self.validate(p)
        dest=self.work/'recursive';dest.mkdir()
        _,r=self.invoke('rotate','--batch-output','--recursive',inputs=[sources,sources/'doc2.pdf'],output=dest)
        self.assertEqual(r['succeeded'],3) # Explicit duplicate is removed.
        dest=self.work/'aggregate';dest.mkdir()
        _,r=self.invoke('merge','--batch-output',inputs=[sources],output=dest)
        self.assertEqual(r['succeeded'],1);self.assertEqual(len(PdfReader(r['outputs'][0]).pages),16)

    def test_34_batch_collisions_partial_errors_and_split_custom(self):
        a=self.work/'a';b=self.work/'b';dest=self.work/'dest'
        for p in [a,b,dest]:p.mkdir()
        for p in [a,b]:shutil.copy2(self.base,p/'same.pdf')
        self.invoke('rotate','--batch-output',inputs=[a,b],output=dest,code=2)
        self.assertFalse(list(dest.iterdir()))
        self.invoke('rotate','--batch-output','--output-name','fixed.pdf',inputs=[a,b],output=dest,code=2)
        bad=self.work/'bad.pdf';bad.write_bytes(b'invalid pdf')
        _,r=self.invoke('rotate','--batch-output',inputs=[a/'same.pdf',bad],output=dest,code=2)
        self.assertEqual((r['succeeded'],r['failed']),(1,1))
        self.assertEqual(Path(r['outputs'][0]).name,'same_output.pdf')
        r=self.default_invoke('split',[a/'same.pdf'],['--output-name','custom.pdf','--pages','1-3;4-8'])
        self.assertEqual([Path(p).name for p in r['outputs']],['custom_part_1.pdf','custom_part_2.pdf'])
        self.assertEqual([len(PdfReader(p).pages) for p in r['outputs']],[3,5])
        self.assertFalse(list(self.work.rglob('.pdf-toolkit-*')))

    def test_35_booklet_order_with_eleven_pages(self):
        source=self.work/'eleven.pdf';w=PdfWriter()
        for p in PdfReader(self.base).pages:w.add_page(p)
        for p in PdfReader(self.other).pages[:3]:w.add_page(p)
        w.write(source);target,_=self.invoke('booklet',inputs=[source]);r=self.validate(target)
        expected=[['A PAGE 1'],['A PAGE 2','B PAGE 3'],['B PAGE 2','A PAGE 3'],['A PAGE 4','B PAGE 1'],['A PAGE 8','A PAGE 5'],['A PAGE 6','A PAGE 7']]
        self.assertEqual(len(r.pages),6)
        for page,want in zip(r.pages,expected):
            actual=[line for line in page.extract_text().splitlines() if ' PAGE ' in line]
            self.assertEqual(actual,want)

    def test_36_explicit_number_font_36(self):
        a,_=self.invoke('numbers','--font-size','9');b,_=self.invoke('numbers','--font-size','36')
        self.assertNotEqual(PdfReader(a).pages[0].get_contents().get_data(),PdfReader(b).pages[0].get_contents().get_data())

    def test_37_missing_inputs_continue_independent_batch(self):
        source=self.work/'valid.pdf';shutil.copy2(self.base,source)
        r=self.default_invoke('rotate',[source,self.work/'missing.pdf'],code=2)
        self.assertEqual((r['succeeded'],r['failed']),(1,1));self.assertEqual(Path(r['outputs'][0]),self.work/'valid_output.pdf')
        r=self.default_invoke('merge',[source,self.work/'missing.pdf'],code=2)
        self.assertEqual(r['succeeded'],0);self.assertEqual(r['outputs'],[])
        r=self.default_invoke('rotate',[self.work/'missing.pdf'],code=2);self.assertEqual(r['failed'],1)

    def test_38_batch_output_defaults_and_overrides(self):
        sources=[]
        for folder,name in [('a','one'),('b','two')]:
            d=self.work/folder;d.mkdir();p=d/(name+'.pdf');shutil.copy2(self.base,p);sources.append(p)
        r=self.default_invoke('rotate',sources)
        self.assertEqual([Path(p) for p in r['outputs']],[p.parent/'output'/(p.stem+'_output.pdf') for p in sources])
        r=self.default_invoke('rotate',sources,['--batch-output','--output','{dir}','--output-name','{name}_custom.pdf'])
        self.assertEqual([Path(p) for p in r['outputs']],[p.with_stem(p.stem+'_custom') for p in sources])
        dest=self.work/'custom/deeper';r=self.default_invoke('reverse',sources,['--batch-output','--output',dest])
        self.assertTrue(all(Path(p).parent==dest for p in r['outputs']))
        r=self.default_invoke('split',[sources[0]],['--pages','1-2;3-8','--output-name','split.pdf'])
        self.assertTrue(all(Path(p).parent==sources[0].parent for p in r['outputs']))
        # A folder with one supported file is a single-file task.
        folder=self.work/'single-folder';folder.mkdir();shutil.copy2(self.base,folder/'input.pdf')
        r=self.default_invoke('rotate',[folder]);self.assertEqual(Path(r['outputs'][0]),folder/'input_output.pdf')
        Path(r['outputs'][0]).unlink()
        (folder/'output').mkdir();shutil.copy2(self.base,folder/'output/ignored.pdf')
        # Recursion never re-ingests the standard generated-output directory.
        r=self.default_invoke('rotate',[folder],['--recursive','--output-name','{name}_second.pdf'])
        self.assertEqual(r['succeeded'],1)
        # Existing hardlink aliases to ANY input are still protected globally.
        target=sources[0].parent/'output/one_alias.pdf';os.link(sources[1],target)
        r=self.default_invoke('rotate',sources,['--output-name','{name}_alias.pdf','--overwrite'],code=2)
        self.assertEqual(r['succeeded'],0)

    def test_39_clipped_widgets_and_links(self):
        source=self.work/'spread.pdf';c=canvas.Canvas(str(source),pagesize=(800,600))
        for i in range(2):
            c.drawString(500,300,'VISIBLE '+str(i))
            for name,x in [('hidden',50),('edge',350),('inside',500)]:
                c.acroForm.textfield(name=f'{name}-{i}',x=x,y=100,width=100,height=30,value=name.upper(),forceBorder=True)
            c.linkURL('https://example.com',(350,200,450,230),relative=0)
            c.showPage()
        c.save();w=PdfWriter(clone_from=source)
        for p in w.pages:p.cropbox.lower_left=(400,0);p.cropbox.upper_right=(800,600)
        cropped=self.work/'cropped.pdf';w.write(cropped)
        target,r=self.invoke('nup',inputs=[cropped]);pdf=self.validate(target)
        self.assertEqual(set(pdf.get_fields()),{'inside-0','inside-1'})
        self.assertTrue(any('静态' in warning for warning in r['warnings']))
        page=pdf.pages[0];half=float(page.mediabox.width)/2
        for i,a in enumerate(page['/Annots']):
            obj=a.get_object();rect=list(map(float,obj['/Rect']));self.assertGreaterEqual(rect[0],0);self.assertLessEqual(rect[2],half*2)
            if obj.get('/Subtype')=='/Link':self.assertLessEqual(rect[2]-rect[0],50)
        prefix=self.work/'render';p=subprocess.run([str(PDFTOPPM),'-f','1','-singlefile','-scale-to','1000','-png',str(target),str(prefix)],capture_output=True,timeout=20)
        self.assertEqual(p.returncode,0,p.stderr)
        self.assertNotIn('HIDDEN',page.extract_text())
        # Fully hidden widgets produce no annotations at all and no reappearing appearance.
        w=PdfWriter(clone_from=cropped)
        for page in w.pages:
            page[NameObject('/Annots')]=ArrayObject([a for a in page['/Annots'] if a.get_object().get('/T','').startswith('hidden')])
        hidden=self.work/'only-hidden.pdf';w.write(hidden);target,_=self.invoke('booklet',inputs=[hidden]);pdf=self.validate(target)
        self.assertFalse(pdf.get_fields())
        self.assertTrue(all(not p.get('/Annots') for p in pdf.pages))

    def test_40_all_exif_orientations_and_compressed_png(self):
        import io
        from PIL import ImageOps
        image=Image.new('RGB',(48,80));image.paste((255,20,30),(0,0,24,40));image.paste((10,220,50),(24,0,48,40));image.paste((20,30,230),(0,40,24,80));image.paste((250,210,30),(24,40,48,80))
        paths=[]
        for orientation in range(1,9):
            p=self.work/f'exif-{orientation}.jpg';exif=Image.Exif();exif[274]=orientation;image.save(p,quality=95,subsampling=0,exif=exif);paths.append(p)
        target,_=self.invoke('images',inputs=paths);pdf=self.validate(target)
        for page,p in zip(pdf.pages,paths):
            form=next(iter(page['/Resources']['/XObject'].values())).get_object();obj=next(iter(form['/Resources']['/XObject'].values())).get_object()
            if obj['/Filter']=='/DCTDecode':actual=Image.open(io.BytesIO(obj.get_data())).convert('RGB')
            else:actual=Image.frombytes('RGB',(int(obj['/Width']),int(obj['/Height'])),obj.get_data())
            expected=ImageOps.exif_transpose(Image.open(p)).convert('RGB');self.assertEqual(actual.size,expected.size)
            for x,y in [(5,5),(actual.width-6,5),(5,actual.height-6),(actual.width-6,actual.height-6)]:
                self.assertTrue(all(abs(a-b)<8 for a,b in zip(actual.getpixel((x,y)),expected.getpixel((x,y)))))
        target,_=self.invoke('images',inputs=[self.png]);page=PdfReader(target).pages[0];form=next(iter(page['/Resources']['/XObject'].values())).get_object();obj=next(iter(form['/Resources']['/XObject'].values())).get_object()
        self.assertEqual(obj['/Filter'],'/FlateDecode');self.assertEqual(obj['/SMask']['/Filter'],'/FlateDecode')

    def test_41_visible_area_stamping(self):
        if not PDFTOPPM.exists():self.skipTest('Poppler required')
        for angle in [0,90,270]:
            writer=PdfWriter(clone_from=self.base)
            page=writer.pages[0];page.cropbox=ArrayObject([NumberObject(n) for n in [-400,-600,800,1200]])
            page.rotate(angle);page[NameObject('/UserUnit')]=NumberObject(2)
            source=self.work/f'crop-{angle}.pdf';writer.write(source)
            for op,extra in [('numbers',[]),('watermark',['--position','bottom-right'])]:
                output,_=self.invoke(op,'--pages','1',*extra,inputs=[source]);self.validate(output)
                images=[]
                for label,pdf in [('before',source),('after',output)]:
                    prefix=self.work/f'{op}-{angle}-{label}'
                    subprocess.run([str(PDFTOPPM),'-f','1','-singlefile','-scale-to','600','-png',str(pdf),str(prefix)],check=True,capture_output=True,timeout=30)
                    images.append(Image.open(prefix.with_suffix('.png')).convert('RGB'))
                bounds=ImageChops.difference(*images).getbbox();self.assertIsNotNone(bounds,(op,angle))
                self.assertGreater(bounds[0],0);self.assertGreater(bounds[1],0)
                self.assertLess(bounds[2],images[0].width);self.assertLess(bounds[3],images[0].height)
        writer=PdfWriter(clone_from=self.base);writer.pages[0].cropbox=ArrayObject([NumberObject(n) for n in [500,700,600,800]])
        invalid=self.work/'invisible.pdf';writer.write(invalid)
        for op in ['numbers','watermark']:
            out,_=self.invoke(op,'--pages','1',inputs=[invalid],code=2);self.assertFalse(out.exists())

    def test_42_numbering_scope_and_batch(self):
        for extra in [[],['--parity','odd']]:
            out,result=self.invoke('numbers','--pages','1','--first-page','2',*extra,code=2)
            self.assertFalse(out.exists());self.assertEqual(result['succeeded'],0)
        output,_=self.invoke('numbers','--first-page','4','--first-number','1')
        pages=PdfReader(output).pages
        for i,page in enumerate(pages):self.assertEqual(b'ToolkitAlpha' in page.get_contents().get_data(),i>=3)
        short=self.work/'short.pdf';writer=PdfWriter();writer.add_page(PdfReader(self.base).pages[0]);writer.write(short)
        dest=self.work/'batch';_,result=self.invoke('numbers','--batch-output','--pages','1-2','--parity','even','--first-page','2',inputs=[short,self.base],output=dest,code=2)
        self.assertEqual(result['succeeded'],1);self.assertEqual(result['failed'],1)
        self.assertFalse((dest/'short_output.pdf').exists());self.assertTrue((dest/(self.base.stem+'_output.pdf')).exists())

    def test_43_language_diagnostics(self):
        for lang,expected in [('en','Page number exceeds'),('zh','页码超出文档范围')]:
            output=self.work/f'{lang}.pdf'
            args=[str(EXE),'--cli','--language',lang,'--operation','rotate','--input',str(self.base),'--output',str(output),'--pages','999']
            process=subprocess.run(args,capture_output=True,timeout=30)
            self.assertEqual(process.returncode,2);result=json.loads(process.stdout)
            self.assertIn(expected,' '.join(result['errors']));self.assertFalse(output.exists())
        output,result=self.invoke('booklet','--language','en')
        self.assertTrue(result['warnings']);self.assertTrue(all(not any('\u4e00'<=c<='\u9fff' for c in text) for text in result['warnings']))
        self.validate(output)

    def test_44_cut_pages_rendered_order(self):
        if not PDFTOPPM.exists():self.skipTest('Poppler required')
        source=self.work/'quadrants.pdf';c=canvas.Canvas(str(source),pagesize=(400,600))
        for color,box in [((1,0,0),(0,300,200,300)),((0,1,0),(200,300,200,300)),((0,0,1),(0,0,200,300)),((1,1,0),(200,0,200,300))]:
            c.setFillColorRGB(*color);c.rect(*box,fill=1,stroke=0)
        c.showPage();c.save()
        def render(pdf,page,name,dpi=36):
            prefix=self.work/name;subprocess.run([str(PDFTOPPM),'-f',str(page),'-singlefile','-r',str(dpi),'-png',str(pdf),str(prefix)],capture_output=True,check=True,timeout=30)
            return Image.open(prefix.with_suffix('.png')).convert('RGB')
        for angle in [0,90,180,270]:
            writer=PdfWriter(clone_from=source);writer.pages[0].rotate(angle);writer.pages[0][NameObject('/UserUnit')]=NumberObject(2)
            rotated=self.work/f'rotated{angle}.pdf';writer.write(rotated);original=render(rotated,1,f'original{angle}',72) # Poppler ignores source UserUnit; explicitly match its physical scale.
            for horizontal in [False,True]:
                for reverse in [False,True]:
                    extra=(['--cut-horizontal'] if horizontal else [])+(['--cut-reverse'] if reverse else [])
                    output,result=self.invoke('cut',*extra,inputs=[rotated]);pdf=self.validate(output);self.assertEqual(len(pdf.pages),2)
                    for half in range(2):
                        side=1-half if reverse else half
                        width,height=original.size
                        box=(0,side*height//2,width,(side+1)*height//2) if horizontal else (side*width//2,0,(side+1)*width//2,height)
                        expected=original.crop(box);actual=render(output,half+1,f'cut-{angle}-{horizontal}-{reverse}-{half}')
                        self.assertEqual(actual.size,expected.size)
                        self.assertIsNone(ImageChops.difference(actual,expected).getbbox(),(angle,horizontal,reverse,half))

    def test_45_cut_selection_batch_and_bookmarks(self):
        output,_=self.invoke('cut','--pages','2-4','--parity','even')
        pdf=self.validate(output);self.assertEqual(len(pdf.pages),10)
        self.assertIn('A PAGE 1',pdf.pages[0].extract_text())
        self.assertIn('A PAGE 3',pdf.pages[3].extract_text());self.assertIn('A PAGE 5',pdf.pages[6].extract_text())
        self.assertTrue(pdf.outline);self.assertTrue(pdf.get_fields())
        dest=self.work/'batch';_,result=self.invoke('cut','--batch-output','--cut-horizontal','--cut-reverse','--pages','1',inputs=[self.base,self.other],output=dest)
        self.assertEqual(result['succeeded'],2)
        for path in result['outputs']:self.assertEqual(len(self.validate(path).pages),9)
        output,_=self.invoke('cut','--pages','999',code=2);self.assertFalse(output.exists())
        output,_=self.invoke('cut','--cancel-after','1',code=3);self.assertFalse(output.exists())
        self.assertFalse(list(self.work.glob('.pdf-toolkit-*.tmp')))

    def test_46_cut_cropped_pages_and_annotations(self):
        if not PDFTOPPM.exists():self.skipTest('Poppler required')
        writer=PdfWriter(clone_from=self.geometry);writer.pages[5].rotate(90);source=self.work/'cropped.pdf';writer.write(source)
        output,_=self.invoke('cut','--pages','6',inputs=[source]);self.assertEqual(len(self.validate(output).pages),9)
        def render(pdf,page,name):
            prefix=self.work/name;subprocess.run([str(PDFTOPPM),'-cropbox','-f',str(page),'-singlefile','-r','36','-png',str(pdf),str(prefix)],capture_output=True,check=True,timeout=30)
            return Image.open(prefix.with_suffix('.png')).convert('RGB')
        original=render(source,6,'crop-original');width,height=original.size
        for half in range(2):
            actual=render(output,6+half,f'crop-half-{half}');expected=original.crop((half*width//2,0,(half+1)*width//2,height))
            self.assertEqual(actual.size,expected.size);self.assertIsNone(ImageChops.difference(actual,expected).getbbox())
        output,result=self.invoke('cut','--pages','1')
        pdf=self.validate(output);self.assertFalse(pdf.get_fields());self.assertTrue(any('静态' in text for text in result['warnings']))
        for page in pdf.pages[:2]:
            for ref in page.get('/Annots',[]):
                rect=ref.get_object()['/Rect'];self.assertGreaterEqual(float(rect[0]),0);self.assertGreaterEqual(float(rect[1]),0)
                self.assertLessEqual(float(rect[2]),float(page.mediabox.width));self.assertLessEqual(float(rect[3]),float(page.mediabox.height))

    def test_47_single_file_output_location(self):
        for op in ['cut','split','rotate','reverse','numbers','watermark','extract','delete','booklet','nup','decrypt','images']:
            for folder_input in [False,True]:
                directory=self.work/f'{op}-{folder_input}';directory.mkdir()
                source=directory/('source.jpg' if op=='images' else 'source.pdf');shutil.copy2(self.jpg if op=='images' else self.base,source)
                extra=['--pages','1'] if op=='delete' else []
                result=self.default_invoke(op,[directory if folder_input else source],extra)
                self.assertTrue(result['outputs'],(op,folder_input))
                self.assertTrue(all(Path(path).parent==directory for path in result['outputs']),(op,folder_input,result))
                self.assertFalse((directory/'output').exists())
        version=subprocess.run([str(EXE),'--version'],capture_output=True,timeout=10)
        self.assertEqual(version.stdout.decode().strip(),'Tiny PDF Toolkit 1.3')

    def test_30_embedded_notices(self):
        p=subprocess.run([str(EXE),'--licenses'],capture_output=True,timeout=10)
        self.assertEqual(p.returncode,0);self.assertIn(b'Apache License',p.stdout);self.assertIn(b'GCC RUNTIME LIBRARY EXCEPTION',p.stdout)

    def test_48_labels_follow_content(self):
        from pypdf.generic import TextStringObject
        source=self.work/'labels.pdf'
        w=PdfWriter(clone_from=self.base)
        nums=ArrayObject()
        for start,style,prefix,number in [(0,'/r','',1),(2,'/D','Body-',5),(6,None,'Appendix',1)]:
            label=DictionaryObject({NameObject('/P'):TextStringObject(prefix),NameObject('/St'):NumberObject(number)})
            if style:label[NameObject('/S')]=NameObject(style)
            nums.extend([NumberObject(start),label])
        w._root_object[NameObject('/PageLabels')]=DictionaryObject({NameObject('/Nums'):nums})
        w.write(source)
        labels=['i','ii','Body-5','Body-6','Body-7','Body-8','Appendix','Appendix']
        original=PdfReader(source)
        self.assertEqual(original.page_labels,labels)
        for op,extra,order in [('reverse',[],list(range(7,-1,-1))),('extract',['--pages','7,4,2'],[6,3,1]),
                               ('delete',['--pages','2,4-6'],[0,2,6,7])]:
            target,_=self.invoke(op,*extra,inputs=[source])
            pdf=self.validate(target)
            self.assertEqual(pdf.page_labels,[labels[i] for i in order])
            self.assertEqual([pg.extract_text() for pg in pdf.pages],[original.pages[i].extract_text() for i in order])
        _,parts=self.invoke('split','--pages','3,1;5-6',inputs=[source],output=self.work)
        self.assertEqual([self.validate(p).page_labels for p in parts['outputs']],[['Body-5','i'],['Body-7','Body-8']])

    def test_49_encrypted_output_contract(self):
        for op in ['cut','booklet','nup','merge','split','rotate','decrypt','extract']:
            inputs=[self.base,self.encrypted] if op=='merge' else [self.encrypted]
            dest=self.work/op if op in ['split','decrypt'] else self.work/(op+'.pdf')
            if not dest.suffix:dest.mkdir()
            _,r=self.invoke(op,'--password-file',self.password,inputs=inputs,output=dest)
            expected=op in ['rotate','extract']
            self.assertEqual(r['output_encrypted'],[expected]*len(r['outputs']))
            self.assertEqual(any('无密码保护' in text for text in r['warnings']),not expected and op!='decrypt')
            alerts=[d['input'] for d in r['diagnostics'] if d['code']=='OUTPUT_UNENCRYPTED']
            self.assertEqual(alerts,[str(self.encrypted)] if not expected and op!='decrypt' else [])
            for path in r['outputs']:
                pdf=PdfReader(path)
                self.assertEqual(pdf.is_encrypted,expected)
                if expected:self.assertTrue(pdf.decrypt('known-secret'))
                else:self.validate(path)

    def test_50_clipping_disclosure(self):
        src=self.work/'spread.pdf'
        c=canvas.Canvas(str(src),pagesize=(400,400))
        c.drawString(20,200,'LEFTMARK');c.drawString(300,200,'RIGHTMARK');c.save()
        for op in ['nup','booklet','cut']:
            output,r=self.invoke(op,inputs=[src])
            self.assertTrue(any('请勿用于脱敏' in w for w in r['warnings']))
            self.assertIn('CLIPPED_CONTENT_RETAINED',[d['code'] for d in r['diagnostics']])
            self.validate(output)
        half,_=self.invoke('extract','--pages','1',inputs=[output])
        page=self.validate(half).pages[0]
        self.assertEqual(float(page.mediabox.width),200)
        # An explicit regression check for the documented vector-clipping semantics.
        forms=page['/Resources']['/XObject']
        self.assertTrue(any(b'RIGHTMARK' in f.get_object().get_data() for f in forms.values()))

    def test_51_planning_and_color(self):
        for flags in [[],['--batch-output']]:
            folder=self.work/('new' if flags else 'legacy');folder.mkdir()
            _,r=self.invoke('decrypt',*flags,'--output-name','receipt.PDF',output=folder)
            self.assertEqual(Path(r['outputs'][0]).name,'receipt.PDF')
            _,r=self.invoke('split',*flags,'--output-name','{name}_part.pdf','--pages','3',output=folder)
            self.assertEqual(Path(r['outputs'][0]).name,self.base.stem+'_part_part_1.pdf')
            self.invoke('split',*flags,'--output-name','../invalid.pdf',output=folder,code=2)
            self.invoke('split',*flags,'--output-name','notes.txt',output=folder,code=2)
        target=self.work/'notes.txt';target.write_bytes(b'keep')
        self.invoke('rotate','--overwrite',output=target,code=2)
        self.assertEqual(target.read_bytes(),b'keep')
        for bad in ['0x1234','+12345',' 12345','-12345','12zabc']:
            target,_=self.invoke('watermark','--color',bad,code=2);self.assertFalse(target.exists())

    def test_52_warning_sources_and_language(self):
        sources=[]
        for folder in ['one','two']:
            dest=self.work/folder/'same.pdf';dest.parent.mkdir()
            shutil.copyfile(self.encrypted,dest);sources.append(dest)
        result=self.default_invoke('cut',sources,['--language','en','--password-file',str(self.password)])
        for code in ['CLIPPED_CONTENT_RETAINED','OUTPUT_UNENCRYPTED']:
            items=[i for i in result['diagnostics'] if i['code']==code]
            self.assertEqual([Path(i['input']) for i in items],sources)
            self.assertTrue(all(i['message'].isascii() for i in items))
        self.assertEqual(result['output_encrypted'],[False,False])

if __name__=='__main__':
    import platform
    from importlib.metadata import version
    from datetime import datetime
    strict='--release' in sys.argv
    (ROOT/'build').mkdir(exist_ok=True)
    if strict:
        for path in [EXE, QPDF, PDFTOPPM, ROOT/'build/ui_selftest.exe']:
            if not path.is_file():raise SystemExit(f'Release validation requires {path}')
        sys.path.insert(0,str(ROOT))
        from tools.audit_pe import inspect
        from build import TOOL
        pe=inspect(EXE)
        def identify(*command):
            return subprocess.check_output(command,stderr=subprocess.STDOUT,timeout=15).decode('utf8','replace').splitlines()[0]
        metadata={'date':datetime.now().astimezone().isoformat(timespec='seconds'),
                  'os':platform.platform(),'python':platform.python_version(),
                  'packages':{name:version(name) for name in ['Pillow','pypdf','reportlab','cryptography']},
                  'compiler':identify(TOOL/'bin/g++.exe','--version'),
                  'qpdf':identify(QPDF,'--version'),'poppler':identify(PDFTOPPM,'-v'),
                  'application':identify(EXE,'--version'),'pe':pe,
                  'inputs_sha256':{f.relative_to(ROOT).as_posix():sha(f)
                      for folder in ['src','tools','tests'] for f in sorted((ROOT/folder).glob('*')) if f.is_file()}}
        metadata['inputs_sha256']['build.py']=sha(ROOT/'build.py')
        metadata['inputs_sha256']['ui_selftest.exe']=sha(ROOT/'build/ui_selftest.exe')
    suite=unittest.defaultTestLoader.loadTestsFromTestCase(ToolkitTests)
    result=unittest.TextTestRunner(verbosity=2).run(suite)
    report={'tests_run':result.testsRun,'failures':len(result.failures),'errors':len(result.errors),
        'skipped':len(result.skipped),'passed':result.wasSuccessful(),'binary_sha256':sha(EXE),
        'fixture_directory':str(getattr(ToolkitTests,'root','')),'independent_qpdf_validator':QPDF.exists()}
    report['release_mode']=strict
    if strict:
        report.update(metadata)
        report['passed']=result.wasSuccessful() and not result.skipped and result.testsRun>0
    (ROOT/'build/verification.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8')
    sys.exit(0 if report['passed'] else 1)

