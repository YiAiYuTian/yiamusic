#include "app/crash_handler.h"

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>
#include <string.h>

/* 取 exe 所在目录（含尾分隔符） */
static int exe_directory(char* out, size_t cap)
{
    char path[MAX_PATH];
    DWORD length = GetModuleFileNameA(NULL, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
    {
        return 0;
    }
    char* slash = strrchr(path, '\\');
    if (slash == NULL)
    {
        return 0;
    }
    slash[1] = '\0';
    if (strlen(path) + 1 > cap)
    {
        return 0;
    }
    snprintf(out, cap, "%s", path);
    return 1;
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS* info)
{
    char dir[MAX_PATH];
    char dump_path[MAX_PATH + 16];
    char text_path[MAX_PATH + 24];
    if (exe_directory(dir, sizeof(dir)))
    {
        snprintf(dump_path, sizeof(dump_path), "%syiamusic.dmp", dir);
        snprintf(text_path, sizeof(text_path), "%syiamusic.crash.txt", dir);
    }
    else
    {
        snprintf(dump_path, sizeof(dump_path), "%s", "yiamusic.dmp");
        snprintf(text_path, sizeof(text_path), "%s", "yiamusic.crash.txt");
    }

    HANDLE dump_file = CreateFileA(dump_path, GENERIC_WRITE, 0, NULL,
                                   CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (dump_file != INVALID_HANDLE_VALUE)
    {
        MINIDUMP_EXCEPTION_INFORMATION mei;
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = info;
        mei.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump_file,
                          (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithDataSegs),
                          (info != NULL) ? &mei : NULL, NULL, NULL);
        CloseHandle(dump_file);
    }

    unsigned long code = 0;
    void* address = NULL;
    if (info != NULL && info->ExceptionRecord != NULL)
    {
        code = (unsigned long)info->ExceptionRecord->ExceptionCode;
        address = info->ExceptionRecord->ExceptionAddress;
    }

    char text[512];
    int length = snprintf(text, sizeof(text),
                          "yiamusic crashed\n"
                          "exception=0x%08lX\n"
                          "address=%p\n"
                          "dump=%s\n",
                          code, address, dump_path);
    HANDLE text_file = CreateFileA(text_path, GENERIC_WRITE, 0, NULL,
                                   CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (text_file != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        WriteFile(text_file, text, (DWORD)length, &written, NULL);
        CloseHandle(text_file);
    }

    return EXCEPTION_EXECUTE_HANDLER;
}
#else
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void crash_signal_handler(int sig)
{
    char text[8192];
    int length = snprintf(text, sizeof(text),
                          "yiamusic crashed\nsignal=%d (%s)\n", sig, strsignal(sig));
    int fd = open("yiamusic.crash.txt", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd >= 0 && length > 0)
    {
        write(fd, text, (size_t)length);
        void* frames[64];
        int count = backtrace(frames, 64);
        backtrace_symbols_fd(frames, count, fd);
    }
    if (fd >= 0)
    {
        close(fd);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}
#endif

void crash_handler_install(void)
{
#ifdef _WIN32
    SetUnhandledExceptionFilter(crash_filter);
#else
    static const int signals[] = { SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE };
    for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++)
    {
        signal(signals[i], crash_signal_handler);
    }
#endif
}
