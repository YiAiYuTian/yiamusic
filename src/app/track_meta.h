#ifndef YIA_TRACK_META_H
#define YIA_TRACK_META_H

/*
 * 曲目元数据缓存（按路径键）：
 * 播放列表行/插件查询某首曲目的标题/艺术家/专辑/时长时，首次惰性打开解码器读标签，
 * 之后按路径命中缓存；播放列表移动/删除/洗牌都不影响（路径不变）。
 * URL 流不打开网络，仅回退文件名。
 */

struct track_meta_view
{
    const char* path;
    const char* title;
    const char* artist;
    const char* album;
    double duration;
};

void track_meta_init(void);
void track_meta_shutdown(void);

/* 成功返回 1；out 指向缓存内部字符串（宿主退出前有效） */
int track_meta_get(const char* path, struct track_meta_view* out);

/* 已缓存条目数（诊断用） */
int track_meta_count(void);

#endif /* YIA_TRACK_META_H */
