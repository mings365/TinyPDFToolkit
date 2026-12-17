"""Compare two local binaries on the same generated input. No user documents."""
from pathlib import Path
import json
import statistics
import subprocess
import sys
import tempfile
import time

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'.deps/test-packages'))
import psutil
from PIL import Image
from reportlab.pdfgen.canvas import Canvas

def measure(exe, op, inputs, directory, flags):
    dest=directory if op=='split' else directory/'out.pdf'
    cmd=[exe,'--cli','--operation',op,'--output',dest,*flags]
    for path in inputs:cmd.extend(['--input',path])
    # A file avoids blocking on a full stdout pipe during a multi-output split.
    with tempfile.TemporaryFile() as output:
        start=time.perf_counter()
        proc=subprocess.Popen(cmd,stdout=output,stderr=subprocess.STDOUT)
        watch=psutil.Process(proc.pid)
        peak=handles=0
        while proc.poll() is None:
            if time.perf_counter()-start>120:
                proc.kill();proc.wait();raise TimeoutError(op)
            try:
                peak=max(peak,watch.memory_info().peak_wset)
                handles=max(handles,watch.num_handles())
            except psutil.NoSuchProcess:
                break
            time.sleep(.005)
        code=proc.wait()
        elapsed=time.perf_counter()-start
        output.seek(0)
        data=json.load(output)
        if code or data['failed']:raise RuntimeError(data)
        return dict(ms=round(1000*elapsed),peak_MiB=round(peak/2**20,2),handles=handles,
                    output_bytes=sum(Path(x).stat().st_size for x in data['outputs']))

def main():
    binaries=[Path(p).resolve() for p in sys.argv[1:]]
    if len(binaries)!=2:raise SystemExit('benchmark.py baseline.exe candidate.exe')
    records=[]
    with tempfile.TemporaryDirectory(dir=ROOT/'build') as temp:
        root=Path(temp)
        document=root/'book.pdf'
        c=Canvas(str(document))
        for i in range(240):
            c.bookmarkPage(str(i));c.addOutlineEntry('Page '+str(i),str(i),level=i%8)
            c.drawString(40,400,'Page '+str(i));c.showPage()
        c.save()
        photos=[]
        for i in range(6):
            path=root/f'photo{i}.jpg'
            exif=Image.Exif();exif[274]=6 if i%2 else 1
            Image.new('RGB',(2400,1600),(i*25,100,150)).save(path,exif=exif)
            photos.append(path)
        small=[]
        for i in range(100):
            path=root/f'small{i}.pdf';c=Canvas(str(path));c.drawString(20,300,str(i));c.save()
            small.append(path)
        for op,inputs,flags in [('watermark',[document],['--text','Confidential '*32]),
                                ('merge',small,[]),('images',photos,[]),('split',[document],[])]:
            runs=[[],[]]
            for i in range(3):
                for j in ([1,0] if i%2 else [0,1]):
                    path=root/f'{op}-{i}-{j}';path.mkdir()
                    runs[j].append(measure(binaries[j],op,inputs,path,flags))
            for j,values in enumerate(runs):
                median={k:statistics.median(v[k] for v in values) for k in values[0]}
                records.append(dict(operation=op,binary=['baseline','candidate'][j],median=median,runs=values))
    print(json.dumps(records,indent=2))

if __name__=='__main__':main()
