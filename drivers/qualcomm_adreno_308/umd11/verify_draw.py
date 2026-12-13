from pathlib import Path
import struct
import sys

root = Path(sys.argv[1]) if len(sys.argv)>1 else Path(__file__).parent
prior = None
for prefix in ('','bgra-'):
    for case in ('red','blue','quad','strip','index16','index32'):
        name = prefix+case
        words = struct.unpack('<4124I',(root/(name+'.bin')).read_bytes())
        triangle = case in ('red','blue')
        magic = 0x3244334a if triangle else 0x3344334a
        if words[:2] != (magic,0x400080ff) or words[26]!=0x324b4f4a:
            raise ValueError((name,words[:28]))
        if prior is not None and words[27]-prior != (2 if case=='index16' else 1):
            raise ValueError((name,prior,words[27]))
        prior=words[27]
        color = {'blue':0xffff0000,'quad':0xff00ff00}.get(case,0xff0000ff)
        center = 40 if case=='blue' else 32
        for i,pixel in enumerate(words[28:]):
            y,x=divmod(i,64)
            width=(y-15)//2
            inside = (17<=y<=47 and center-width<=x<center+width) if triangle else (16<=x<48 and 16<=y<48)
            expected = color if inside else 0x400080ff
            if pixel!=expected:
                raise ValueError((name,x,y,hex(pixel),hex(expected)))
        print(name,'4096 pixels passed, fence',prior)
