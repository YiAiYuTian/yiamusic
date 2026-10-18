#ifndef YIA_CRASH_HANDLER_H
#define YIA_CRASH_HANDLER_H

/*
 * 未处理异常兜底（Windows）：写 yiamusic.dmp（MiniDump）+ yiamusic.crash.txt，
 * 便于事后用 WinDbg / Visual Studio 打开定位崩溃点。
 * 只在崩溃路径执行，不影响正常流程；非 Windows 为空实现。
 */
void crash_handler_install(void);

#endif /* YIA_CRASH_HANDLER_H */
