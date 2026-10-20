#include "app/app.h"
#include "utils/std.h"
#include "app/crash_handler.h"
#include "app/single_instance.h"
#include "utils/logger.h"
#include "utils/memory.h"

#include <stdio.h>

/*
 * 核心入口（编译进 yiacore.dll）：
 * - 启动 / 运行 / 退出全流程（SDL、渲染、音频、解码、插件装载都在本模块）
 * - 由 yiamusic.exe 薄启动器 LoadLibrary 后调用 yia_core_entry
 * - Release 无控制台：logger 文件输出落盘 yiamusic.log（含插件日志）
 */

YIA_CORE_API int yia_core_entry(int argc, char** argv)
{
    /* 单实例：已有实例时激活其窗口并静默退出（不截断对方日志） */
    if (!single_instance_acquire())
    {
        return 0;
    }

#ifdef NDEBUG
    const char* base_path = SDL_GetBasePath();
    if (base_path != NULL)
    {
        char log_path[1024];
        yia_snprintf(log_path, sizeof(log_path), "%syiamusic.log", base_path);
        logger_set_file_output(log_path);
    }
#endif

    crash_handler_install();

    /* 诊断开关：仅用于验证 minidump 链路，正常启动不会走到这里 */
    for (int i = 1; i < argc; i++)
    {
        if (yia_strcmp(argv[i], "--crash-test") == 0)
        {
            LOG_INFO("main: --crash-test 触发空指针异常（验证 minidump）");
            volatile int* crash = NULL;
            *crash = 1;
        }
    }

    struct app_context_s* app = app_create();
    if (app == NULL)
    {
        LOG_ERROR("main: 创建应用上下文失败");
        return 1;
    }

    if (app_initialize(app, argc, argv) != 0)
    {
        LOG_ERROR("main: 初始化失败: %s", SDL_GetError());
        app_destroy(app);
        return 1;
    }

    app_run(app);

    app_destroy(app);
    return 0;
}
