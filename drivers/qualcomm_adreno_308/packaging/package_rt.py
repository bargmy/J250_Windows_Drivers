"""Assemble and sign the Windows RT ARM32 render driver from build outputs."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

import pefile

ROOT = Path(__file__).resolve().parents[1]


def package(build, firmware, output, tools, thumbprint):
    template = ROOT / 'backend/windows/qcom_adreno308.inf.in'
    inf = template.read_text(encoding='ascii')
    names = inf.split('[SourceDisksFiles]')[1].split('[Manufacturer]')[0]
    files = re.findall(r'^([^=\s]+)=1$', names, re.M)
    if not re.fullmatch('[a-fA-F0-9]{40}', thumbprint):
        raise ValueError('Expected a signing certificate SHA-1 thumbprint')
    if output.exists():
        raise FileExistsError(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        work = Path(tmp)
        driver = work / 'Driver'
        driver.mkdir()
        def sign(file):
            subprocess.run([tools / 'signtool.exe', 'sign', '/fd', 'SHA256',
                            '/sha1', thumbprint, file], cwd=driver, check=True)
        for file in files:
            if Path(file).name != file:
                raise ValueError(file)
            source = firmware / file
            if file.endswith(('.dll', '.sys')):
                folder = ('kmd' if file.endswith('.sys') else 'umd11' if file.startswith('umd11_')
                          else 'umd9' if file == 'umd9.dll' else 'compiler')
                source = build / folder / file
                with pefile.PE(str(source)) as pe:
                    if pe.FILE_HEADER.Machine != 0x1c4:
                        raise ValueError(f'Not ARMNT: {source}')
                    if file.endswith('.dll') and pe.DIRECTORY_ENTRY_EXPORT.name != file.encode():
                        raise ValueError(f'DLL export name mismatch: {source}')
            shutil.copyfile(source, driver / file)
            if file.endswith(('.dll', '.sys')):
                sign(file)
        files.append('qcom_adreno308.inf')
        (driver / files[-1]).write_text(inf, encoding='ascii', newline='\r\n')
        cat = 'qcom_adreno308.cat'
        cdf = work / 'driver.cdf'
        cdf.write_text(f'[CatalogHeader]\nName={cat}\nPublicVersion=0x0000001\n'
                       'EncodingType=0x00010001\nCATATTR1=0x10010001:OSAttr:2:6.3\n'
                       '[CatalogFiles]\n' + ''.join(f'<hash>{f}={f}\n' for f in files))
        subprocess.run([tools / 'makecat.exe', cdf], cwd=driver, check=True)
        sign(cat)
        driver.rename(output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('build', 'firmware', 'output', 'tools'):
        parser.add_argument('--' + arg, required=True, type=Path)
    parser.add_argument('--thumbprint', required=True)
    package(**vars(parser.parse_args()))
