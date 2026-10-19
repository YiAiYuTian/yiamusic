#ifndef YIA_CRASH_HANDLER_H
#define YIA_CRASH_HANDLER_H

/* 跨平台崩溃兜底：所有平台统一用 signal 处理器写 yiamusic.crash.txt。 */
void crash_handler_install(void);

#endif /* YIA_CRASH_HANDLER_H */
