/* SPDX-License-Identifier: MIT
 * Standalone C DLL initialization. No fake CRT startup or C++ runtime.
 * TLS storage belongs to the Windows loader; Mesa receives detach callbacks.
 */
#include <windows.h>
#include <stdint.h>
#include <intrin.h>

uintptr_t __security_cookie=0xbb40e64eu;
uintptr_t __security_cookie_complement=~(uintptr_t)0xbb40e64eu;
unsigned long _tls_index;
static SRWLOCK exit_lock=SRWLOCK_INIT;
static void (__cdecl *exit_callbacks[64])(void);
static unsigned exit_count;
int j250_compiler_atexit(void (__cdecl *callback)(void))
{
    int result=-1;
    if(!callback)return -1;
    AcquireSRWLockExclusive(&exit_lock);
    if(exit_count<64){exit_callbacks[exit_count++]=callback;result=0;}
    ReleaseSRWLockExclusive(&exit_lock);
    return result;
}
#pragma section(".tls",read,write)
#pragma section(".tls$ZZZ",read,write)
__declspec(allocate(".tls")) unsigned char j250_tls_start=0;
__declspec(allocate(".tls$ZZZ")) unsigned char j250_tls_end=0;
#pragma section(".rdata$T",read)
__declspec(allocate(".rdata$T")) const IMAGE_TLS_DIRECTORY32 _tls_used={
    (DWORD)(uintptr_t)&j250_tls_start,(DWORD)(uintptr_t)&j250_tls_end,
    (DWORD)(uintptr_t)&_tls_index,0,0,0
};
__declspec(safebuffers) __attribute__((no_stack_protector))
void __cdecl __security_check_cookie(uintptr_t value)
{
    if(value!=__security_cookie)__fastfail(FAST_FAIL_STACK_COOKIE_CHECK_FAILURE);
}
void __threads_win32_tls_callback(void);
__declspec(safebuffers) __attribute__((no_stack_protector))
BOOL WINAPI J250CompilerDllMain(HINSTANCE instance,DWORD reason,LPVOID reserved)
{
    (void)instance;(void)reserved;
    if(reason==DLL_PROCESS_ATTACH){
        LARGE_INTEGER counter={0};FILETIME time={0};uintptr_t cookie;
        QueryPerformanceCounter(&counter);GetSystemTimeAsFileTime(&time);
        cookie=(uintptr_t)counter.LowPart^(uintptr_t)counter.HighPart^
               time.dwLowDateTime^time.dwHighDateTime^GetCurrentProcessId()^
               GetCurrentThreadId()^(uintptr_t)&cookie;
        if(!cookie || cookie==0xbb40e64eu)cookie^=0x4711a69bu;
        __security_cookie=cookie;__security_cookie_complement=~cookie;
    }else if(reason==DLL_THREAD_DETACH){
        __threads_win32_tls_callback();
    }else if(reason==DLL_PROCESS_DETACH && !reserved){
        /* CRT atexit belongs to its own DLL. Keep our callbacks local so
         * unloading this compiler cannot leave dangling process-exit code. */
        __threads_win32_tls_callback();
        while(exit_count)exit_callbacks[--exit_count]();
    }
    return TRUE;
}
