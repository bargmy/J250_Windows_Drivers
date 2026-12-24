"""Generate two bounded DSI0 FIFO transfers per EA8061S level from this panel's aid_log."""
import re, struct, sys
from pathlib import Path

def packets(*payloads):
    data=bytearray()
    for i,p in enumerate(payloads):
        data+=struct.pack('<I',0x40390000 | (int(i==len(payloads)-1)<<31) | len(p))
        data+=p+b'\xff'*(-len(p)%4)
    if len(data) not in (56,64): raise ValueError('DSI0 FIFO length')
    return struct.unpack('<16I',data.ljust(64,b'\0'))

def generate(dts,log):
    s=dts.read_text().split('ss_dsi_panel_EA8061S_AMS498QV01_QHD"',1)[1].split('ss_dsi_panel_PBA_',1)[0]
    def prop(name):
        v=re.search(r'samsung,'+name+r'_revA = (.*?);',s)[1]
        return bytes.fromhex(v[1:-1]) if v.startswith('[') else b''.join(struct.pack('>I',int(x,0)) for x in v[1:-1].split())
    def cmds(name):
        b=prop(name+'_tx_cmds')
        while b:
            n=int.from_bytes(b[5:7],'big')
            if b[:4]!=bytes.fromhex('39 01 00 00') or not n or len(b)<7+n:raise ValueError(name)
            yield b[7:7+n]
            b=b[7+n:]
    (unlock,)=cmds('level1_key_enable')
    (lock,)=cmds('level1_key_disable')
    acl=list(cmds('acl_on'))
    _,latch=cmds('gamma')
    aid=list(cmds('aid_subdivision'))
    elvss=list(cmds('elvss'))
    emap=dict(struct.iter_unpack('>II',prop('elvss_map_table')))
    curve=list(struct.iter_unpack('>IIII',prop('candela_map_table')))
    gamma={}
    for line in log.read_text().splitlines():
        cd,*values=map(int,line.removeprefix('lux : ').split())
        if len(values)!=33 or cd in gamma or any(not -128<=v<=255 for v in values):
            raise ValueError('Bad gamma row')
        gamma[cd]=bytes(v&255 for v in values)
    if len(aid)!=256 or len(curve)!=62 or list(gamma)!=[c[3] for c in curve]:
        raise ValueError('Calibration and panel revision mismatch')
    rows=[]
    for percent in range(101):
        bl=(percent*255+50)//100
        (cd,)=[cd for _,lo,hi,cd in curve if lo<=bl<=hi]
        # Normal temperature, ACL on, no HBM. Keep the existing B8 temperature
        # compensation (the inherited display has no Windows thermal sensor).
        voltage=elvss[emap[cd]]
        if cd<=29:
            expected=0x87 if cd<=20 else {21:137,22:139,24:141,25:143,27:145,29:147}[cd]
            if voltage!=bytes([0xb6,0xcc,expected]):raise ValueError('ELVSS map')
        a=packets(unlock,aid[bl],*acl,voltage,lock)
        b=packets(unlock,b'\xca'+gamma[cd],latch,lock)
        rows.append((a,b))
    return rows

if __name__=='__main__':
    rows=generate(Path(sys.argv[1]),Path(sys.argv[2]))
    Path(sys.argv[3]).write_text('static const ULONG PanelCommands[101][2][16]={\n'+
        ''.join('{'+','.join('{'+','.join(hex(x)+'u' for x in group)+'}' for group in row)+'},\n' for row in rows)+'};\n')
