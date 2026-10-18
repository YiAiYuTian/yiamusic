/*
 * shader_compile —— 构建期着色器预编译工具
 *
 * 用法：shader_compile <输出头文件> <着色器目录>
 *   遍历目录内 *.hlsl，按文件名后缀决定 target：
 *     *.vert.hlsl -> vs_5_1，*.frag.hlsl -> ps_5_1
 *   以与运行时完全相同的 flags（STRICTNESS | OPTIMIZATION_LEVEL3）调用 D3DCompile，
 *   把编译出的 DXBC 字节数组 + 大小表 + 查找函数写入 C 头文件（shaders_dxbc.h）。
 *
 * 由 CMake 的 gen_shaders 目标驱动，构建期执行一次；发布产物（yiacore.dll）
 * 直接内嵌 DXBC，运行时不再做任何着色器编译。
 *
 * 仅随构建使用，不参与安装。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3dcompiler.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- 简单目录枚举（仅 .hlsl） ---------------- */
typedef struct
{
    char* name;        /* 文件名（含 .hlsl 后缀，与运行时查找键一致） */
    char* stem;        /* 去掉扩展名的文件名（用于生成 C 标识符） */
    char* data;
    size_t size;
} shader_file_t;

static int ends_with(const char* s, const char* suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

static int list_shaders(const char* dir, shader_file_t** out, size_t* out_count)
{
    char pattern[512];
    _snprintf_s(pattern, sizeof(pattern), _TRUNCATE, "%s\\*.hlsl", dir);

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
    {
        fprintf(stderr, "shader_compile: 无法枚举 %s（错误 %lu）\n", pattern, GetLastError());
        return 0;
    }

    size_t count = 0, cap = 0;
    shader_file_t* files = NULL;

    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        {
            if (count == cap)
            {
                cap = cap ? cap * 2 : 8;
                shader_file_t* nf = (shader_file_t*)realloc(files, cap * sizeof(shader_file_t));
                if (nf == NULL) { fprintf(stderr, "shader_compile: 内存不足\n"); FindClose(h); free(files); return 0; }
                files = nf;
            }
            shader_file_t* f = &files[count++];
            memset(f, 0, sizeof(*f));
            f->name = _strdup(fd.cFileName);
            /* stem：去掉尾缀 "vert.hlsl"/"frag.hlsl"，把 "." 替换为 "_" 得合法 C 标识符 */
            char* dot = strrchr(fd.cFileName, '.');
            size_t stem_len = dot ? (size_t)(dot - fd.cFileName) : strlen(fd.cFileName);
            f->stem = (char*)malloc(stem_len + 1);
            memcpy(f->stem, fd.cFileName, stem_len);
            f->stem[stem_len] = '\0';
            for (char* p = f->stem; *p; p++) if (*p == '.' || *p == '-') *p = '_';

            char full[512];
            _snprintf_s(full, sizeof(full), _TRUNCATE, "%s\\%s", dir, fd.cFileName);
            FILE* fp = fopen(full, "rb");
            if (fp == NULL) { fprintf(stderr, "shader_compile: 无法打开 %s\n", full); FindClose(h); return 0; }
            fseek(fp, 0, SEEK_END);
            long len = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            f->data = (char*)malloc(len > 0 ? (size_t)len : 1);
            f->size = fread(f->data, 1, (size_t)len, fp);
            fclose(fp);
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
    *out = files;
    *out_count = count;
    return 1;
}

/* ---------------- D3DCompile -> DXBC ---------------- */
static const char* pick_target(const char* filename)
{
    if (ends_with(filename, ".vert.hlsl")) return "vs_5_1";
    if (ends_with(filename, ".frag.hlsl")) return "ps_5_1";
    return NULL;
}

typedef struct
{
    unsigned char* data;
    size_t size;
} dxbc_blob_t;

static int compile_one(const shader_file_t* f, dxbc_blob_t* out)
{
    const char* target = pick_target(f->name);
    if (target == NULL)
    {
        fprintf(stderr, "shader_compile: %s 不是 .vert.hlsl/.frag.hlsl，跳过\n", f->name);
        return 0;
    }

    ID3DBlob* code = NULL;
    ID3DBlob* err = NULL;
    HRESULT hr = D3DCompile(f->data, f->size, f->name, NULL, NULL, "main", target,
                            D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
                            0, &code, &err);
    if (FAILED(hr))
    {
        fprintf(stderr, "shader_compile: 编译 %s 失败（HRESULT 0x%08lX）:\n", f->name, (unsigned long)hr);
        if (err != NULL)
        {
            fprintf(stderr, "%.*s\n", (int)err->lpVtbl->GetBufferSize(err),
                    (const char*)err->lpVtbl->GetBufferPointer(err));
            err->lpVtbl->Release(err);
        }
        return 0;
    }
    if (err != NULL) err->lpVtbl->Release(err);

    size_t size = (size_t)code->lpVtbl->GetBufferSize(code);
    const void* ptr = code->lpVtbl->GetBufferPointer(code);
    out->data = (unsigned char*)malloc(size);
    memcpy(out->data, ptr, size);
    out->size = size;
    code->lpVtbl->Release(code);
    return 1;
}

/* ---------------- 输出 C 头 ---------------- */
static void write_blob_array(FILE* fp, const char* ident, const unsigned char* data, size_t size)
{
    fprintf(fp, "static const unsigned char %s[] = {", ident);
    for (size_t i = 0; i < size; i++)
    {
        if (i % 20 == 0) fprintf(fp, "\n    ");
        fprintf(fp, "0x%02X,", data[i]);
    }
    fprintf(fp, "\n};\n\n");
}

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        fprintf(stderr, "用法: shader_compile <输出.h> <着色器目录>\n");
        return 1;
    }

    shader_file_t* files = NULL;
    size_t count = 0;
    if (!list_shaders(argv[2], &files, &count) || count == 0)
    {
        fprintf(stderr, "shader_compile: 目录 %s 中没有 .hlsl 文件\n", argv[2]);
        return 1;
    }

    /* 先全部编译，任一失败则整体失败（构建期快速暴露着色器错误） */
    dxbc_blob_t* blobs = (dxbc_blob_t*)calloc(count, sizeof(dxbc_blob_t));
    for (size_t i = 0; i < count; i++)
    {
        if (!compile_one(&files[i], &blobs[i]))
        {
            fprintf(stderr, "shader_compile: 中止，修正着色器后重新构建\n");
            return 1;
        }
    }

    FILE* fp = fopen(argv[1], "wb");
    if (fp == NULL) { fprintf(stderr, "shader_compile: 无法写 %s\n", argv[1]); return 1; }

    fprintf(fp,
            "/* 自动生成：构建期预编译 HLSL -> DXBC（tools/shader_compile.c）。勿手改。 */\n"
            "#ifndef YIA_SHADERS_DXBC_H\n#define YIA_SHADERS_DXBC_H\n\n"
            "typedef struct yia_dxbc_entry\n"
            "{\n"
            "    const char* name;\n"
            "    const unsigned char* data;\n"
            "    unsigned int size;\n"
            "} yia_dxbc_entry;\n\n");

    for (size_t i = 0; i < count; i++)
    {
        char ident[256];
        _snprintf_s(ident, sizeof(ident), _TRUNCATE, "k_dxbc_%s", files[i].stem);
        write_blob_array(fp, ident, blobs[i].data, blobs[i].size);
        fprintf(fp, "static const yia_dxbc_entry k_dxbc_%s_meta =\n"
                    "    { \"%s\", %s, (unsigned int)sizeof(%s) };\n\n",
                files[i].stem, files[i].name, ident, ident);
    }

    fprintf(fp,
            "static const yia_dxbc_entry* k_dxbc_entries[] = {\n");
    for (size_t i = 0; i < count; i++)
        fprintf(fp, "    &k_dxbc_%s_meta,\n", files[i].stem);
    fprintf(fp,
            "};\n\n"
            "/* 按文件名（如 \"color.vert.hlsl\"）查找预编译 DXBC；找不到返回 NULL */\n"
            "static const yia_dxbc_entry* yia_dxbc_lookup(const char* filename)\n"
            "{\n"
            "    size_t n = sizeof(k_dxbc_entries) / sizeof(k_dxbc_entries[0]);\n"
            "    for (size_t i = 0; i < n; i++)\n"
            "    {\n"
            "        if (strcmp(k_dxbc_entries[i]->name, filename) == 0)\n"
            "            return k_dxbc_entries[i];\n"
            "    }\n"
            "    return NULL;\n"
            "}\n\n"
            "#endif /* YIA_SHADERS_DXBC_H */\n");

    fclose(fp);

    for (size_t i = 0; i < count; i++)
    {
        free(files[i].name);
        free(files[i].stem);
        free(files[i].data);
        free(blobs[i].data);
    }
    free(files);
    free(blobs);

    fprintf(stdout, "shader_compile: %d 个着色器 -> %s\n", (int)count, argv[1]);
    return 0;
}
