#ifndef YIA_SINGLE_INSTANCE_H
#define YIA_SINGLE_INSTANCE_H

/*
 * 单实例守卫：命名互斥体 + 激活已有窗口。
 * 返回 1 = 本进程是唯一实例；返回 0 = 已有实例在运行（已尝试恢复/置前其窗口）。
 * 非 Windows 平台恒返回 1。
 */
int single_instance_acquire(void);

#endif /* YIA_SINGLE_INSTANCE_H */
