"""Inspect x64 release imports, reject non-system libraries and delay loads."""
from pathlib import Path
import json
import struct
import sys

def inspect(path):
    b=Path(path).read_bytes();pe=struct.unpack_from('<I',b,0x3c)[0]
    if b[pe:pe+4]!=b'PE\0\0' or struct.unpack_from('<H',b,pe+4)[0]!=0x8664:raise ValueError('Expected x64 PE executable')
    opt=pe+24;sz=struct.unpack_from('<H',b,pe+20)[0];sections=[]
    for i in range(struct.unpack_from('<H',b,pe+6)[0]):
        vs,va,rs,rp=struct.unpack_from('<IIII',b,opt+sz+40*i+8);sections.append((va,max(vs,rs),rp))
    def offset(rva):
        for va,size,rp in sections:
            if va<=rva<va+size:return rp+rva-va
        raise ValueError('Invalid PE RVA')
    dd=opt+112;imports=[];rva=struct.unpack_from('<I',b,dd+8)[0]
    if rva:
        off=offset(rva)
        while any(b[off:off+20]):
            start=offset(struct.unpack_from('<I',b,off+12)[0]);imports.append(b[start:b.index(0,start)].decode());off+=20
    allowed=set('kernel32 user32 gdi32 comctl32 comdlg32 shell32 ole32 oleaut32 windowscodecs propsys advapi32 crypt32 bcrypt shlwapi msvcrt ntdll version ws2_32 winmm secur32 uxtheme dwmapi rpcrt4 imm32'.split())
    bad=[x for x in imports if x.lower().removesuffix('.dll') not in allowed and not x.lower().startswith('api-ms-win-')]
    if bad:raise ValueError('Non-system imports: '+repr(bad))
    if struct.unpack_from('<II',b,dd+13*8)!=(0,0):raise ValueError('Unexpected delay-loaded dependencies')
    if b'core_payload.zip' in b:raise ValueError('Legacy extraction payload found')
    return {'bytes':len(b),'architecture':'x64','imports':imports,'system_only':True}

if __name__=='__main__':print(json.dumps(inspect(sys.argv[1]),indent=2))
