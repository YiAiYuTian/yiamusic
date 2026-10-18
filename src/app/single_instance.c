#include "app/single_instance.h"

#ifdef _WIN32
#include <windows.h>

static HANDLE g_instance_mutex = NULL;
/* 按进程可执行文件名寻找已有实例窗口（标题会随曲目变化，不能按标题找） */
static BOOL CALLBACK find_instance_window(HWND hwnd, LPARAM lparam)
{
    if (!IsWindowVisible(hwnd))
    {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId())
    {
        return TRUE;
    }

    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == NULL)
    {
        return TRUE;
    }

    wchar_t image[MAX_PATH];
    DWORD image_size = MAX_PATH;
    BOOL ok = QueryFullProcessImageNameW(process, 0, image, &image_size);
    CloseHandle(process);
    if (!ok)
    {
        return TRUE;
    }

    const wchar_t* base = wcsrchr(image, L'\\');
    base = (base != NULL) ? base + 1 : image;
    if (_wcsicmp(base, L"yiamusic.exe") != 0)
    {
        return TRUE;
    }

    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    *(HWND*)lparam = hwnd;
    return FALSE;
}
#else
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <unistd.h>

static int g_lock_fd = -1;
#endif

int single_instance_acquire(void)
{
#ifdef _WIN32
    /* Local\：同一登录会话内唯一；进程退出后互斥体自动释放。
       必须先清空 last-error：CreateMutexW 在新建时不会设置它，
       否则可能读到调用方残留的 ERROR_ALREADY_EXISTS 而误判。 */
    SetLastError(0);
    g_instance_mutex = CreateMutexW(NULL, TRUE, L"Local\\yiamusic_single_instance");
    if (g_instance_mutex == NULL)
    {
        return 1;   /* 创建失败时放行，不能因为守卫故障拒绝启动 */
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        HWND existing = NULL;
        EnumWindows(find_instance_window, (LPARAM)&existing);
        return 0;
    }
    return 1;
#else
    /* Linux：XDG_RUNTIME_DIR 下的 flock；进程退出自动释放。
       只做守卫，不负责激活已有窗口（X11 下第三方工具可完成）。 */
    const char* runtime_dir = getenv("XDG_RUNTIME_DIR");
    char path[512];
    if (runtime_dir != NULL && runtime_dir[0] != '\0')
    {
        snprintf(path, sizeof(path), "%s/yiamusic.lock", runtime_dir);
    }
    else
    {
        snprintf(path, sizeof(path), "/tmp/yiamusic-%d.lock", (int)getuid());
    }
    g_lock_fd = open(path, O_CREAT | O_RDWR, 0600);
    if (g_lock_fd < 0)
    {
        return 1;   /* 守卫不可用时不拒绝启动 */
    }
    if (flock(g_lock_fd, LOCK_EX | LOCK_NB) != 0)
    {
        close(g_lock_fd);
        g_lock_fd = -1;
        return 0;
    }
    return 1;
#endif
}
