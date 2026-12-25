/* planted.c - stands for a DLL that someone else put there: says on the disk that it ran */
#include <windows.h>
BOOL WINAPI start(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) CloseHandle(CreateFileW(L"C:\\planted.txt", GENERIC_WRITE, 7, NULL, CREATE_ALWAYS, 0, NULL));
    return TRUE;
}
