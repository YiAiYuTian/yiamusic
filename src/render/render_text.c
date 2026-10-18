#include "render/render_text.h"
#include "utils/logger.h"
#include "utils/memory.h"
#include "render/render_gpu.h"
#include "utils/utils.h"

#include <SDL3_ttf/SDL_ttf.h>

#include <math.h>

#define YIA_ATLAS_SIZE            2048
#define YIA_ATLAS_STATIC_PAGES    2     /* 静态 UI 字形页（歌名/按钮/提示等），永不淘汰 */
#define YIA_ATLAS_DYNAMIC_PAGES   4     /* 动态字形页（滚动歌词），满时淘汰最旧动态页 */
#define YIA_ATLAS_PAGE_COUNT      (YIA_ATLAS_STATIC_PAGES + YIA_ATLAS_DYNAMIC_PAGES)
#define YIA_GLYPH_TABLE_SIZE      16384 /* 2 的幂，开放寻址 */
#define YIA_ATLAS_PADDING         2   /* 字形四周透明边，避免线性采样/旧页残留渗色 */

struct glyph_entry
{
    Uint32 codepoint;
    Uint32 size;
    int used;
    float width;
    float height;
    float bearing_x;
    float bearing_y;
    float advance;
    Uint32 atlas_page;   /* 所属图集页（0..YIA_ATLAS_PAGE_COUNT-1） */
    float u0;
    float v0;
    float u1;
    float v1;
};

/* 待上传的新字形（本帧批量上传一次） */
struct pending_glyph
{
    int atlas_page;
    int atlas_x;
    int atlas_y;
    int width;
    int height;
    Uint32 data_offset;
};

#define YIA_MAX_FALLBACK_FONTS 8

struct text_context
{
    SDL_GPUDevice* device;
    TTF_Font* font;
    Uint8* font_data;      /* SDL_IOFromConstMem 引用的内存必须保持存活 */

    /* 字形级回退字体（TTF_AddFallbackFont 注册，按序自动回退） */
    TTF_Font* fallback_fonts[YIA_MAX_FALLBACK_FONTS];
    Uint8* fallback_data[YIA_MAX_FALLBACK_FONTS];
    int fallback_count;

    SDL_GPUTexture* atlas;   /* 2D 纹理数组：一层 = 一页图集 */

    /* 图集货架打包游标（每页一组） */
    int pack_x[YIA_ATLAS_PAGE_COUNT];
    int pack_y[YIA_ATLAS_PAGE_COUNT];
    int pack_row_height[YIA_ATLAS_PAGE_COUNT];
    Uint32 page_tick;                                  /* 页使用计数（LRU 依据） */
    Uint32 page_last_used[YIA_ATLAS_PAGE_COUNT];

    /* 当前 FreeType 像素尺寸与该尺寸的行高 */
    Uint32 current_size;
    float current_ascender;
    float current_descender;

    struct glyph_entry glyphs[YIA_GLYPH_TABLE_SIZE];
    int glyph_count;

    /* 待上传队列 */
    struct pending_glyph* pending;
    int pending_count;
    int pending_capacity;
    Uint8* pending_pixels;
    int pending_pixels_used;
    int pending_pixels_capacity;
};

static Uint32 glyph_hash(Uint32 codepoint, Uint32 size)
{
    Uint32 hash = codepoint * 0x9E3779B9u + size * 0x85EBCA6Bu;
    hash ^= hash >> 15;
    hash *= 0x2545F491u;
    hash ^= hash >> 13;
    return hash & (YIA_GLYPH_TABLE_SIZE - 1);
}

/* 空白/全角空格：只保留 advance，不栅格化，避免字体缺字时出现方块 */
static int text_is_space(Uint32 cp)
{
    return cp == 0x20 || cp == 0xA0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) ||
           cp == 0x202F || cp == 0x205F || cp == 0x3000;
}
/* 零宽/变体选择符/控制字符不参与栅格化，避免缺字方块或边缘脏点 */
static int text_is_invisible(Uint32 cp)
{
    return cp == 0x200B || cp == 0x200C || cp == 0x200D || cp == 0xFEFF ||
           (cp >= 0xFE00 && cp <= 0xFE0F) || cp < 0x20;
}
/* 字形基档量化：UI/歌词的字号在有限档位内栅格化，绘制时 GPU 按目标字号缩放。
   连续变化/多个相近字号复用同一基档位图，不再逐字号 FreeType 栅格化（动态
   字号动画零 miss 掉帧）。平局取大档（target <= base，偏向下缩放质量更好）。 */
static Uint32 quantize_glyph_size(float size_px)
{
    static const Uint32 tiers[] = { 12, 14, 16, 20, 24, 26, 28, 32, 40, 48, 56, 64, 80, 96, 128 };
    float best_distance = 1e9f;
    Uint32 best_tier = 16;
    for (int i = 0; i < (int)SDL_arraysize(tiers); i++)
    {
        float distance = fabsf(size_px - (float)tiers[i]);
        if (distance < best_distance - 0.01f ||
            (fabsf(distance - best_distance) < 0.01f && tiers[i] > best_tier))
        {
            best_distance = distance;
            best_tier = tiers[i];
        }
    }
    return best_tier;
}

/* ---------- 字体加载 ---------- */

static const char* const fallback_fonts[] =
{
#ifdef _WIN32
    "C:/Windows/Fonts/msyh.ttc",
    "C:/Windows/Fonts/msyhl.ttc",
    "C:/Windows/Fonts/malgun.ttf",   /* 韩文（Malgun Gothic） */
    "C:/Windows/Fonts/segoeui.ttf",
    "C:/Windows/Fonts/arial.ttf"
#else
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"
#endif
};

static int load_font_ttf(const char* path, TTF_Font** out_font, Uint8** out_data)
{
    size_t file_size = 0;
    Uint8* data = (Uint8*)SDL_LoadFile(path, &file_size);
    if (data == NULL || file_size == 0)
    {
        return -1;
    }

    SDL_IOStream* io = SDL_IOFromConstMem(data, (Sint64)file_size);
    if (io == NULL)
    {
        SDL_free(data);
        return -1;
    }
    /* closeio=true：字体关闭时 io 一并关闭；data 由调用方持有（destroy 释放） */
    *out_font = TTF_OpenFontIO(io, true, 16.0f);
    if (*out_font == NULL)
    {
        SDL_CloseIO(io);
        SDL_free(data);
        return -1;
    }
    *out_data = data;
    return 0;
}

/* ---------- 图集上传 ---------- */

static int create_atlas(struct text_context* context)
{
    SDL_GPUTextureCreateInfo texture_info;
    SDL_zero(texture_info);
    texture_info.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    texture_info.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    texture_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture_info.width = YIA_ATLAS_SIZE;
    texture_info.height = YIA_ATLAS_SIZE;
    texture_info.layer_count_or_depth = YIA_ATLAS_PAGE_COUNT;
    texture_info.num_levels = 1;
    texture_info.sample_count = SDL_GPU_SAMPLECOUNT_1;

    context->atlas = SDL_CreateGPUTexture(context->device, &texture_info);
    if (context->atlas == NULL)
    {
        LOG_ERROR("render_text: 创建图集纹理失败: %s", SDL_GetError());

        return -1;
    }
    SDL_SetGPUTextureName(context->device, context->atlas, "text_atlas");

    /* 整图清零（创建后的纹理内容未定义） */
    SDL_GPUTransferBufferCreateInfo transfer_info;
    SDL_zero(transfer_info);
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = YIA_ATLAS_SIZE * YIA_ATLAS_SIZE;

    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(context->device, &transfer_info);
    if (transfer == NULL)
    {
        return -1;
    }

    Uint8* mapped = (Uint8*)SDL_MapGPUTransferBuffer(context->device, transfer, false);
    SDL_memset(mapped, 0, (size_t)YIA_ATLAS_SIZE * YIA_ATLAS_SIZE);
    SDL_UnmapGPUTransferBuffer(context->device, transfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(context->device);
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);

    SDL_GPUTextureTransferInfo source;
    SDL_zero(source);
    source.transfer_buffer = transfer;
    source.offset = 0;
    source.pixels_per_row = YIA_ATLAS_SIZE;
    source.rows_per_layer = YIA_ATLAS_SIZE;

    for (int layer = 0; layer < YIA_ATLAS_PAGE_COUNT; layer++)
    {
        SDL_GPUTextureRegion destination;
        SDL_zero(destination);
        destination.texture = context->atlas;
        destination.layer = (Uint32)layer;   /* 2D 数组：layer 才是层索引（z 为 3D 深度偏移） */
        destination.w = YIA_ATLAS_SIZE;
        destination.h = YIA_ATLAS_SIZE;
        destination.d = 1;

        SDL_UploadToGPUTexture(copy_pass, &source, &destination, false);
    }
    SDL_EndGPUCopyPass(copy_pass);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_WaitForGPUIdle(context->device);
    SDL_ReleaseGPUTransferBuffer(context->device, transfer);

    return 0;
}

static int ensure_pending_space(struct text_context* context, int pixel_bytes)
{
    if (context->pending_count >= context->pending_capacity)
    {
        int new_capacity = context->pending_capacity == 0 ? 64 : context->pending_capacity * 2;
        struct pending_glyph* grown = (struct pending_glyph*)yia_realloc(
            context->pending, (size_t)new_capacity * sizeof(struct pending_glyph));
        if (grown == NULL)
        {
            return -1;
        }
        context->pending = grown;
        context->pending_capacity = new_capacity;
    }

    if (context->pending_pixels_used + pixel_bytes > context->pending_pixels_capacity)
    {
        int new_capacity = context->pending_pixels_capacity == 0 ? 256 * 1024 : context->pending_pixels_capacity;
        while (context->pending_pixels_used + pixel_bytes > new_capacity)
        {
            new_capacity *= 2;
        }
        Uint8* grown = (Uint8*)yia_realloc(context->pending_pixels, (size_t)new_capacity);
        if (grown == NULL)
        {
            return -1;
        }
        context->pending_pixels = grown;
        context->pending_pixels_capacity = new_capacity;
    }
    return 0;
}

/* ---------- 字形缓存 ---------- */

static struct glyph_entry* glyph_table_find(struct text_context* context, Uint32 codepoint, Uint32 size)
{
    Uint32 slot = glyph_hash(codepoint, size);
    for (int probe = 0; probe < YIA_GLYPH_TABLE_SIZE; probe++)
    {
        struct glyph_entry* entry = &context->glyphs[(slot + (Uint32)probe) & (YIA_GLYPH_TABLE_SIZE - 1)];
        if (!entry->used)
        {
            return NULL;
        }
        if (entry->codepoint == codepoint && entry->size == size)
        {
            return entry;
        }
    }
    return NULL;
}

/* 淘汰单个图集页：清掉引用该页的全部字形表项并重置页游标（LRU 粒度 = 整页）。
 * 旧字形不再被引用（其图集区域可能被新字形覆盖，但不会再有绘制指向它）。 */
static void glyph_evict_page(struct text_context* context, int page)
{
    int kept = 0;
    for (int i = 0; i < YIA_GLYPH_TABLE_SIZE; i++)
    {
        if (context->glyphs[i].used && (int)context->glyphs[i].atlas_page == page)
        {
            context->glyphs[i].used = 0;
        }
        else if (context->glyphs[i].used)
        {
            kept++;
        }
    }
    context->glyph_count = kept;
    context->pack_x[page] = 0;
    context->pack_y[page] = 0;
    context->pack_row_height[page] = 0;
    context->page_last_used[page] = 0;
}

/* 返回区内最近未使用的一页（淘汰候选）。区：0=静态（页 0..STATIC-1），1=动态 */
static int evict_candidate_page(struct text_context* context, int dynamic)
{
    int first = dynamic ? YIA_ATLAS_STATIC_PAGES : 0;
    int count = dynamic ? YIA_ATLAS_DYNAMIC_PAGES : YIA_ATLAS_STATIC_PAGES;
    int best = first;
    Uint32 oldest = context->page_last_used[first];
    for (int i = first + 1; i < first + count; i++)
    {
        if (context->page_last_used[i] < oldest)
        {
            oldest = context->page_last_used[i];
            best = i;
        }
    }
    return best;
}

/* 为 dynamic/static 字形选择分配页：优先最近使用的可放页（聚合同页利于整页淘汰）；
 * 全区页都放不下时淘汰最旧页并返回。 */
static int select_page(struct text_context* context, int dynamic, int glyph_height)
{
    int first = dynamic ? YIA_ATLAS_STATIC_PAGES : 0;
    int count = dynamic ? YIA_ATLAS_DYNAMIC_PAGES : YIA_ATLAS_STATIC_PAGES;

    int best = -1;
    Uint32 newest = 0;
    for (int i = first; i < first + count; i++)
    {
        if (context->pack_y[i] + glyph_height <= YIA_ATLAS_SIZE)
        {
            if (best == -1 || context->page_last_used[i] > newest)
            {
                best = i;
                newest = context->page_last_used[i];
            }
        }
    }
    if (best >= 0)
    {
        return best;
    }

    LOG_WARN(SDL_LOG_CATEGORY_APPLICATION,
             "render_text: 图集已满（%s 区），淘汰最旧页",
             dynamic ? "动态" : "静态");
    int victim = evict_candidate_page(context, dynamic);
    glyph_evict_page(context, victim);
    return victim;
}

static struct glyph_entry* glyph_table_insert(struct text_context* context, Uint32 codepoint, Uint32 size)
{
    Uint32 slot = glyph_hash(codepoint, size);
    for (int probe = 0; probe < YIA_GLYPH_TABLE_SIZE; probe++)
    {
        struct glyph_entry* entry = &context->glyphs[(slot + (Uint32)probe) & (YIA_GLYPH_TABLE_SIZE - 1)];
        if (!entry->used)
        {
            SDL_zero(*entry);
            entry->used = 1;
            entry->codepoint = codepoint;
            entry->size = size;
            context->glyph_count++;
            return entry;
        }
    }
    return NULL;   /* 表满 */
}

static int set_face_size(struct text_context* context, Uint32 size)
{
    if (context->current_size == size)
    {
        return 0;
    }
    /* SDL3_ttf：显式 72 DPI 使 ptsize 数值等于像素高度 */
    if (!TTF_SetFontSizeDPI(context->font, (float)size, 72, 72))
    {
        return -1;
    }
    /* fallback 字体需与主字体同字号（TTF_AddFallbackFont 约定） */
    for (int i = 0; i < context->fallback_count; i++)
    {
        TTF_SetFontSizeDPI(context->fallback_fonts[i], (float)size, 72, 72);
    }
    context->current_size = size;
    context->current_ascender = (float)TTF_GetFontAscent(context->font);
    context->current_descender = (float)TTF_GetFontDescent(context->font);
    return 0;
}

/* 光栅化一个字形并打包进图集，返回缓存项（失败返回 NULL） */
static struct glyph_entry* rasterize_glyph(struct text_context* context, Uint32 codepoint,
                                           Uint32 size, int dynamic)
{
    struct glyph_entry* entry = glyph_table_insert(context, codepoint, size);
    if (entry == NULL)
    {
        /* 字形表耗尽：淘汰动态区最旧页释放表项（静态 UI 页受保护） */
        LOG_WARN(SDL_LOG_CATEGORY_APPLICATION,
                 "render_text: 字形表耗尽（U+%04X size %u），淘汰动态最旧页", codepoint, size);
        glyph_evict_page(context, evict_candidate_page(context, 1));
        entry = glyph_table_insert(context, codepoint, size);
        if (entry == NULL)
        {
            return NULL;
        }
    }

    if (set_face_size(context, size) != 0)
    {
        LOG_WARN(SDL_LOG_CATEGORY_APPLICATION,
                 "render_text: 主字体设尺寸失败（U+%04X size %u）", codepoint, size);
        entry->used = 0;
        return NULL;
    }

    /* 字形度量（TTF_GetGlyphMetrics 经注册的 fallback 自动解析缺失码点） */
    int minx = 0, maxx = 0, miny = 0, maxy = 0, advance_px = 0;
    if (!TTF_GetGlyphMetrics(context->font, codepoint,
                             &minx, &maxx, &miny, &maxy, &advance_px))
    {
        LOG_WARN(SDL_LOG_CATEGORY_APPLICATION,
                 "render_text: 无字形（U+%04X size %u）", codepoint, size);
        entry->used = 0;
        return NULL;
    }

    int glyph_width = maxx - minx;
    int glyph_height = maxy - miny;

    entry->bearing_x = (float)minx;
    entry->bearing_y = (float)maxy;   /* 位图顶边（同 FreeType bitmap_top） */
    entry->advance = (float)advance_px;

    if (text_is_space(codepoint))
    {
        entry->width = 0.0f;
        entry->height = 0.0f;
        return entry;
    }

    if (glyph_width <= 0 || glyph_height <= 0)
    {
        /* 空白字形（空格等）：只保留 advance */
        entry->width = 0.0f;
        entry->height = 0.0f;
        return entry;
    }

    /* 渲染字形：32-bit ARGB 面（alpha=覆盖率；TTF 自动经 fallback 渲染缺失字形） */
    SDL_Color white = { 255, 255, 255, 255 };
    SDL_Surface* surface = TTF_RenderGlyph_Blended(context->font, codepoint, white);
    if (surface == NULL)
    {
        LOG_WARN(SDL_LOG_CATEGORY_APPLICATION,
                 "render_text: 字形渲染失败（U+%04X size %u）", codepoint, size);
        entry->used = 0;
        return NULL;
    }

    if (surface->format != SDL_PIXELFORMAT_ARGB8888)
    {
        LOG_WARN(SDL_LOG_CATEGORY_APPLICATION,
                 "render_text: 字形面格式意外（U+%04X, format %s）", codepoint,
                 SDL_GetPixelFormatName(surface->format));
        SDL_DestroySurface(surface);
        entry->used = 0;
        return NULL;
    }

    /* RenderGlyph_Blended 返回完整行 cell（高 = ascent+|descent|），字形在其中
       按基线对齐：字形左上角在 surface 内 = (minx, ascent - maxy)。
       图集项取 bbox 尺寸（宽 maxx-minx，高 maxy-miny），从 surface 对应
       区域裁取（minx<0 的左伸部在 surface 外，图集项左侧留空补偿）。 */
    int ascent = TTF_GetFontAscent(context->font);
    int src_x = minx < 0 ? 0 : minx;
    int src_y = ascent - maxy;
    int copy_w = glyph_width - (src_x - minx);
    if (copy_w <= 0)
    {
        SDL_DestroySurface(surface);
        entry->width = 0.0f;
        entry->height = 0.0f;
        return entry;
    }

    entry->width = (float)glyph_width;
    entry->height = (float)glyph_height;

    int page = select_page(context, dynamic, glyph_height);
    if (!entry->used)
    {
        /* 选中页恰被淘汰时可能连带清掉本条目：重新插入后再打包 */
        entry = glyph_table_insert(context, codepoint, size);
        if (entry == NULL)
        {
            return NULL;
        }
    }
    int* page_x = &context->pack_x[page];
    int* page_y = &context->pack_y[page];
    int* page_row_h = &context->pack_row_height[page];

    /* 货架打包（每格含 PADDING 透明边） */
    int cell_w = glyph_width + YIA_ATLAS_PADDING * 2;
    int cell_h = glyph_height + YIA_ATLAS_PADDING * 2;
    if (*page_x + cell_w > YIA_ATLAS_SIZE)
    {
        *page_y += *page_row_h + YIA_ATLAS_PADDING;
        *page_x = 0;
        *page_row_h = 0;
    }
    if (*page_y + cell_h > YIA_ATLAS_SIZE)
    {
        /* 换行后仍放不下（select_page 后极少发生）：整页淘汰重建 */
        LOG_WARN(SDL_LOG_CATEGORY_APPLICATION,
                 "render_text: 页 %d 打包失败（U+%04X size %u），整页淘汰", page, codepoint, size);
        glyph_evict_page(context, page);
        entry->used = 0;
        entry = glyph_table_insert(context, codepoint, size);
        if (entry == NULL)
        {
            return NULL;
        }
        page = select_page(context, dynamic, glyph_height);
        page_x = &context->pack_x[page];
        page_y = &context->pack_y[page];
        page_row_h = &context->pack_row_height[page];
        if (*page_y + cell_h > YIA_ATLAS_SIZE)
        {
            entry->used = 0;
            return NULL;
        }
    }

    int atlas_x = *page_x;
    int atlas_y = *page_y;
    *page_x += cell_w + 1;
    if (cell_h > *page_row_h)
    {
        *page_row_h = cell_h;
    }
    entry->atlas_page = (Uint32)page;
    context->page_last_used[page] = ++context->page_tick;

    /* UV 落在内部字形像素中心，避免采样到格子边缘和透明 padding */
    entry->u0 = (float)(atlas_x + YIA_ATLAS_PADDING) / (float)YIA_ATLAS_SIZE + 0.5f / (float)YIA_ATLAS_SIZE;
    entry->v0 = (float)(atlas_y + YIA_ATLAS_PADDING) / (float)YIA_ATLAS_SIZE + 0.5f / (float)YIA_ATLAS_SIZE;
    entry->u1 = (float)(atlas_x + YIA_ATLAS_PADDING + glyph_width) / (float)YIA_ATLAS_SIZE - 0.5f / (float)YIA_ATLAS_SIZE;
    entry->v1 = (float)(atlas_y + YIA_ATLAS_PADDING + glyph_height) / (float)YIA_ATLAS_SIZE - 0.5f / (float)YIA_ATLAS_SIZE;

    /* 拷贝像素：整格先清零，再写字形；避免旧页/未初始化内存渗成污渍 */
    if (ensure_pending_space(context, cell_w * cell_h) != 0)
    {
        LOG_WARN(SDL_LOG_CATEGORY_APPLICATION,
                 "render_text: pending 空间不足（U+%04X size %u）", codepoint, size);
        entry->used = 0;
        return NULL;
    }

    struct pending_glyph* pending = &context->pending[context->pending_count++];
    pending->atlas_page = page;
    pending->atlas_x = atlas_x;
    pending->atlas_y = atlas_y;
    pending->width = cell_w;
    pending->height = cell_h;
    pending->data_offset = (Uint32)context->pending_pixels_used;

    Uint8* cell = context->pending_pixels + context->pending_pixels_used;
    memset(cell, 0, (size_t)cell_w * (size_t)cell_h);
    for (int row = 0; row < glyph_height; row++)
    {
        const Uint8* src = (const Uint8*)surface->pixels
                           + (size_t)(src_y + row) * surface->pitch
                           + (size_t)src_x * 4;
        Uint8* dst = cell + (size_t)(row + YIA_ATLAS_PADDING) * cell_w
                     + YIA_ATLAS_PADDING + (size_t)(src_x - minx);
        for (int col = 0; col < copy_w; col++)
        {
            dst[col] = src[col * 4 + 3];   /* ARGB8888 内存序 [B,G,R,A]：alpha 在第 4 字节 */
        }
    }
    context->pending_pixels_used += cell_w * cell_h;
    SDL_DestroySurface(surface);

    return entry;
}

static struct glyph_entry* glyph_lookup(struct text_context* context, Uint32 codepoint,
                                         Uint32 size, int dynamic)
{
    struct glyph_entry* entry = glyph_table_find(context, codepoint, size);
    if (entry != NULL)
    {
        context->page_last_used[entry->atlas_page] = ++context->page_tick;
        return entry;
    }
    return rasterize_glyph(context, codepoint, size, dynamic);
}

/* ---------- 公共接口 ---------- */

struct text_context* render_text_create(SDL_GPUDevice* device, const char* font_path)
{
    struct text_context* context = (struct text_context*)yia_calloc(1, sizeof(struct text_context));
    if (context == NULL)
    {
        return NULL;
    }
    context->device = device;

    if (!TTF_Init())
    {
        LOG_ERROR("render_text: SDL3_ttf 初始化失败: %s", SDL_GetError());

        yia_free(context);
        return NULL;
    }

    int loaded = -1;
    if (font_path != NULL && font_path[0] != '\0')
    {
        loaded = load_font_ttf(font_path, &context->font, &context->font_data);
        if (loaded != 0)
        {
            LOG_ERROR("render_text: 无法加载字体 %s，尝试回退字体", font_path);

        }
    }
    if (loaded != 0)
    {
        for (int i = 0; i < (int)(sizeof(fallback_fonts) / sizeof(fallback_fonts[0])); i++)
        {
            if (load_font_ttf(fallback_fonts[i], &context->font, &context->font_data) == 0)
            {
                loaded = 0;
                break;
            }
        }
    }
    if (loaded != 0)
    {
        LOG_ERROR("render_text: 所有字体加载失败");

        render_text_destroy(context);
        return NULL;
    }

    /* 字形级回退：加载全部可用回退字体并注册到主字体（TTF 自动按序使用） */
    for (int i = 0; i < (int)(sizeof(fallback_fonts) / sizeof(fallback_fonts[0])); i++)
    {
        TTF_Font* fallback = NULL;
        Uint8* data = NULL;
        if (load_font_ttf(fallback_fonts[i], &fallback, &data) != 0)
        {
            continue;
        }
        if (context->fallback_count < YIA_MAX_FALLBACK_FONTS &&
            TTF_AddFallbackFont(context->font, fallback))
        {
            context->fallback_fonts[context->fallback_count] = fallback;
            context->fallback_data[context->fallback_count] = data;
            context->fallback_count++;
        }
        else
        {
            TTF_CloseFont(fallback);
            SDL_free(data);
        }
    }

    LOG_INFO("render_text: 使用字体（SDL3_ttf，字形级回退 %d 个）", context->fallback_count);


    if (create_atlas(context) != 0)
    {
        render_text_destroy(context);
        return NULL;
    }
    return context;
}

void render_text_destroy(struct text_context* context)
{
    if (context == NULL)
    {
        return;
    }
    if (context->atlas != NULL && context->device != NULL)
    {
        SDL_ReleaseGPUTexture(context->device, context->atlas);
    }
    if (context->font != NULL)
    {
        TTF_CloseFont(context->font);   /* closeio=true：内部 io 一并关闭 */
    }
    for (int i = 0; i < context->fallback_count; i++)
    {
        TTF_CloseFont(context->fallback_fonts[i]);
        SDL_free(context->fallback_data[i]);
    }
    TTF_Quit();
    SDL_free(context->font_data);
    yia_free(context->pending);
    yia_free(context->pending_pixels);
    yia_free(context);
}

SDL_GPUTexture* render_text_get_atlas(struct text_context* context)
{
    return context != NULL ? context->atlas : NULL;
}

static float measure_internal(struct text_context* context, const char* text,
                              float size_px, int dynamic)
{
    if (context == NULL || text == NULL)
    {
        return 0.0f;
    }

    Uint32 size = quantize_glyph_size(size_px);   /* 与绘制同档，保证测量/渲染一致 */
    if (set_face_size(context, size) != 0)
    {
        return 0.0f;
    }

    float scale = size_px / (float)size;
    float width = 0.0f;
    const char* cursor = text;
    while (*cursor != '\0')
    {
        Uint32 codepoint = utils_utf8_next(&cursor);   /* 见下方说明 */
        struct glyph_entry* entry = glyph_lookup(context, codepoint, size, dynamic);
        if (entry != NULL)
        {
            width += entry->advance * scale;
        }
        else
        {
            width += size_px * 0.5f;
        }
    }
    return width;
}

float render_text_measure(struct text_context* context, const char* text, float size_px)
{
    return measure_internal(context, text, size_px, 0);
}

/* 动态变体：字形进可淘汰图集页（滚动歌词等长变文字用） */
float render_text_measure_dynamic(struct text_context* context, const char* text, float size_px)
{
    return measure_internal(context, text, size_px, 1);
}

static float draw_internal(struct text_context* context, struct render_context* gpu,
                           float x, float y, const char* text, float size_px,
                           SDL_FColor color, int dynamic)
{
    if (context == NULL || gpu == NULL || text == NULL)
    {
        return 0.0f;
    }

    float target_size = size_px;
    Uint32 size = quantize_glyph_size(size_px);   /* 基档：同一档位共享字形位图 */
    if (set_face_size(context, size) != 0)
    {
        return 0.0f;
    }

    /* GPU 缩放补偿：顶点尺寸/步进按目标字号缩放，UV 复用基档位图（双线性采样） */
    float scale = target_size / (float)size;
    float baseline = y + context->current_ascender * scale;
    float pen_x = x;
    const char* cursor = text;

    while (*cursor != '\0')
    {
        Uint32 codepoint = utils_utf8_next(&cursor);
        if (text_is_invisible(codepoint) || codepoint == '\n' || codepoint == '\r')
        {
            continue;
        }

        struct glyph_entry* entry = glyph_lookup(context, codepoint, size, dynamic);
        if (entry == NULL)
        {
            pen_x += size_px * 0.5f;
            continue;
        }

        if (entry->width > 0.0f && entry->height > 0.0f)
        {
            float qx = pen_x + entry->bearing_x * scale;
            float qy = baseline - entry->bearing_y * scale;
            float qw = entry->width * scale;
            float qh = entry->height * scale;
            if (fabsf(scale - 1.0f) < 0.02f)
            {
                /* 1x 文本对齐整像素，避免双线性采样发虚/边缘脏点 */
                qx = roundf(qx);
                qy = roundf(qy);
                qw = roundf(qw);
                qh = roundf(qh);
            }
            render_gpu_push_text_quad(gpu, qx, qy, qw, qh,
                                      entry->u0, entry->v0, entry->u1, entry->v1,
                                      color, (float)entry->atlas_page);
        }
        pen_x += entry->advance * scale;
    }

    return pen_x - x;
}

float render_text_draw(struct text_context* context, struct render_context* gpu,
                       float x, float y, const char* text, float size_px, SDL_FColor color)
{
    return draw_internal(context, gpu, x, y, text, size_px, color, 0);
}

/* 动态变体：字形进可淘汰图集页（滚动歌词等长变文字用） */
float render_text_draw_dynamic(struct text_context* context, struct render_context* gpu,
                               float x, float y, const char* text, float size_px,
                               SDL_FColor color)
{
    return draw_internal(context, gpu, x, y, text, size_px, color, 1);
}

static float draw_ellipsized_internal(struct text_context* context, struct render_context* gpu,
                                       float x, float y, const char* text, float size_px,
                                       SDL_FColor color, float max_width, int dynamic)
{
    if (context == NULL || gpu == NULL || text == NULL)
    {
        return 0.0f;
    }
    if (max_width <= 0.0f || measure_internal(context, text, size_px, dynamic) <= max_width)
    {
        return draw_internal(context, gpu, x, y, text, size_px, color, dynamic);
    }

    /* 二分收缩前缀直到放得下 "..."：宽度随前缀长度单调，O(log n) 次测量
       （原线性收缩 O(n) 次全量测量，列表 50 行/帧时每帧近 8 万次字形查表） */
    char buffer[512];
    int total_chars = utils_utf8_length(text);
    int keep = total_chars;
    const float dots_width = measure_internal(context, "...", size_px, dynamic);

    int lo = 0;
    int hi = total_chars;
    while (lo < hi)
    {
        int mid = (lo + hi + 1) / 2;
        utils_utf8_prefix(text, mid, buffer, (int)sizeof(buffer));
        if (measure_internal(context, buffer, size_px, dynamic) + dots_width <= max_width)
        {
            lo = mid;
        }
        else
        {
            hi = mid - 1;
        }
    }
    keep = lo;

    utils_utf8_prefix(text, keep, buffer, (int)sizeof(buffer));
    float width = draw_internal(context, gpu, x, y, buffer, size_px, color, dynamic);
    width += draw_internal(context, gpu, x + width, y, "...", size_px, color, dynamic);
    return width;
}

float render_text_draw_ellipsized(struct text_context* context, struct render_context* gpu,
                                  float x, float y, const char* text, float size_px,
                                  SDL_FColor color, float max_width)
{
    return draw_ellipsized_internal(context, gpu, x, y, text, size_px, color, max_width, 0);
}

/* 动态变体：字形进可淘汰图集页（滚动歌词等长变文字用） */
float render_text_draw_ellipsized_dynamic(struct text_context* context, struct render_context* gpu,
                                          float x, float y, const char* text, float size_px,
                                          SDL_FColor color, float max_width)
{
    return draw_ellipsized_internal(context, gpu, x, y, text, size_px, color, max_width, 1);
}

void render_text_flush_pending(struct text_context* context)
{
    if (context == NULL || context->pending_count == 0 || context->pending_pixels_used == 0)
    {
        return;
    }

    SDL_GPUTransferBufferCreateInfo transfer_info;
    SDL_zero(transfer_info);
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = (Uint32)context->pending_pixels_used;

    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(context->device, &transfer_info);
    if (transfer == NULL)
    {
        context->pending_count = 0;
        context->pending_pixels_used = 0;
        return;
    }

    Uint8* mapped = (Uint8*)SDL_MapGPUTransferBuffer(context->device, transfer, false);
    SDL_memcpy(mapped, context->pending_pixels, (size_t)context->pending_pixels_used);
    SDL_UnmapGPUTransferBuffer(context->device, transfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(context->device);
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);

    for (int i = 0; i < context->pending_count; i++)
    {
        const struct pending_glyph* pending = &context->pending[i];

        SDL_GPUTextureTransferInfo source;
        SDL_zero(source);
        source.transfer_buffer = transfer;
        source.offset = pending->data_offset;
        source.pixels_per_row = (Uint32)pending->width;
        source.rows_per_layer = (Uint32)pending->height;

        SDL_GPUTextureRegion destination;
        SDL_zero(destination);
        destination.texture = context->atlas;
        destination.layer = (Uint32)pending->atlas_page;   /* 2D 数组：layer 才是层索引 */
        destination.x = (Uint32)pending->atlas_x;
        destination.y = (Uint32)pending->atlas_y;
        destination.w = (Uint32)pending->width;
        destination.h = (Uint32)pending->height;
        destination.d = 1;

        SDL_UploadToGPUTexture(copy_pass, &source, &destination, false);
    }

    SDL_EndGPUCopyPass(copy_pass);
    /* 同一图形队列按提交顺序执行：上传命令缓冲先提交，本帧渲染后提交，无需等待。
       若在此处 WaitForGPUIdle，每个新字形都会卡住整帧（文字动画掉帧的根源） */
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(context->device, transfer);

    context->pending_count = 0;
    context->pending_pixels_used = 0;
}

/* ---------- 行布局缓存：布局一次，动画仅 scale 变换，零重排 ---------- */

struct line_layout_quad
{
    float x, y, w, h;
    float u0, v0, u1, v1;
    float page;
};

struct text_line_layout
{
    struct line_layout_quad* quads;
    int count;
    int capacity;
    float width;
};

/* 布局核心：量化基档 + 记录顶点（坐标相对 0,0 原点），之后不再触碰 TTF */
static struct text_line_layout* line_layout_build(struct text_context* context,
                                                 struct render_context* gpu,
                                                 const char* text, float size_px, int dynamic)
{
    if (context == NULL || gpu == NULL || text == NULL)
    {
        return NULL;
    }

    float target_size = size_px;
    Uint32 size = quantize_glyph_size(size_px);   /* 与逐字形绘制同档，位图全复用 */
    if (set_face_size(context, size) != 0)
    {
        return NULL;
    }
    float scale = target_size / (float)size;

    struct text_line_layout* layout = (struct text_line_layout*)yia_calloc(1, sizeof(struct text_line_layout));
    if (layout == NULL)
    {
        return NULL;
    }
    layout->capacity = 32;
    layout->quads = (struct line_layout_quad*)yia_malloc(
        (size_t)layout->capacity * sizeof(struct line_layout_quad));
    if (layout->quads == NULL)
    {
        yia_free(layout);
        return NULL;
    }

    float baseline = context->current_ascender * scale;
    float pen_x = 0.0f;
    const char* cursor = text;
    while (*cursor != '\0')
    {
        Uint32 codepoint = utils_utf8_next(&cursor);
        if (text_is_invisible(codepoint) || codepoint == '\n' || codepoint == '\r')
        {
            continue;
        }

        struct glyph_entry* entry = glyph_lookup(context, codepoint, size, dynamic);
        if (entry == NULL)
        {
            pen_x += size_px * 0.5f;
            continue;
        }

        if (entry->width > 0.0f && entry->height > 0.0f)
        {
            if (layout->count >= layout->capacity)
            {
                int new_capacity = layout->capacity * 2;
                struct line_layout_quad* grown = (struct line_layout_quad*)yia_realloc(
                    layout->quads, (size_t)new_capacity * sizeof(struct line_layout_quad));
                if (grown == NULL)
                {
                    break;
                }
                layout->quads = grown;
                layout->capacity = new_capacity;
            }
            struct line_layout_quad* q = &layout->quads[layout->count++];
            q->x = pen_x + entry->bearing_x * scale;
            q->y = baseline - entry->bearing_y * scale;
            q->w = entry->width * scale;
            q->h = entry->height * scale;
            q->u0 = entry->u0;
            q->v0 = entry->v0;
            q->u1 = entry->u1;
            q->v1 = entry->v1;
            q->page = (float)entry->atlas_page;
            if (fabsf(scale - 1.0f) < 0.02f)
            {
                q->x = roundf(q->x);
                q->y = roundf(q->y);
                q->w = roundf(q->w);
                q->h = roundf(q->h);
            }
        }
        pen_x += entry->advance * scale;
    }
    layout->width = pen_x;
    return layout;
}

struct text_line_layout* render_text_line_layout_create(struct text_context* context,
                                                       struct render_context* gpu,
                                                       const char* text, float size_px, int dynamic)
{
    return line_layout_build(context, gpu, text, size_px, dynamic);
}

struct text_line_layout* render_text_line_layout_create_ellipsized(struct text_context* context,
                                                                  struct render_context* gpu,
                                                                  const char* text, float size_px,
                                                                  int dynamic, float max_width)
{
    if (context == NULL || gpu == NULL || text == NULL || max_width <= 0.0f)
    {
        return line_layout_build(context, gpu, text, size_px, dynamic);
    }
    if (measure_internal(context, text, size_px, dynamic) <= max_width)
    {
        return line_layout_build(context, gpu, text, size_px, dynamic);
    }

    /* 二分截断 + "..."（布局时一次，动画期间零测量） */
    char buffer[512];
    int total_chars = utils_utf8_length(text);
    float dots_width = measure_internal(context, "...", size_px, dynamic);
    int lo = 0;
    int hi = total_chars;
    while (lo < hi)
    {
        int mid = (lo + hi + 1) / 2;
        utils_utf8_prefix(text, mid, buffer, (int)sizeof(buffer));
        if (measure_internal(context, buffer, size_px, dynamic) + dots_width <= max_width)
        {
            lo = mid;
        }
        else
        {
            hi = mid - 1;
        }
    }
    utils_utf8_prefix(text, lo, buffer, (int)sizeof(buffer));
    size_t blen = SDL_strlen(buffer);
    if (blen + 3 < sizeof(buffer))
    {
        SDL_strlcat(buffer, "...", (size_t)sizeof(buffer));
    }
    return line_layout_build(context, gpu, buffer, size_px, dynamic);
}

void render_text_line_layout_destroy(struct text_line_layout* layout)
{
    if (layout == NULL)
    {
        return;
    }
    yia_free(layout->quads);
    yia_free(layout);
}

float render_text_line_layout_width(const struct text_line_layout* layout)
{
    return layout != NULL ? layout->width : 0.0f;
}

void render_text_line_layout_draw(struct render_context* gpu, const struct text_line_layout* layout,
                                  float x, float y, float scale, SDL_FColor color)
{
    if (gpu == NULL || layout == NULL)
    {
        return;
    }
    for (int i = 0; i < layout->count; i++)
    {
        const struct line_layout_quad* q = &layout->quads[i];
        render_gpu_push_text_quad(gpu,
                                  x + q->x * scale, y + q->y * scale,
                                  q->w * scale, q->h * scale,
                                  q->u0, q->v0, q->u1, q->v1, color, q->page);
    }
}
