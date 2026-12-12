#!/usr/bin/env python3
"""Compile and run the portable host tests; never loads a Windows driver."""
import argparse
import subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'windows/drivers/qualcomm_wcnss'
def run(*args):
    subprocess.run(list(map(str,args)),check=True)

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--clang',default='clang');p.add_argument('--sanitize',action='store_true');a=p.parse_args()
    out=ROOT/'build/host';out.mkdir(parents=True,exist_ok=True)
    tests=[
        ('cfg',['cfg'],[ROOT/'stock/WCNSS_cfg.dat']),
        ('hal_session',['hal'],[]),('dxe',['dxe'],[]),
        ('link',['link','smd','ctrl'],[]),('bss',['bss'],[]),
        ('rx',['rx','dxe','bss'],[]),('tx',['tx','dxe'],[]),
        ('scan',['scan','hal'],[]),
        ('bss_cache',['bss_cache','rx','dxe','bss'],[]),
        ('scan_integration',['smd','hal','scan','bss_cache','rx','dxe','bss'],[ROOT/'stock/stock_mac_tlv.bin']),
        ('dma_engine',['dma_engine','dxe','rx','tx'],[]),
        ('prima',['prima'],[]),('station',['station','prima'],[]),
        ('security',['security','dxe'],[]),
        ('radio',['radio','dma_engine','link','ctrl','smd','hal','prima','station',
                  'security','bss_cache','bss','rx','tx','dxe'],[]),
    ]
    flags=['-std=c11','-Wall','-Wextra','-Werror','-g','-I',SRC]
    if a.sanitize:flags+=['-fsanitize=address,undefined','-fno-sanitize-recover=all']
    for name,sources,args in tests:
        if args and not args[0].is_file():
            print('SKIP',name,'missing',args[0])
            continue
        exe=out/('test_'+name+('.exe' if __import__('os').name=='nt' else ''))
        run(a.clang,*flags,*[SRC/('wcnss_'+s+'.c') for s in sources],ROOT/'tests'/('test_'+name+'.c'),'-o',exe)
        run(exe,*args)
if __name__=='__main__':main()
