/* FatFS's integer.h as the Wii's kernel builds it (its non-Windows branch), forced in ahead of it
 * (-include) for the host tests: on a Windows host integer.h would take windows.h's types and TCHAR
 * (char), not the kernel's (UTF-16 names). Its guard, _FF_INTEGER, then skips the real one. */
#ifndef _FF_INTEGER
#define _FF_INTEGER
typedef int INT;
typedef unsigned int UINT;
typedef unsigned char BYTE;
typedef short SHORT;
typedef unsigned short WORD;
typedef unsigned short WCHAR;
typedef long LONG;
typedef unsigned long DWORD;	/* (32 bits on the Windows hosts the tests run on, as on the ARM) */
typedef unsigned long long QWORD;
#endif
