import sys,struct,time
from j250f_pyusb import open_device,mem_read

def snapshot(address,magic,index):
    for _ in range(10):
        a=mem_read(dev,address,256)
        b=mem_read(dev,address,256)
        s=struct.unpack('<64I',b)
        if a==b and b.startswith(magic) and not s[index]&1:
            return s
    raise ValueError(f'No stable {magic} snapshot')

dev=open_device(0x1209,0x8919)
if '--tick' in sys.argv:
    from j250f_pyusb import ctrl_in,REQ_CPU1_STATUS
    kernel=struct.unpack_from('<I',ctrl_in(dev,REQ_CPU1_STATUS,120),60)[0]&~1
    if not kernel or mem_read(dev,kernel+0x6e01c,12)!=bytes.fromhex('2de930480df1080b0b4a0a48'):
        raise ValueError('WP kernel fingerprint mismatch')
    print('KeTickCount / KiBugCheckData',struct.unpack('<I',mem_read(dev,kernel+0x226b80,4))[0],
          hex(struct.unpack('<I',mem_read(dev,kernel+0x1cca20,4))[0]))
d=snapshot(0xd800c100,b'JDD1',24)
g=snapshot(0xd800c400,b'JGD1',4)
print('display stage/status/presents/width/height/pitch',*d[4:9],d[17])
print('GPU stage/status/core/enabled/safe/backing/presents/fallbacks/failures',*g[5:14],'mask',g[36])
print('fence next/completed',*g[29:31],'fault',g[32])
print('render build only: native attempts/completed/status',*g[58:61])
if g[60] and mem_read(dev,0xd800c500,4)==b'JFP6':
    print('failed ring start/end/read, fence seen, RBBM, fence expected',
          *map(hex,struct.unpack('<6I',mem_read(dev,0xd800c500+2748,24))))
print('trace build only: query/device/allocation count+status',*g[39:45])
print('UMD trace bits', [i for i in range(32) if g[61]&(1<<i)])
if '--errsite' in sys.argv and g[61]&(1<<30):
    print('allocation callback HRESULT low bits (eight+)',hex(g[61]&65535))
if '--errsite' in sys.argv and g[61]>>31:
    print('UMD error line OR / mixed bits',g[61]&4095,hex(g[61]&(g[61]>>12)&4095))
if '--flight' in sys.argv:print('DPC create destroy paging submit ISR',*[hex(x) for x in g[45:51]])
if '--paging' in sys.argv:print('paging op/pages, submit flags ok/fail or paging error',g[51]>>24,g[51]&0xffffff,hex(g[52]))
if '--pixels' in sys.argv:print('source flags all/ok/rejected/elevated+alternate',*[hex((g[53]>>i)&255) for i in (0,8,16,24)])
if '--pixels' in sys.argv:print('kernel present', [s for i,s in enumerate(('entry','flip','dma','allocs','blt','extra')) if g[53]&(1<<(26+i))])
if '--paging' in sys.argv:print('render/patch',hex(g[54]),hex(g[55]))
if '--clock' in sys.argv:print('draw RPTR / fence / phase / start us',hex(g[56]&8191),g[57],('init','halt','restart','submit')[g[56]>>30],((g[56]>>13)&0x1ffff)*16)
if '--wd' in sys.argv:print('WdError sites',hex(g[62]&4095),hex(g[62]>>12),hex(g[63]))
if '--pixels' in sys.argv:print('target, primary (samples, nonblack)',[(x&32767,(x>>16)&32767) for x in g[62:64]],'texture black/nonblack',bool(g[62]&32768),bool(g[62]>>31))
if '--hr' in sys.argv:
    print('Allocation HRESULT mask',hex(g[61]))
if '--callback' in sys.argv and g[61]>>31:
    v=g[61]
    print('allocation callback',('d3d11','dxgi','other','mixed')[(v>>20)&3],
          hex(v&0xfffff),'primary flags',(v>>22)&7,'allocation/resource/BGRA',(v>>25)&7)
if '--alloc' in sys.argv and g[61]>>31:
    print('Allocation HRESULT low 24 bits',hex(g[61]&0xffffff),
          [s for i,s in enumerate(('primary','rt','shared','native','target','present','sample')) if g[61]&(1<<(24+i))])
if '--line' in sys.argv:
    print('First-error line mask (OR across devices)',(g[61]>>17)&4095,
          'resource sizing',bool(g[61]&(1<<29)),
          'PS/VS IR3 ready',bool(g[61]&(1<<30)),bool(g[61]&(1<<31)))
