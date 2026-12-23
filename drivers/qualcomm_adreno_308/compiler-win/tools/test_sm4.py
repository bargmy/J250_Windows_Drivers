from test_local import *
b=ROOT/'build-arm'
dll=b/'adreno308_compiler.dll'
for stage in sys.argv[1:] or ['vs','ps']:
 blob=(b/(stage+'.cso')).read_bytes()
 count=struct.unpack_from('<I',blob,28)[0]
 offsets=struct.unpack_from('<%dI'%count,blob,32)
 start=next(i for i in offsets if blob[i:i+4]==b'SHDR')
 n=struct.unpack_from('<I',blob,start+4)[0]
 data=blob[start+8:start+8+n]
 print(stage,n,hex(struct.unpack_from('<I',data)[0]),flush=True)
 m=ArmCompilerMachine()
 m.load(dll)
 m.initialize(dll.name)
 source=m.allocate(n);m.u.mem_write(source,data)
 result=m.allocate(ARM_RESULT_BYTES)
 status=m.invoke(dll.name,'j250_test_compile_sm4',[source,n//4,result])
 if status:raise RuntimeError((status,m.log[-5:]))
 raw=bytes(m.u.mem_read(result,ARM_RESULT_BYTES))
 version,cb,chip,address=struct.unpack_from('<IIII',raw)
 assert cb==ARM_RESULT_BYTES and chip==0x03000620
 meta=struct.pack('<II',version,chip)+raw[16:]
 parsed=decode(meta)
 binary=bytes(m.u.mem_read(address,parsed['bytes']))
 assert len(binary)>0
 print(stage,len(binary),hashlib.sha256(binary).hexdigest(),flush=True)
 (b/(stage+'.ir3')).write_bytes(binary)
 (b/(stage+'.metadata')).write_bytes(meta)
 m.invoke(dll.name,'j250_ir3_binary_free',[result])
 m.detach(dll.name)
