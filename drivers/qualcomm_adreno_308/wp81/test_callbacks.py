"""Run the actual ARMNT UMD and its standalone callback fixture, without a GPU."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'compiler-win/tools'))
from test_local import ArmCompilerMachine


class Fixture(ArmCompilerMachine):
    exited = False

    def _service(self, u, address, size, data):
        symbol = self.services.get(address)
        if symbol == ('kernelbase.dll', 'ExitProcess'):
            self.exited = self.reached_stop = True
            u.emu_stop()
        elif symbol == ('kernelbase.dll', 'GetEnvironmentVariableW'):
            # Run the default mode, without the optional strict-mode variable.
            self._finish(0)
        elif symbol in (('kernelbase.dll','GetModuleHandleW'),('kernelbase.dll','LoadLibraryExW')):
            name=bytes(u.mem_read(self.reg(0),100)).decode('utf-16le','ignore').split('\0')[0]
            assert name.lower().split('\\')[-1]=='j250compiler.dll',name
            self._finish(self.images.get('j250compiler.dll',(None,0))[1])
        elif symbol==('kernelbase.dll','GetProcAddress'):
            assert self.reg(0)==self.images['j250compiler.dll'][1]
            self._finish(self.exports['j250compiler.dll',self.cstring(self.reg(1)).decode()])
        else:
            super()._service(u, address, size, data)


if __name__ == '__main__':
    folder = root/'build/wp81/experimental'
    machine = Fixture()
    machine.load(folder/'j250umd11.dll')
    machine.load(folder/'test11.exe')
    pe, base = machine.images['test11.exe']
    code = machine.invoke_address(base + pe.u32(pe.opt+16))
    if not machine.exited or code:
        raise SystemExit(f'Failed ARM callback fixture: {code}')
    print('PASS: ARMNT OpenAdapter10_2, version negotiation, create device, RGBA/BGRA clear and copy (modeled kernel callbacks)')
