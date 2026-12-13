#include "private.h"
static D3DKMT_ENUMADAPTERS adapters;
static DWORD samples[121][4];
void mainCRTStartup(void){
    HMODULE lib=LoadLibraryW(L"gdi32.dll");
    PFND3DKMT_ENUMADAPTERS enumerate=(PFND3DKMT_ENUMADAPTERS)GetProcAddress(lib,"D3DKMTEnumAdapters");
    PFND3DKMT_CLOSEADAPTER close=(PFND3DKMT_CLOSEADAPTER)GetProcAddress(lib,"D3DKMTCloseAdapter");
    PFND3DKMT_WAITFORVERTICALBLANKEVENT wait=(PFND3DKMT_WAITFORVERTICALBLANKEVENT)GetProcAddress(lib,"D3DKMTWaitForVerticalBlankEvent");
    PFND3DKMT_GETSCANLINE scan=(PFND3DKMT_GETSCANLINE)GetProcAddress(lib,"D3DKMTGetScanLine");
    if(!enumerate||!close||!wait||!scan)ExitProcess(501);
    if(enumerate(&adapters)<0)ExitProcess(502);
    DWORD result=503;
    for(UINT i=0;i<adapters.NumAdapters;i++){
        D3DKMT_CLOSEADAPTER a={adapters.Adapters[i].hAdapter};
        if(result==503 && adapters.Adapters[i].NumOfSources){
            D3DKMT_WAITFORVERTICALBLANKEVENT w={a.hAdapter,0,0};
            D3DKMT_GETSCANLINE s={0};s.hAdapter=a.hAdapter;
            LARGE_INTEGER now;
            QueryPerformanceFrequency(&now);
            samples[0][0]=now.LowPart;
            result=0;
            for(UINT j=1;j<=120;j++){
                NTSTATUS hr=wait(&w);
                QueryPerformanceCounter(&now);
                samples[j][0]=now.LowPart;samples[j][1]=hr;
                samples[j][2]=scan(&s);samples[j][3]=s.ScanLine|(s.InVerticalBlank<<16);
                if(hr<0){result=hr;break;}
            }
        }
        (void)close(&a);
    }
    HANDLE f=CreateFileW(L"vsync.bin",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    DWORD n;
    if(f==INVALID_HANDLE_VALUE||!WriteFile(f,samples,sizeof(samples),&n,NULL))ExitProcess(505);
    CloseHandle(f);ExitProcess(result);
}
