"""Build-time notice assembly; the resulting UTF-8 text is embedded in the EXE."""
from pathlib import Path
import json
import os
import urllib.request

root=Path(__file__).resolve().parents[1]
tool=Path(os.environ.get('W64DEVKIT',root/'.deps/w64devkit' if (root/'.deps/w64devkit').exists() else Path(os.environ['LOCALAPPDATA'])/'CodexTools/pdf-toolkit/w64devkit'))
versions=json.loads((root/'tools/sources.lock.json').read_text(encoding='utf8'))
parts=[('QPDF '+versions['qpdf']['version']+' (Apache-2.0); Copyright Jay Berkenbilt and Manfred Holger',root/'.deps/qpdf/LICENSE.txt'),
       ('zlib '+versions['zlib']['version'],root/'.deps/zlib/LICENSE'),
       ('libjpeg-turbo '+versions['jpeg']['version'],root/'.deps/jpeg/LICENSE.md'),
       ('Independent JPEG Group license',root/'.deps/jpeg/README.ijg'),
       ('MinGW-w64 runtime',tool/'COPYING.MinGW-w64-runtime.txt')]
text='Tiny PDF Toolkit — third-party notices\n\nThis software is based in part on the work of the Independent JPEG Group.\n\n'
for title,path in parts:
    text+='='*72+'\n'+title+'\n'+'='*72+'\n'+path.read_text(encoding='utf8')+'\n\n'
for name in ['COPYING3','COPYING.RUNTIME']:
    path=root/'.deps'/('gcc-'+name)
    if not path.exists():
        request=urllib.request.Request('https://raw.githubusercontent.com/gcc-mirror/gcc/master/'+name,headers={'User-Agent':'PDFToolkit-build'})
        with urllib.request.urlopen(request,timeout=60) as response:path.write_bytes(response.read())
    text+='='*72+'\nGCC runtime: '+name+'\n'+'='*72+'\n'+path.read_text(encoding='utf8')+'\n\n'
(root/'src/third_party_notices.txt').write_text(text,encoding='utf8')
print('Notices embedded source:',len(text.encode('utf8')),'bytes')
