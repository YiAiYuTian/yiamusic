#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L   /* readlink */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

/*
 * yiamusic.exe —— 薄启动器：
 * - 默认加载同目录 yiacore.dll（软件基础功能：渲染/音频/解码/内置 UI/插件宿主）
 *   并调用其唯一入口 yia_core_entry
 * - yiamusic.ini 里 `core = 0` 可关闭核心：仅打印日志退出
 *   （配合插件系统可让自研插件完全接管界面，见 README）
 * - Release 为窗口子系统（无控制台），日志由核心写入 yiamusic.log
 */

typedef int (*yia_core_entry_fn)(int argc, char** argv);

/* 轻量 ini 探测：yiamusic.ini 中 `core = 0` 时返回 0（跳过核心加载） */
static int launcher_core_enabled(void)
{
    FILE* ini = NULL;
#ifdef _MSC_VER
    fopen_s(&ini, "yiamusic.ini", "rb");
#else
    ini = fopen("yiamusic.ini", "rb");
#endif
    if (ini == NULL)
    {
        return 1;   /* 无配置文件 = 默认启用 */
    }

    char line[256];
    int enabled = 1;
    while (fgets(line, sizeof(line), ini) != NULL)
    {
        int key_match = (line[0] == 'c' || line[0] == 'C') &&
                        (line[1] == 'o') && (line[2] == 'r') && (line[3] == 'e');
        if (key_match)
        {
            const char* cursor = line + 4;
            while (*cursor == ' ' || *cursor == '\t')
            {
                cursor++;
            }
            if (*cursor == '=')
            {
                cursor++;
                while (*cursor == ' ' || *cursor == '\t')
                {
                    cursor++;
                }
                if (*cursor == '0')
                {
                    enabled = 0;
                }
                break;
            }
        }
    }
    fclose(ini);
    return enabled;
}

/* 单实例守卫在 yiacore 内（app/single_instance.c）：
   命名互斥体 + 按进程名激活已有窗口，且正确处理 CreateMutex 的 last-error。 */

static int launcher_main(int argc, char** argv)
{
#ifdef _WIN32
    HMODULE core = LoadLibraryA("yiacore.dll");
#else
    /* 先按可执行文件所在目录找 libyiacore.so（扁平发布包：yiamusic 与 .so 同级） */
    void* core = NULL;
    char exe_path[4096];
    ssize_t exe_len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (exe_len > 0)
    {
        exe_path[exe_len] = '\0';
        char* slash = strrchr(exe_path, '/');
        if (slash != NULL)
        {
            *slash = '\0';
            char core_path[4200];
            snprintf(core_path, sizeof(core_path), "%s/libyiacore.so", exe_path);
            core = dlopen(core_path, RTLD_NOW | RTLD_LOCAL);
        }
    }
    if (core == NULL)
    {
        core = dlopen("libyiacore.so", RTLD_NOW | RTLD_LOCAL);
    }
    if (core == NULL)
    {
        core = dlopen("./libyiacore.so", RTLD_NOW | RTLD_LOCAL);
    }
#endif

    if (core == NULL)
    {
        if (!launcher_core_enabled())
        {
            fprintf(stderr, "yiamusic: 核心已按配置禁用（core = 0），仅启动器运行\n");
            return 0;
        }
#ifdef _WIN32
        fprintf(stderr, "yiamusic: 无法加载 yiacore.dll，请确认其位于可执行文件同目录\n");
#else
        fprintf(stderr, "yiamusic: 无法加载 libyiacore.so：%s\n", dlerror());
#endif
        return 1;
    }

#ifdef _WIN32
    yia_core_entry_fn entry = (yia_core_entry_fn)GetProcAddress(core, "yia_core_entry");
    if (entry == NULL)
    {
        fprintf(stderr, "yiamusic: yiacore.dll 缺少导出 yia_core_entry\n");
        return 1;
    }
    return entry(argc, argv);
#else
    yia_core_entry_fn entry = (yia_core_entry_fn)dlsym(core, "yia_core_entry");
    if (entry == NULL)
    {
        fprintf(stderr, "yiamusic: libyiacore.so 缺少导出 yia_core_entry：%s\n", dlerror());
        return 1;
    }
    return entry(argc, argv);
#endif
}

#ifdef _WIN32
/* Release 窗口子系统入口；与 main 并存，链接器按子系统选择 */
int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, PSTR command_line, int show_command)
{
    (void)instance;
    (void)previous;
    (void)command_line;
    (void)show_command;
    return launcher_main(__argc, __argv);
}
#endif

int main(int argc, char** argv)
{
    return launcher_main(argc, argv);
}
