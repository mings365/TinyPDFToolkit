"""Install developer-only tools locally. Requires Python 3.12+, 7-Zip and Poppler."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
DEPS = ROOT / '.deps'
DEPS.mkdir(exist_ok=True)

def fetch(url, expected):
    target = DEPS / url.rsplit('/', 1)[1]
    if not target.exists():
        temp = target.with_suffix('.partial')
        with urllib.request.urlopen(url, timeout=120) as response, temp.open('wb') as out:
            shutil.copyfileobj(response, out)
        if hashlib.sha256(temp.read_bytes()).hexdigest() != expected:
            raise RuntimeError(f'Checksum failed for {temp}')
        temp.replace(target)
    if hashlib.sha256(target.read_bytes()).hexdigest() != expected:
        raise RuntimeError(f'Checksum failed for {target}')
    return target

def main():
    kit = fetch('https://github.com/skeeto/w64devkit/releases/download/v2.10.1/w64devkit-x64-2.10.1.7z.exe',
                'add1edf984ce4d473cfeb7c52e0ab38db73a855bba6c7f564d5e16648eb2896a')
    if not (DEPS / 'w64devkit/bin/g++.exe').is_file():
        seven = shutil.which('7z') or r'C:\Program Files\7-Zip\7z.exe'
        subprocess.run([seven, 'x', kit, '-o'+str(DEPS), '-y'], check=True)
    package = fetch('https://github.com/qpdf/qpdf/releases/download/v12.4.2/qpdf-12.4.2-mingw64.zip',
                    '773d2fa0c7d161e2271430734338e560a07b25d0edf11ceee8e53de435012766')
    validator = DEPS / 'validator'
    validator.mkdir(exist_ok=True)
    with zipfile.ZipFile(package) as archive:
        for entry in archive.namelist():
            if Path(entry).parent == Path('qpdf-12.4.2-mingw64/bin') and not entry.endswith('/'):
                (validator / Path(entry).name).write_bytes(archive.read(entry))
    subprocess.run([validator / 'qpdf.exe', '--version'], check=True)
    subprocess.run([sys.executable, '-m', 'pip', 'install', '--upgrade', '--target', DEPS / 'test-packages',
                    '-r', ROOT / 'tests/requirements.txt'], check=True)

if __name__ == '__main__':
    main()
