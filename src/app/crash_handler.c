#include "app/crash_handler.h"

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include <signal.h>
#include <stdio.h>
#include <string.h>

#ifndef _WIN32
#include <execinfo.h>
#include <unistd.h>
#endif

static const char* crash_signal_name(int sig)
{
    switch (sig)
    {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
#ifdef SIGBUS
    case SIGBUS: return "SIGBUS";
#endif
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    default: return "signal";
    }
}

static void crash_signal_handler(int sig)
{
    char text[8192];
    int length = snprintf(text, sizeof(text),
                          "yiamusic crashed\nsignal=%d (%s)\n", sig,
                          crash_signal_name(sig));

    FILE* file = fopen("yiamusic.crash.txt", "wb");
    if (file != NULL)
    {
        if (length > 0)
        {
            fwrite(text, 1, (size_t)length, file);
        }
#ifndef _WIN32
        void* frames[64];
        int count = backtrace(frames, 64);
        backtrace_symbols_fd(frames, count, fileno(file));
#endif
        fclose(file);
    }

    signal(sig, SIG_DFL);
    raise(sig);
}

void crash_handler_install(void)
{
    static const int signals[] =
    {
        SIGSEGV, SIGABRT,
#ifdef SIGBUS
        SIGBUS,
#endif
        SIGILL, SIGFPE
    };

    for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++)
    {
#ifndef _WIN32
        struct sigaction action;
        memset(&action, 0, sizeof(action));
        action.sa_handler = crash_signal_handler;
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_RESETHAND;
        sigaction(signals[i], &action, NULL);
#else
        signal(signals[i], crash_signal_handler);
#endif
    }
}
