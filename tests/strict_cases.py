"""Integration coverage for strict cropping. All probes use disposable PDFs."""
from pathlib import Path
import subprocess
from PIL import Image, ImageChops
from reportlab.pdfgen import canvas
from pypdf import PdfReader, PdfWriter
from pypdf.generic import NameObject, NumberObject, ArrayObject, DecodedStreamObject

STRICT=('--crop-mode','strict')
LEFT=(*STRICT,'--cut-half','first')

class StrictCases:
    def spread(self, nested=False, crop=False, rotate=0):
        raw=self.work/'raw.pdf'
        c=canvas.Canvas(str(raw),pagesize=(400,300))
        c.bookmarkPage('s');c.addOutlineEntry('INDEXSECRET','s')
        if nested:c.beginForm('SECRETNAME',0,0,400,300)
        c.drawString(20,250,'LEFTTOKEN')
        c.drawString(255,250,'RIGHTTOKEN')
        c.setFillColorRGB(0,0,1);c.rect(20,180,65,35,fill=1,stroke=0)
        c.setFillColorRGB(1,0,0);c.rect(280,180,65,35,fill=1,stroke=0)
        c.setLineWidth(4);c.line(40,100,320,100)
        if nested:
            c.endForm();c.doForm('SECRETNAME')
        c.showPage();c.save()
        w=PdfWriter(clone_from=raw)
        if crop:w.pages[0].cropbox.upper_right=(200,300)
        if rotate:w.pages[0].rotate(rotate)
        w.add_metadata({'/Subject':'METASECRET'})
        w.add_attachment('HIDDEN.txt',b'ATTACHSECRET')
        source=self.work/'source.pdf';w.write(source)
        return source

    def objects(self,path,reextracted=False):
        pdf=self.validate(path)
        self.assertNotIn('/Prev',pdf.trailer)
        for key in ['/AcroForm','/Outlines','/Names','/Metadata','/OpenAction','/OCProperties']:
            self.assertNotIn(key,pdf.root_object)
        self.assertNotIn('/Info',pdf.trailer)
        if not reextracted:self.assertFalse(pdf.xref_objStm)
        data=bytearray(path.read_bytes())
        for gen,items in pdf.xref.items():
            for number in items:
                if not number or gen==65535:continue
                obj=pdf.get_object(number)
                if hasattr(obj,'get_data'):data.extend(obj.get_data())
        for number in pdf.xref_objStm:
            obj=pdf.get_object(number)
            data.extend(str(obj).encode())
        for forbidden in [b'INDEXSECRET',b'METASECRET',b'ATTACHSECRET',b'SECRETNAME',b'HIDDEN.txt']:
            self.assertNotIn(forbidden,data)
        return pdf,bytes(data)

    def render_crop(self,path,dpi=144,page=1):
        from shutil import which
        import os
        PDFTOPPM=os.environ.get('PDFTOPPM') or which('pdftoppm')
        prefix=self.work/'rendered'
        subprocess.run([PDFTOPPM,'-cropbox','-singlefile','-f',str(page),'-r',str(dpi),'-png',path,prefix],
                       check=True,capture_output=True,timeout=20)
        with Image.open(prefix.with_suffix('.png')) as result:return result.convert('RGB')

    def test_53_strict_half_no_hidden_text_or_paths(self):
        source=self.spread()
        out,r=self.invoke('cut',*LEFT,inputs=[source])
        pdf,streams=self.objects(out)
        self.assertEqual(len(pdf.pages),1)
        self.assertIn('LEFTTOKEN',pdf.pages[0].extract_text())
        self.assertNotIn(b'RIGHTTOKEN',streams)
        self.assertNotIn(b'280 180 65 35',streams)
        self.assertNotIn(b'320 100 l',streams)
        self.assertIn(b'200 100 l',streams)
        self.assertEqual([d['code'] for d in r['diagnostics']],['STRICT_CROP'])
        for dpi in [144,288]:
            src=self.render_crop(source,dpi)
            expected=src.crop((0,0,src.width//2,src.height))
            self.assertIsNone(ImageChops.difference(expected,self.render_crop(out,dpi)).getbbox())
        right,_=self.invoke('cut',*STRICT,'--cut-half','second',inputs=[source])
        pdf,streams=self.objects(right)
        self.assertIn('RIGHTTOKEN',pdf.pages[0].extract_text())
        self.assertNotIn(b'LEFTTOKEN',streams)
        self.assertNotIn(b'40 100 m',streams)

    def test_54_strict_imposition(self):
        source=self.spread(crop=True)
        for op,flags in [('booklet',[]),('nup',[]),('nup',['--nup','4','--lines'])]:
            out,r=self.invoke(op,*STRICT,*flags,inputs=[source])
            pdf,streams=self.objects(out)
            self.assertIn('LEFTTOKEN',pdf.pages[0].extract_text())
            self.assertNotIn(b'RIGHTTOKEN',streams)
            self.assertNotIn(b'320 100 l',streams)
            fast,log=self.invoke(op,'--crop-mode','visual',*flags,inputs=[source])
            self.assertIn('CLIPPED_CONTENT_RETAINED',[i['code'] for i in log['diagnostics']])
            actual=self.render_crop(out)
            diff=ImageChops.difference(self.render_crop(fast),actual).getbbox()
            if flags and diff:
                # At 144 dpi, placement gives x=2*(111.25985+200*.99213)=619.37.
                # Compare against an actual physically shortened stroke below.
                self.assertTrue(diff[0]>=619 and diff[2]<=620 and diff[1]>=392 and diff[3]<=402,diff)
            else:self.assertIsNone(diff)
            ref=self.work/'exact.pdf'
            c=canvas.Canvas(str(ref),pagesize=(200,300))
            c.drawString(20,250,'LEFTTOKEN')
            c.setFillColorRGB(0,0,1);c.rect(20,180,65,35,fill=1,stroke=0)
            c.setLineWidth(4);c.line(40,100,200,100);c.save()
            reference,_=self.invoke(op,*flags,inputs=[ref])
            self.assertIsNone(ImageChops.difference(self.render_crop(reference),actual).getbbox())

    def test_55_strict_nested_form_and_second_extraction(self):
        source=self.spread(nested=True)
        both,_=self.invoke('cut',*STRICT,inputs=[source])
        pdf,_=self.objects(both)
        self.assertEqual(len(pdf.pages),2)
        for i,(keep,drop) in enumerate([('LEFTTOKEN','RIGHTTOKEN'),('RIGHTTOKEN','LEFTTOKEN')],1):
            part,_=self.invoke('extract','--pages',i,inputs=[both])
            single,data=self.objects(part,reextracted=True)
            self.assertIn(keep,single.pages[0].extract_text());self.assertNotIn(drop.encode(),data)
        reversed_half,_=self.invoke('cut',*LEFT,'--cut-reverse',inputs=[source])
        self.assertNotIn(b'LEFTTOKEN',self.objects(reversed_half)[1])

    def test_56_strict_rotations_and_axis(self):
        for angle in [0,90,180,270]:
            src=self.spread(rotate=angle)
            flags=['--cut-horizontal'] if angle in [90,270] else []
            out,_=self.invoke('cut',*LEFT,*flags,inputs=[src])
            pdf,data=self.objects(out)
            a=self.render_crop(src)
            expected=a.crop((0,0,a.width,a.height//2) if flags else (0,0,a.width//2,a.height))
            self.assertIsNone(ImageChops.difference(expected,self.render_crop(out)).getbbox(),angle)
            self.assertNotIn(b'RIGHTTOKEN' if angle in [0,90] else b'LEFTTOKEN',data)

    def test_57_strict_cropped_pixels(self):
        for fmt in ['PNG','JPEG']:
            photo=self.work/('source.'+fmt.lower())
            im=Image.new('RGB',(400,200),(17,119,51));im.paste((241,55,214),(200,0,400,200))
            im.save(photo,quality=98,subsampling=0)
            src=self.work/'photo.pdf'
            c=canvas.Canvas(str(src),pagesize=(400,200));c.drawImage(str(photo),0,0,400,200);c.save()
            out,_=self.invoke('cut',*LEFT,inputs=[src])
            pdf,streams=self.objects(out)
            form=pdf.pages[0]['/Resources']['/XObject']['/Half']
            image=next(iter(form['/Resources']['/XObject'].values())).get_object()
            self.assertEqual((image['/Width'],image['/Height']),(200,200))
            self.assertNotIn(b'\xf1\x37\xd6'*4,streams)
            self.assertEqual(len(image.get_data()),200*200*3)
            if fmt=='PNG':self.assertEqual(image.get_data(),im.crop((0,0,200,200)).tobytes())
            else:self.assertNotIn(b'/DCTDecode',streams)

    def test_58_strict_reject_unsafe_and_preserve_original(self):
        source=self.spread()
        for i,ops in enumerate([b'BT /F1 30 Tf 188 130 Td (W) Tj ET',b'0 0 m 400 300 l S',
                                b'BT /F1 12 Tf 3 Tr (HIDDEN) Tj ET',b'q 1 0 .5 1 0 0 cm Q',
                                b'0 0 m 20 10 250 20 300 250 c S',b'/OC /Hidden BDC EMC',
                                b'1 1 1 rg 0 0 100 100 re f /G1 gs',b'q',b'0 0 m 1 2 bogus']):
            w=PdfWriter(clone_from=source)
            body=DecodedStreamObject();body.set_data(ops)
            w.pages[0][NameObject('/Contents')]=w._add_object(body)
            src=self.work/f'bad{i}.pdf';w.write(src)
            existing=self.work/'keep.pdf';existing.write_bytes(b'unchanged')
            _,r=self.invoke('cut',*LEFT,'--overwrite',inputs=[src],output=existing,code=2)
            self.assertEqual(r['outputs'],[]);self.assertEqual(existing.read_bytes(),b'unchanged')
            self.assertIn('[1]',r['errors'][0])
        for op in ['nup','cut','booklet']:
            dest,_=self.invoke(op,*STRICT,inputs=[self.base],code=2)
            self.assertFalse(dest.exists())
        self.assertFalse(list(self.work.glob('.pdf-toolkit-*.tmp')))

    def test_59_strict_options_and_cancellation(self):
        source=self.spread()
        for op,flags in [('cut',['--crop-mode','wrong']),('cut',['--cut-half','first']),
                         ('reverse',STRICT),('nup',[*STRICT,'--cut-half','second'])]:
            path,_=self.invoke(op,*flags,inputs=[source],code=2);self.assertFalse(path.exists())
        path,_=self.invoke('cut',*LEFT,'--cancel-after','2',inputs=[source],code=3)
        self.assertFalse(path.exists())
        self.assertFalse(list(self.work.glob('.pdf-toolkit-*')))

    def test_60_strict_chinese_and_font_rejection(self):
        from reportlab.pdfbase import pdfmetrics
        from reportlab.pdfbase.cidfonts import UnicodeCIDFont
        pdfmetrics.registerFont(UnicodeCIDFont("STSong-Light"))
        src=self.work/'中文.pdf'
        c=canvas.Canvas(str(src),pagesize=(400,300))
        c.setFont("STSong-Light",15)
        c.drawString(20,200,"左侧文字");c.drawString(250,200,"右侧资料");c.save()
        out,_=self.invoke('cut',*LEFT,inputs=[src])
        pdf,streams=self.objects(out)
        self.assertEqual(pdf.pages[0].extract_text().strip(),'左侧文字')
        secret='右侧资料'.encode('utf-16-be')
        self.assertNotIn(secret,streams)
        self.assertNotIn(secret.hex().encode(),streams.lower())
        self.assertIsNone(ImageChops.difference(self.render_crop(src).crop((0,0,400,600)),self.render_crop(out)).getbbox())
        fontfile=DecodedStreamObject();fontfile.set_data(b'UNSUPPORTED_EMBEDDED_FONT')
        w=PdfWriter(clone_from=src)
        font=w.pages[0]['/Resources']['/Font']['/F2']['/DescendantFonts'][0].get_object()
        font['/FontDescriptor'][NameObject('/FontFile3')]=w._add_object(fontfile)
        unsafe=self.work/'unverified.pdf';w.write(unsafe)
        out,r=self.invoke('cut',*LEFT,inputs=[unsafe],code=2)
        self.assertFalse(out.exists());self.assertIn('字体',r['errors'][0])

    def test_61_strict_internal_clip_and_positioned_text(self):
        src=self.spread()
        w=PdfWriter(clone_from=src)
        body=DecodedStreamObject()
        body.set_data(b'''% COMMENTSECRET
q 10 0 175 300 re W n
BT /F1 12 Tf 20 180 Td [(OK) -9000 (YES) -3000 (CLIPSECRET)] TJ ET
Q
BT /F1 12 Tf 20 100 Td [(FIRST) -20000 (RIGHTSECRET)] TJ ET
0 0 1 rg 150 90 120 40 re f
''')
        w.pages[0][NameObject('/Contents')]=w._add_object(body)
        doc=self.work/'text.pdf';w.write(doc)
        result,_=self.invoke('cut',*LEFT,inputs=[doc])
        pdf,data=self.objects(result)
        for token in ['OK','YES','FIRST']:self.assertIn(token,pdf.pages[0].extract_text())
        for token in [b'COMMENTSECRET',b'CLIPSECRET',b'RIGHTSECRET',b'150 90 120 40']:
            self.assertNotIn(token,data)
        self.assertIn(b'150 90 50 40 re',data)

    def test_62_strict_picture_boundaries_and_alpha(self):
        for mode,width in [('RGB',401),('RGBA',400)]:
            image=self.work/(mode+'.png')
            Image.new(mode,(width,100),(50,100,200,120) if mode=='RGBA' else (50,100,200)).save(image)
            source=self.work/(mode+'.pdf')
            c=canvas.Canvas(str(source),pagesize=(400,200))
            c.drawImage(str(image),0,0,400,200,mask='auto');c.save()
            out,r=self.invoke('cut',*LEFT,inputs=[source],code=2)
            self.assertFalse(out.exists());self.assertIn('图片',r['errors'][0])
        image=self.work/'gray.png'
        im=Image.new('L',(200,200),125);im.paste(44,(0,100,200,200));im.save(image)
        source=self.work/'gray.pdf';c=canvas.Canvas(str(source),pagesize=(200,200))
        c.drawImage(str(image),0,0,200,200);c.save()
        out,_=self.invoke('cut',*LEFT,'--cut-horizontal',inputs=[source])
        pdf,data=self.objects(out)
        self.assertNotIn(bytes([44])*16,data)
        self.assertIn(bytes([125])*20000,data)
        w=PdfWriter(clone_from=source);w.pages[0].cropbox.lower_left=(0,100)
        cropped=self.work/'upper.pdf';w.write(cropped)
        for op in ['booklet','nup']:
            out,_=self.invoke(op,*STRICT,inputs=[cropped])
            _,data=self.objects(out);self.assertNotIn(bytes([44])*16,data)
            self.assertIn(bytes([125])*20000,data)

    def test_63_strict_selected_pages_and_unselected_crop(self):
        src=self.spread()
        w=PdfWriter(clone_from=src)
        w.pages[0].cropbox.upper_right=(200,300)
        w.add_page(PdfReader(src).pages[0])
        doc=self.work/'two.pdf';w.write(doc)
        out,_=self.invoke('cut',*STRICT,'--pages','2',inputs=[doc])
        pdf,_=self.objects(out)
        self.assertEqual(len(pdf.pages),3)
        part,_=self.invoke('extract','--pages','1',inputs=[out])
        self.assertNotIn(b'RIGHTTOKEN',self.objects(part,True)[1])
        out,_=self.invoke('cut',*LEFT,'--pages','2',inputs=[doc])
        pdf,data=self.objects(out)
        self.assertEqual(len(pdf.pages),1);self.assertNotIn(b'RIGHTTOKEN',data)

    def test_64_strict_shared_form_and_nonzero_crop(self):
        src=self.work/'shared.pdf'
        c=canvas.Canvas(str(src),pagesize=(450,350))
        c.beginForm('repeated',0,0,400,300)
        c.drawString(20,220,'KEPT');c.drawString(260,220,'OMITTED');c.endForm()
        c.saveState();c.translate(25,25);c.doForm('repeated');c.restoreState()
        c.saveState();c.translate(25,-45);c.doForm('repeated');c.restoreState()
        c.save()
        w=PdfWriter(clone_from=src);pg=w.pages[0]
        pg.cropbox.lower_left=(25,25);pg.cropbox.upper_right=(425,325)
        pg[NameObject('/UserUnit')]=NumberObject(2)
        doc=self.work/'offset.pdf';w.write(doc)
        out,_=self.invoke('cut',*LEFT,inputs=[doc])
        pdf,data=self.objects(out)
        self.assertEqual(pdf.pages[0].extract_text().count('KEPT'),2)
        self.assertNotIn(b'OMITTED',data)
        self.assertEqual((float(pdf.pages[0].mediabox.width),float(pdf.pages[0].mediabox.height)),(400,600))
        fast,_=self.invoke('cut',inputs=[doc])
        self.assertIsNone(ImageChops.difference(self.render_crop(fast),self.render_crop(out)).getbbox())

    def test_65_strict_late_error_no_partial_commit(self):
        good=self.spread()
        w=PdfWriter(clone_from=good)
        w.add_page(PdfReader(self.base).pages[0])
        source=self.work/'mixed.pdf';w.write(source)
        for op in ['cut','nup','booklet']:
            out,r=self.invoke(op,*STRICT,inputs=[source],code=2)
            self.assertEqual(r['outputs'],[]);self.assertFalse(out.exists())
            self.assertIn('[2]',r['errors'][0])
        self.assertFalse(list(self.work.glob('.pdf-toolkit-*')))

    def test_66_strict_batch_and_modes(self):
        source=self.spread()
        for flags in [(*STRICT,'--crop-mode','visual'),(*LEFT,'--cut-half','both')]:
            dest,r=self.invoke('cut',*flags,inputs=[source],code=2)
            self.assertFalse(dest.exists());self.assertFalse(r['outputs'])
        dest=self.work/'batch'
        _,result=self.invoke('cut',*LEFT,'--batch-output',inputs=[source,self.base],output=dest,code=2)
        self.assertEqual((result['succeeded'],result['failed']),(1,1))
        valid=Path(result['outputs'][0])
        self.assertEqual(list(dest.iterdir()),[valid])
        self.assertNotIn(b'RIGHTTOKEN',self.objects(valid)[1])

    def test_67_strict_blank_and_encrypted(self):
        blank=self.work/'empty.pdf';w=PdfWriter();w.add_blank_page(width=400,height=300);w.write(blank)
        out,_=self.invoke('cut',*STRICT,inputs=[blank])
        self.assertEqual(len(self.objects(out)[0].pages),2)
        protected=self.work/'protected.pdf'
        w=PdfWriter(clone_from=self.spread());w.encrypt('known-secret',algorithm='AES-256');w.write(protected)
        out,log=self.invoke('cut',*LEFT,'--password-file',self.password,inputs=[protected])
        self.assertEqual({item['code'] for item in log['diagnostics']},{'STRICT_CROP','OUTPUT_UNENCRYPTED'})
        self.assertEqual(log['output_encrypted'],[False])
        self.assertNotIn(b'RIGHTTOKEN',self.objects(out)[1])
