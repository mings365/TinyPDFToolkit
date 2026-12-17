"""Static native Windows build; all tools/dependencies are build-time only."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT=Path(__file__).resolve().parent
OUT=ROOT/'build'
LOCK=hashlib.sha256((ROOT/'tools/sources.lock.json').read_bytes()).hexdigest()
BUILD=OUT/('native-'+LOCK[:16])
DEPS=ROOT/'.deps'
TOOL=Path(os.environ.get('W64DEVKIT',DEPS/'w64devkit' if (DEPS/'w64devkit').exists() else Path(os.environ['LOCALAPPDATA'])/'CodexTools/pdf-toolkit/w64devkit'))
ENV=os.environ.copy();ENV['PATH']=str(TOOL/'bin')+os.pathsep+ENV['PATH']
JOBS=str(min(8,os.cpu_count() or 2))

def run(args,logname):
    args=list(map(str,args));print(' '.join(args),flush=True)
    logfile=BUILD/(logname+'.log')
    with logfile.open('a',encoding='utf8') as log:
        log.write('\nCOMMAND '+subprocess.list2cmdline(args)+'\n');log.flush()
        p=subprocess.run(args,cwd=ROOT,env=ENV,stdout=log,stderr=subprocess.STDOUT)
    if p.returncode:
        print(logfile.read_text(encoding='utf8',errors='replace')[-12000:]);raise SystemExit(p.returncode)

def configure(name,options):
    run([TOOL/'bin/cmake.exe','-S',DEPS/name,'-B',BUILD/name,'-G','MinGW Makefiles',
        '-DCMAKE_POLICY_VERSION_MINIMUM=3.5','-DCMAKE_BUILD_TYPE=MinSizeRel',
        '-DCMAKE_C_COMPILER='+str(TOOL/'bin/gcc.exe'),'-DCMAKE_CXX_COMPILER='+str(TOOL/'bin/g++.exe'),
        '-DCMAKE_MAKE_PROGRAM='+str(TOOL/'bin/mingw32-make.exe'),
        '-DCMAKE_C_FLAGS_MINSIZEREL=-Os -DNDEBUG -ffunction-sections -fdata-sections',
        '-DCMAKE_CXX_FLAGS_MINSIZEREL=-Os -DNDEBUG -ffunction-sections -fdata-sections']+options,name)

def target(name,targetname):
    run([TOOL/'bin/cmake.exe','--build',BUILD/name,'--parallel',JOBS,'--target',targetname],name)

def dependencies():
    (BUILD/'ready').unlink(missing_ok=True)
    run([sys.executable,ROOT/'tools/bootstrap.py'],'bootstrap')
    prefix=BUILD/'prefix';(prefix/'include').mkdir(parents=True,exist_ok=True);(prefix/'lib').mkdir(exist_ok=True)
    configure('zlib',['-DZLIB_BUILD_EXAMPLES=OFF']);target('zlib','zlibstatic')
    archive=next((BUILD/'zlib').rglob('libz.a'),None) or next((BUILD/'zlib').rglob('libzlibstatic.a'))
    shutil.copy2(archive,prefix/'lib/libz.a')
    for name in ['zlib.h','zconf.h']:
        src=BUILD/'zlib'/name;shutil.copy2(src if src.exists() else DEPS/'zlib'/name,prefix/'include'/name)
    configure('jpeg',['-DENABLE_SHARED=OFF','-DENABLE_STATIC=ON','-DWITH_TURBOJPEG=OFF','-DWITH_SIMD=OFF'])
    target('jpeg','jpeg-static');shutil.copy2(next((BUILD/'jpeg').rglob('libjpeg.a')),prefix/'lib/libjpeg.a')
    for name in ['jpeglib.h','jmorecfg.h','jerror.h','jconfig.h']:
        src=BUILD/'jpeg'/name;shutil.copy2(src if src.exists() else DEPS/'jpeg/src'/name,prefix/'include'/name)
    configure('qpdf',['-DBUILD_SHARED_LIBS=OFF','-DBUILD_STATIC_LIBS=ON','-DBUILD_DOC=OFF',
        '-DUSE_IMPLICIT_CRYPTO=OFF','-DREQUIRE_CRYPTO_NATIVE=ON','-DDEFAULT_CRYPTO=native',
        '-DINSTALL_EXAMPLES=OFF','-DCMAKE_PREFIX_PATH='+str(prefix),
        '-DZLIB_LIBRARY='+str(prefix/'lib/libz.a'),'-DZLIB_INCLUDE_DIR='+str(prefix/'include'),
        '-DJPEG_LIBRARY='+str(prefix/'lib/libjpeg.a'),'-DJPEG_INCLUDE_DIR='+str(prefix/'include')])
    target('qpdf','libqpdf');(BUILD/'ready').write_text(LOCK);print('Static dependencies ready.',flush=True)

def application(test=False, destination=None):
    qlib=BUILD/'qpdf/libqpdf/libqpdf.a'
    if not qlib.exists() or not (BUILD/'ready').exists() or (BUILD/'ready').read_text()!=LOCK:raise SystemExit('Run python build.py --deps first.')
    import json
    for name, item in json.loads((ROOT/'tools/sources.lock.json').read_text()).items():
        stamp=DEPS/name/'.archive-sha256'
        if not stamp.exists() or stamp.read_text()!=item['sha256']:
            raise SystemExit('Source cache mismatch. Run python build.py --deps first.')
    (ROOT/'bin').mkdir(exist_ok=True)
    sources=[ROOT/'tests/ui_selftest.cpp' if test else ROOT/'src/main.cpp',ROOT/'src/ui.cpp',ROOT/'src/engine.cpp',ROOT/'src/planning.cpp',ROOT/'src/document.cpp',ROOT/'src/strict_crop.cpp',ROOT/'src/graphics.cpp']
    if not all(p.exists() for p in sources):raise SystemExit('Application sources not ready.')
    output=OUT/'ui_selftest.exe' if test else Path(destination or ROOT/'bin/Tiny PDF Toolkit.exe').resolve()
    output.parent.mkdir(parents=True,exist_ok=True)
    run([TOOL/'bin/windres.exe','-I',ROOT/'src',ROOT/'src/app.rc','-o',BUILD/'app-res.o'],'app')
    run([TOOL/'bin/g++.exe','-std=c++20','-Os','-DNDEBUG','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00',
        '-DPOINTERHOLDER_TRANSITION=4','-DQPDF_STATIC','-ffunction-sections','-fdata-sections',
        '-Wall','-Wextra','-Wno-missing-field-initializers','-municode','-mconsole' if test else '-mwindows',
        '-I'+str(BUILD/'prefix/include'),'-I'+str(DEPS/'qpdf/include'),'-I'+str(BUILD/'qpdf/include')]+sources+[
        BUILD/'app-res.o',qlib,BUILD/'prefix/lib/libjpeg.a',BUILD/'prefix/lib/libz.a',
        '-static','-static-libgcc','-static-libstdc++','-Wl,--gc-sections','-s',
        '-lcomctl32','-lcomdlg32','-lshell32','-lole32','-lwindowscodecs','-lgdi32','-luser32',
        '-luuid','-lpropsys','-ladvapi32','-lcrypt32','-lbcrypt','-lshlwapi','-o',output],'app')
    run([sys.executable,ROOT/'tools/audit_pe.py',output],'audit')
    print('Built',output,output.stat().st_size,'bytes',flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('--deps',action='store_true');p.add_argument('--app',action='store_true');p.add_argument('--tests',action='store_true');p.add_argument('--output');a=p.parse_args()
    BUILD.mkdir(exist_ok=True)
    if not (TOOL/'bin/g++.exe').exists():raise SystemExit('Set W64DEVKIT to a portable w64devkit directory; see README.')
    if a.deps or not(a.app or a.tests):dependencies()
    if a.app or not(a.deps or a.tests):application(destination=a.output)
    if a.tests:application(True)
