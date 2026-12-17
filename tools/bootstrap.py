"""Fetch pinned build sources, never used by the released application."""
import concurrent.futures
import hashlib
import json
from pathlib import Path
import tarfile
import time
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
DEPS = ROOT / '.deps'
LOCKS=json.loads((ROOT/'tools/sources.lock.json').read_text(encoding='utf8'))
SOURCES={name:(item['version'],item['url']) for name,item in LOCKS.items()}


def acquire(item):
    name, (version, url) = item
    archive = DEPS / (name + '-' + version + '.tar.gz')
    expected=LOCKS[name]['sha256']
    if len(expected)!=64:raise RuntimeError('Missing pinned checksum: '+name)
    def digest():
        return hashlib.sha256(archive.read_bytes()).hexdigest()
    if not archive.exists() or (expected and digest() != expected):
        partial = archive.with_suffix('.download')
        for attempt in range(3):
            try:
                request = urllib.request.Request(url, headers={'User-Agent': 'PDFToolkit-build'})
                with urllib.request.urlopen(request, timeout=60) as response, partial.open('wb') as output:
                    while chunk := response.read(1024 * 1024):
                        output.write(chunk)
                partial.replace(archive)
                break
            except Exception:
                if attempt == 2:
                    raise
                time.sleep(2)
    actual = digest()
    if expected and actual != expected:
        raise RuntimeError('Source checksum mismatch: ' + name)
    target = DEPS / name
    stamp = target / '.archive-sha256'
    if not stamp.exists() or stamp.read_text() != actual:
        staging = Path(tempfile.mkdtemp(prefix=name+'-unpack-',dir=DEPS))
        with tarfile.open(archive) as bundle:
            bundle.extractall(staging, filter='data')
        children = list(staging.iterdir())
        if len(children) != 1 or not children[0].is_dir():
            raise RuntimeError('Unexpected source layout: ' + name)
        (children[0] / '.archive-sha256').write_text(actual)
        if target.exists():
            target.rename(DEPS / (name+'-old-'+str(time.time_ns())))
        children[0].rename(target)
        staging.rmdir()
    print(f'{name} {version}: SHA256 {actual}', flush=True)
    return name, {'version': version, 'url': url, 'sha256': actual}

def main():
    DEPS.mkdir(exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
        list(pool.map(acquire, SOURCES.items()))

if __name__ == '__main__':
    main()
