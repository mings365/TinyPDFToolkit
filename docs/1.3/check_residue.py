"""Independent release probe. Generated input only. Requires pikepdf and PyMuPDF."""
from pathlib import Path
import hashlib
import json
import os
import subprocess
import sys
import tempfile

import pikepdf as q
import pymupdf as mu

ROOT=Path(__file__).resolve().parents[2]
EXE=Path(os.environ.get('PDFTOOLKIT_EXE',ROOT/'bin/Tiny PDF Toolkit.exe')).resolve()

def fixture(path,cropped=False,cross=False):
    pdf=q.Pdf.new()
    page=pdf.add_blank_page(page_size=(400,300))
    if cropped:page.CropBox=[0,0,200,300]
    pdf.docinfo['/Subject']='SUBJECTSECRET'
    pdf.attachments['hidden.bin']=b'ATTACHMENTSECRET'
    font=pdf.make_indirect(q.Dictionary(Type=q.Name.Font,Subtype=q.Name.Type1,BaseFont=q.Name.Helvetica))
    image=pdf.make_stream((bytes([21,130,88])*100+bytes([242,13,81])*100)*60)
    image.stream_dict.update(q.Dictionary(Type=q.Name.XObject,Subtype=q.Name.Image,Width=200,
                            Height=60,ColorSpace=q.Name.DeviceRGB,BitsPerComponent=8))
    unused=pdf.make_stream(b'% UNUSEDSECRET')
    unused.stream_dict.update(q.Dictionary(Type=q.Name.XObject,Subtype=q.Name.Form,BBox=[0,0,400,300]))
    page.Resources=q.Dictionary(Font=q.Dictionary(F1=font),XObject=q.Dictionary(Photo=image,Unused=unused))
    body=b'''% COMMENTSECRET
BT /F1 14 Tf 20 250 Td (PUBLIC) Tj ET
BT /F1 14 Tf 245 250 Td (RIGHTSECRET) Tj ET
0 0 1 rg 20 180 65 35 re f
1 0 0 rg 280 180 65 35 re f
0 G 4 w 40 100 m 320 100 l S
q 200 0 0 60 100 20 cm /Photo Do Q
'''
    if cross:body+=b'BT /F1 30 Tf 188 130 Td (W) Tj ET'
    page.Contents=pdf.make_stream(body)
    pdf.save(path)

def run(op,src,dest,*args,fail=False):
    p=subprocess.run([EXE,'--cli','--language','en','--operation',op,'--input',src,
                      '--output',dest,*args],capture_output=True,timeout=30)
    data=json.loads(p.stdout)
    if p.returncode!=(2 if fail else 0):raise RuntimeError(data)
    return data

def inspect(path):
    with mu.open(path) as doc:
        blob=bytearray(path.read_bytes())
        for i in range(1,doc.xref_length()):
            blob.extend(doc.xref_object(i).encode())
            if doc.xref_is_stream(i):blob.extend(doc.xref_stream(i))
        tokens=['RIGHTSECRET','UNUSEDSECRET','SUBJECTSECRET','ATTACHMENTSECRET',
                'COMMENTSECRET','280 180 65 35','320 100 l']
        return dict(pages=len(doc),public_text=any('PUBLIC' in p.get_text() for p in doc),
                    objects=doc.xref_length()-1,markers=[m for m in tokens if m.encode() in blob],
                    red_pixel_run=bytes([242,13,81])*10 in blob,
                    kept_samples=bytes([21,130,88])*6000 in blob,
                    shortened_line=b'200 100 l' in blob,
                    image_widths=[im[2] for p in doc for im in p.get_images(full=True)],
                    attachments=doc.embfile_count(),revisions=doc.version_count)

def main():
    results={'version':subprocess.check_output([EXE,'--version']).decode().strip(),
             'sha256':hashlib.sha256(EXE.read_bytes()).hexdigest(),'mupdf':mu.VersionFitz,
             'pikepdf':q.__version__,'checks':{}}
    checks=results['checks']
    with tempfile.TemporaryDirectory(dir=ROOT/'build') as tmp:
        d=Path(tmp)
        fixture(d/'whole.pdf');fixture(d/'cropped.pdf',True)
        checks['positive_control']=inspect(d/'whole.pdf')
        if len(checks['positive_control']['markers'])!=7:raise RuntimeError(checks)
        for op in ['cut','booklet','nup']:
            src=d/('whole.pdf' if op=='cut' else 'cropped.pdf')
            for mode in ['visual','strict']:
                out=d/(op+mode+'.pdf')
                flags=['--cut-half','first'] if op=='cut' and mode=='strict' else []
                run(op,src,out,'--crop-mode',mode,*flags)
                if op=='cut' and mode=='visual':
                    run('extract',out,d/'visual-left.pdf','--pages','1')
                    out=d/'visual-left.pdf'
                row=checks[op+'_'+mode]=inspect(out)
                if mode=='visual':
                    if not ('RIGHTSECRET' in row['markers'] and row['red_pixel_run']):raise RuntimeError(row)
                else:
                    if (row['markers'] or row['red_pixel_run'] or not row['public_text'] or
                        not row['kept_samples'] or not row['shortened_line'] or row['attachments'] or
                        row['image_widths']!=[100] or row['revisions']!=1):raise RuntimeError(row)
        fixture(d/'cross.pdf',cross=True)
        old=d/'retain.pdf';old.write_bytes(b'unchanged')
        log=run('cut',d/'cross.pdf',old,'--crop-mode','strict','--overwrite',fail=True)
        if old.read_bytes()!=b'unchanged' or log['outputs'] or list(d.glob('.pdf-toolkit-*.tmp')):
            raise RuntimeError(log)
        checks['boundary_refusal']=log['errors']
    results['passed']=True
    print(json.dumps(results,indent=2))

if __name__=='__main__':main()
