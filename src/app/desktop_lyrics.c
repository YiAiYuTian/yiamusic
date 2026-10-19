#include "app/desktop_lyrics.h"
#include "app/app.h"
#include "app/theme.h"
#include "audio/lyrics.h"
#include "utils/logger.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <math.h>

/* Windows 分层窗口 */
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#define DL_WINDOW_W 660
#define DL_WINDOW_H 150
#define DL_BG_ALPHA 140
#define DL_FONT_SIZE 30.0f
#define DL_PREV_SIZE 22.0f

struct desktop_lyrics_s
{
    HWND hwnd;
    HDC dib_dc;
    HBITMAP dib_bitmap;
    void* dib_bits;
    TTF_Font* font;
    char font_path[512];
    int window_w;
    int window_h;
    int pos_x;
    int pos_y;
    int visible;
    float font_size;                /* 当前行字号（20..48） */
    float opacity;                  /* 背景不透明度 0.2..1.0 */
    SDL_Color cur_color;            /* 当前行颜色（跟随主题 TEXT） */
    SDL_Color prev_color;           /* 上一行颜色（跟随主题 DIM） */
    SDL_Color bg_color;             /* 背景色（跟随主题 SCRIM，浅色主题为浅底） */
    int rendered_line;              /* 已渲染歌词行索引（-1 = 无） */
    char rendered_current[512];     /* 已渲染文本（文本变化也触发重绘） */
    char rendered_prev[512];
    Uint64 last_tick;               /* 250ms 节流 */
};

/* ---------- 窗口类（进程级注册一次） ---------- */
static const char* DL_CLASS_NAME = "YiaDesktopLyricsWnd";

static int register_window_class(void)
{
    static int registered = 0;
    if (registered)
    {
        return 1;
    }
    WNDCLASSA wc;
    SDL_zero(wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = DL_CLASS_NAME;
    if (RegisterClassA(&wc) == 0)
    {
        return 0;
    }
    registered = 1;
    return 1;
}

/* ---------- 分层窗口更新（DIB 32bpp premultiplied alpha） ---------- */
static int update_layered(struct desktop_lyrics_s* dl, SDL_Surface* surface)
{
    if (dl == NULL || surface == NULL)
    {
        return -1;
    }
    /* 确保 DIB 尺寸匹配窗口 */
    if (dl->dib_bitmap == NULL)
    {
        BITMAPINFO bmi;
        SDL_zero(bmi);
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = dl->window_w;
        bmi.bmiHeader.biHeight = -dl->window_h;   /* 自顶向下 */
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        dl->dib_dc = CreateCompatibleDC(NULL);
        if (dl->dib_dc == NULL)
        {
            return -1;
        }
        dl->dib_bitmap = CreateDIBSection(dl->dib_dc, &bmi, DIB_RGB_COLORS,
                                          &dl->dib_bits, NULL, 0);
        if (dl->dib_bitmap == NULL)
        {
            DeleteDC(dl->dib_dc);
            dl->dib_dc = NULL;
            return -1;
        }
        SelectObject(dl->dib_dc, dl->dib_bitmap);
    }

    /* 把 SDL surface（RGBA）复制到 DIB 并 premultiply alpha */
    if (surface->w != dl->window_w || surface->h != dl->window_h)
    {
        return -1;
    }
    unsigned char* src = (unsigned char*)surface->pixels;
    unsigned char* dst = (unsigned char*)dl->dib_bits;
    for (int y = 0; y < dl->window_h; y++)
    {
        for (int x = 0; x < dl->window_w; x++)
        {
            size_t si = (size_t)(y * surface->pitch) + (size_t)x * 4;
            size_t di = (size_t)(y * dl->window_w + x) * 4;
            unsigned char a = src[si + 3];
            dst[di + 0] = (unsigned char)((unsigned int)src[si + 0] * a / 255);
            dst[di + 1] = (unsigned char)((unsigned int)src[si + 1] * a / 255);
            dst[di + 2] = (unsigned char)((unsigned int)src[si + 2] * a / 255);
            dst[di + 3] = a;
        }
    }

    POINT pt_dst;
    pt_dst.x = dl->pos_x;
    pt_dst.y = dl->pos_y;
    SIZE size;
    size.cx = dl->window_w;
    size.cy = dl->window_h;
    POINT pt_src;
    pt_src.x = 0;
    pt_src.y = 0;
    BLENDFUNCTION blend;
    SDL_zero(blend);
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(dl->hwnd, NULL, &pt_dst, &size, dl->dib_dc, &pt_src, 0, &blend, ULW_ALPHA);
    return 0;
}

/* ---------- 合成一帧（黑底 alpha + 上一行灰 + 当前行白） ---------- */
static SDL_Surface* compose_frame(struct desktop_lyrics_s* dl,
                                  const char* prev_text, const char* current_text)
{
    SDL_Surface* canvas = SDL_CreateSurface(dl->window_w, dl->window_h, SDL_PIXELFORMAT_RGBA32);
    if (canvas == NULL)
    {
        return NULL;
    }
    /* 背景：主题衬底色 + 可调不透明度（浅色主题为浅底，避免深字压黑底） */
    SDL_FillSurfaceRect(canvas, NULL,
                        SDL_MapSurfaceRGBA(canvas, dl->bg_color.r, dl->bg_color.g,
                                           dl->bg_color.b,
                                           (Uint8)(dl->opacity * 255.0f)));

    SDL_Color prev_color = dl->prev_color;
    SDL_Color cur_color = dl->cur_color;

    if (prev_text != NULL && prev_text[0] != '\0')
    {
        TTF_SetFontSize(dl->font, dl->font_size * 0.73f);
        SDL_Surface* line = TTF_RenderText_Blended(dl->font, prev_text, SDL_strlen(prev_text), prev_color);
        if (line != NULL)
        {
            SDL_Rect dst;
            dst.x = (dl->window_w - line->w) / 2;
            dst.y = 14;
            dst.w = line->w;
            dst.h = line->h;
            SDL_BlitSurface(line, NULL, canvas, &dst);
            SDL_DestroySurface(line);
        }
    }
    if (current_text != NULL && current_text[0] != '\0')
    {
        TTF_SetFontSize(dl->font, dl->font_size);
        SDL_Surface* line = TTF_RenderText_Blended(dl->font, current_text, SDL_strlen(current_text), cur_color);
        if (line != NULL)
        {
            SDL_Rect dst;
            dst.x = (dl->window_w - line->w) / 2;
            dst.y = dl->window_h - line->h - 12;
            dst.w = line->w;
            dst.h = line->h;
            SDL_BlitSurface(line, NULL, canvas, &dst);
            SDL_DestroySurface(line);
        }
    }
    return canvas;
}

struct desktop_lyrics_s* desktop_lyrics_create(const char* font_path)
{
    if (!register_window_class())
    {
        LOG_ERROR("desktop_lyrics: 窗口类注册失败");
        return NULL;
    }

    struct desktop_lyrics_s* dl = (struct desktop_lyrics_s*)SDL_calloc(1, sizeof(struct desktop_lyrics_s));
    if (dl == NULL)
    {
        return NULL;
    }
    dl->window_w = DL_WINDOW_W;
    dl->window_h = DL_WINDOW_H;
    dl->font_size = DL_FONT_SIZE;
    dl->opacity = (float)DL_BG_ALPHA / 255.0f;
    dl->cur_color = (SDL_Color){ 250, 250, 250, 255 };
    dl->prev_color = (SDL_Color){ 176, 176, 176, 255 };
    dl->bg_color = (SDL_Color){ 0, 0, 0, 255 };
    dl->rendered_line = -1;
    dl->last_tick = 0;

    if (font_path != NULL)
    {
        SDL_strlcpy(dl->font_path, font_path, sizeof(dl->font_path));
    }

    dl->hwnd = CreateWindowExA(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                               DL_CLASS_NAME, "yiamusic desktop lyrics", 0,
                               -32000, -32000, dl->window_w, dl->window_h,
                               NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (dl->hwnd == NULL)
    {
        SDL_free(dl);
        return NULL;
    }

    /* 字体 */
    if (dl->font_path[0] != '\0')
    {
        SDL_IOStream* io = SDL_IOFromFile(dl->font_path, "rb");
        if (io != NULL)
        {
            dl->font = TTF_OpenFontIO(io, true, DL_FONT_SIZE);
        }
    }
    if (dl->font == NULL)
    {
        dl->font = TTF_OpenFontIO(SDL_IOFromFile("C:\\Windows\\Fonts\\msyh.ttc", "rb"),
                                  true, DL_FONT_SIZE);
    }
    if (dl->font == NULL)
    {
        LOG_ERROR("desktop_lyrics: 无法加载字体");
        DestroyWindow(dl->hwnd);
        SDL_free(dl);
        return NULL;
    }

    /* 默认位置：屏幕右下角 */
    dl->pos_x = GetSystemMetrics(SM_CXSCREEN) - dl->window_w - 40;
    dl->pos_y = GetSystemMetrics(SM_CYSCREEN) - dl->window_h - 80;
    if (dl->pos_x < 0) dl->pos_x = 0;
    if (dl->pos_y < 0) dl->pos_y = 0;

    return dl;
}

void desktop_lyrics_destroy(struct desktop_lyrics_s* dl)
{
    if (dl == NULL)
    {
        return;
    }
    if (dl->dib_dc != NULL)
    {
        DeleteDC(dl->dib_dc);
        dl->dib_dc = NULL;
    }
    if (dl->dib_bitmap != NULL)
    {
        DeleteObject(dl->dib_bitmap);
        dl->dib_bitmap = NULL;
    }
    if (dl->font != NULL)
    {
        TTF_CloseFont(dl->font);
    }
    if (dl->hwnd != NULL)
    {
        DestroyWindow(dl->hwnd);
    }
    SDL_free(dl);
}

void desktop_lyrics_set_visible(struct desktop_lyrics_s* dl, int visible)
{
    if (dl == NULL)
    {
        return;
    }
    dl->visible = visible;
    ShowWindow(dl->hwnd, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
}

int desktop_lyrics_visible(const struct desktop_lyrics_s* dl)
{
    return dl != NULL && dl->visible;
}

void desktop_lyrics_set_style(struct desktop_lyrics_s* dl, float font_size, float opacity)
{
    if (dl == NULL)
    {
        return;
    }
    float size = SDL_clamp(font_size, 20.0f, 48.0f);
    float alpha = SDL_clamp(opacity, 0.2f, 1.0f);
    if (fabsf(dl->font_size - size) > 0.01f || fabsf(dl->opacity - alpha) > 0.005f)
    {
        dl->font_size = size;
        dl->opacity = alpha;
        dl->rendered_line = -1;   /* 强制下一帧重绘 */
    }
}

void desktop_lyrics_tick(struct desktop_lyrics_s* dl, struct app_context_s* app)
{
    if (dl == NULL || app == NULL || !dl->visible)
    {
        return;
    }
    if (app->player == NULL || app->lyrics == NULL)
    {
        /* 无播放或无歌词：不重绘（保持上一帧） */
        return;
    }

    /* 样式与主题颜色同步（字号/透明度/主题变化时强制重绘） */
    desktop_lyrics_set_style(dl, app->config.desktop_lyrics_size,
                             app->config.desktop_lyrics_opacity);
    {
        const float* text = theme_get_color(YIA_COLOR_TEXT);
        const float* dim = theme_get_color(YIA_COLOR_DIM);
        const float* scrim = theme_get_color(YIA_COLOR_SCRIM);
        SDL_Color cur = { (Uint8)(text[0] * 255.0f), (Uint8)(text[1] * 255.0f),
                          (Uint8)(text[2] * 255.0f), 255 };
        SDL_Color prev = { (Uint8)(dim[0] * 255.0f), (Uint8)(dim[1] * 255.0f),
                           (Uint8)(dim[2] * 255.0f), 255 };
        SDL_Color bg = { (Uint8)(scrim[0] * 255.0f), (Uint8)(scrim[1] * 255.0f),
                         (Uint8)(scrim[2] * 255.0f), 255 };
        if (cur.r != dl->cur_color.r || cur.g != dl->cur_color.g ||
            cur.b != dl->cur_color.b || prev.r != dl->prev_color.r ||
            prev.g != dl->prev_color.g || prev.b != dl->prev_color.b ||
            bg.r != dl->bg_color.r || bg.g != dl->bg_color.g || bg.b != dl->bg_color.b)
        {
            dl->cur_color = cur;
            dl->prev_color = prev;
            dl->bg_color = bg;
            dl->rendered_line = -1;
        }
    }

    Uint64 now = SDL_GetTicks();
    if (now - dl->last_tick < 250)
    {
        return;
    }
    dl->last_tick = now;

    double position = audio_player_get_position(app->player);
    int line = lyrics_find_line(app->lyrics, position);
    if (line < 0)
    {
        return;
    }

    const char* current = lyrics_line_text(app->lyrics, line);
    const char* prev = (line > 0) ? lyrics_line_text(app->lyrics, line - 1) : NULL;

    if (line == dl->rendered_line &&
        SDL_strcmp(current, dl->rendered_current) == 0)
    {
        return;   /* 行与文本都没变：无需重绘 */
    }

    SDL_Surface* frame = compose_frame(dl, prev, current);
    if (frame != NULL)
    {
        update_layered(dl, frame);
        SDL_DestroySurface(frame);
        dl->rendered_line = line;
        SDL_strlcpy(dl->rendered_current, current, sizeof(dl->rendered_current));
        SDL_strlcpy(dl->rendered_prev, prev != NULL ? prev : "", sizeof(dl->rendered_prev));
    }
}

#else /* !_WIN32 —— Linux：SDL 透明置顶窗口 + SDL_Renderer 绘制 */

#define DL_WINDOW_W 660
#define DL_WINDOW_H 150
#define DL_FONT_SIZE 30.0f

struct desktop_lyrics_s
{
    SDL_Window* window;
    SDL_Renderer* renderer;
    TTF_Font* font;
    char font_path[512];
    int visible;
    float font_size;
    float opacity;
    SDL_Color cur_color;
    SDL_Color prev_color;
    SDL_Color bg_color;
    int rendered_line;
    char rendered_current[512];
    char rendered_prev[512];
    Uint64 last_tick;
};

static const char* const k_font_fallbacks[] = {
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
};

static TTF_Font* dl_open_font(const char* path, float size)
{
    if (path != NULL && path[0] != '\0')
    {
        TTF_Font* font = TTF_OpenFont(path, size);
        if (font != NULL)
        {
            return font;
        }
    }
    for (size_t i = 0; i < sizeof(k_font_fallbacks) / sizeof(k_font_fallbacks[0]); i++)
    {
        TTF_Font* font = TTF_OpenFont(k_font_fallbacks[i], size);
        if (font != NULL)
        {
            return font;
        }
    }
    return NULL;
}

static void dl_update_position(struct desktop_lyrics_s* dl)
{
    SDL_Rect bounds;
    if (!SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &bounds))
    {
        return;
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(dl->window, &w, &h);
    SDL_SetWindowPosition(dl->window, bounds.x + bounds.w - w - 40,
                          bounds.y + bounds.h - h - 80);
}

struct desktop_lyrics_s* desktop_lyrics_create(const char* font_path)
{
    struct desktop_lyrics_s* dl = (struct desktop_lyrics_s*)SDL_calloc(1, sizeof(*dl));
    if (dl == NULL)
    {
        return NULL;
    }
    dl->font_size = DL_FONT_SIZE;
    dl->opacity = 140.0f / 255.0f;
    dl->cur_color = (SDL_Color){ 250, 250, 250, 255 };
    dl->prev_color = (SDL_Color){ 176, 176, 176, 255 };
    dl->bg_color = (SDL_Color){ 0, 0, 0, 255 };
    dl->rendered_line = -1;
    if (font_path != NULL)
    {
        SDL_strlcpy(dl->font_path, font_path, sizeof(dl->font_path));
    }

    dl->window = SDL_CreateWindow("yiamusic desktop lyrics", DL_WINDOW_W, DL_WINDOW_H,
                                  SDL_WINDOW_TRANSPARENT | SDL_WINDOW_BORDERLESS |
                                  SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_UTILITY |
                                  SDL_WINDOW_HIDDEN);
    if (dl->window == NULL)
    {
        LOG_ERROR("desktop_lyrics: 创建窗口失败: %s", SDL_GetError());
        SDL_free(dl);
        return NULL;
    }
    dl->renderer = SDL_CreateRenderer(dl->window, NULL);
    if (dl->renderer == NULL)
    {
        LOG_ERROR("desktop_lyrics: 创建渲染器失败: %s", SDL_GetError());
        SDL_DestroyWindow(dl->window);
        SDL_free(dl);
        return NULL;
    }
    SDL_SetRenderDrawBlendMode(dl->renderer, SDL_BLENDMODE_BLEND);

    dl->font = dl_open_font(dl->font_path, DL_FONT_SIZE);
    if (dl->font == NULL)
    {
        LOG_WARN("desktop_lyrics: 未找到可用字体（可安装 fonts-noto-cjk）");
    }
    dl_update_position(dl);
    return dl;
}

void desktop_lyrics_destroy(struct desktop_lyrics_s* dl)
{
    if (dl == NULL)
    {
        return;
    }
    if (dl->font != NULL)
    {
        TTF_CloseFont(dl->font);
    }
    if (dl->renderer != NULL)
    {
        SDL_DestroyRenderer(dl->renderer);
    }
    if (dl->window != NULL)
    {
        SDL_DestroyWindow(dl->window);
    }
    SDL_free(dl);
}

void desktop_lyrics_set_visible(struct desktop_lyrics_s* dl, int visible)
{
    if (dl == NULL)
    {
        return;
    }
    dl->visible = visible;
    if (visible)
    {
        SDL_ShowWindow(dl->window);
        dl->rendered_line = -1;
    }
    else
    {
        SDL_HideWindow(dl->window);
    }
}

int desktop_lyrics_visible(const struct desktop_lyrics_s* dl)
{
    return dl != NULL && dl->visible;
}

void desktop_lyrics_set_style(struct desktop_lyrics_s* dl, float font_size, float opacity)
{
    if (dl == NULL)
    {
        return;
    }
    float size = SDL_clamp(font_size, 20.0f, 48.0f);
    float alpha = SDL_clamp(opacity, 0.2f, 1.0f);
    if (fabsf(dl->font_size - size) > 0.01f || fabsf(dl->opacity - alpha) > 0.005f)
    {
        dl->font_size = size;
        dl->opacity = alpha;
        dl->rendered_line = -1;
    }
}

static void dl_draw_line(struct desktop_lyrics_s* dl, TTF_Font* font, float size,
                         const char* text, SDL_Color color, int y, int align_bottom)
{
    if (text == NULL || text[0] == '\0' || dl->font == NULL)
    {
        return;
    }
    TTF_SetFontSize(font, size);
    SDL_Surface* surf = TTF_RenderText_Blended(font, text, SDL_strlen(text), color);
    if (surf == NULL)
    {
        return;
    }
    SDL_Texture* tex = SDL_CreateTextureFromSurface(dl->renderer, surf);
    if (tex != NULL)
    {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        int win_w = 0;
        int win_h = 0;
        SDL_GetWindowSize(dl->window, &win_w, &win_h);
        SDL_FRect dst;
        dst.w = (float)surf->w;
        dst.h = (float)surf->h;
        dst.x = (win_w - dst.w) * 0.5f;
        dst.y = align_bottom ? (float)(win_h - surf->h - 12) : (float)y;
        SDL_RenderTexture(dl->renderer, tex, NULL, &dst);
        SDL_DestroyTexture(tex);
    }
    SDL_DestroySurface(surf);
}

static void dl_render(struct desktop_lyrics_s* dl, const char* prev, const char* current)
{
    if (dl->renderer == NULL)
    {
        return;
    }
    SDL_SetRenderDrawColor(dl->renderer, dl->bg_color.r, dl->bg_color.g, dl->bg_color.b,
                           (Uint8)(dl->opacity * 255.0f));
    SDL_RenderClear(dl->renderer);
    if (dl->font != NULL)
    {
        dl_draw_line(dl, dl->font, dl->font_size * 0.73f, prev, dl->prev_color, 14, 0);
        dl_draw_line(dl, dl->font, dl->font_size, current, dl->cur_color, 0, 1);
    }
    SDL_RenderPresent(dl->renderer);
}

void desktop_lyrics_tick(struct desktop_lyrics_s* dl, struct app_context_s* app)
{
    if (dl == NULL || app == NULL || !dl->visible)
    {
        return;
    }
    if (app->player == NULL || app->lyrics == NULL)
    {
        return;
    }

    desktop_lyrics_set_style(dl, app->config.desktop_lyrics_size,
                             app->config.desktop_lyrics_opacity);
    {
        const float* text = theme_get_color(YIA_COLOR_TEXT);
        const float* dim = theme_get_color(YIA_COLOR_DIM);
        const float* scrim = theme_get_color(YIA_COLOR_SCRIM);
        SDL_Color cur = { (Uint8)(text[0] * 255.0f), (Uint8)(text[1] * 255.0f),
                          (Uint8)(text[2] * 255.0f), 255 };
        SDL_Color prev = { (Uint8)(dim[0] * 255.0f), (Uint8)(dim[1] * 255.0f),
                           (Uint8)(dim[2] * 255.0f), 255 };
        SDL_Color bg = { (Uint8)(scrim[0] * 255.0f), (Uint8)(scrim[1] * 255.0f),
                         (Uint8)(scrim[2] * 255.0f), 255 };
        if (cur.r != dl->cur_color.r || cur.g != dl->cur_color.g ||
            cur.b != dl->cur_color.b || prev.r != dl->prev_color.r ||
            prev.g != dl->prev_color.g || prev.b != dl->prev_color.b ||
            bg.r != dl->bg_color.r || bg.g != dl->bg_color.g || bg.b != dl->bg_color.b)
        {
            dl->cur_color = cur;
            dl->prev_color = prev;
            dl->bg_color = bg;
            dl->rendered_line = -1;
        }
    }

    Uint64 now = SDL_GetTicks();
    if (now - dl->last_tick < 250)
    {
        return;
    }
    dl->last_tick = now;

    double position = audio_player_get_position(app->player);
    int line = lyrics_find_line(app->lyrics, position);
    if (line < 0)
    {
        return;
    }
    const char* current = lyrics_line_text(app->lyrics, line);
    const char* prev = (line > 0) ? lyrics_line_text(app->lyrics, line - 1) : NULL;
    if (line == dl->rendered_line && SDL_strcmp(current, dl->rendered_current) == 0)
    {
        return;
    }
    dl_render(dl, prev, current);
    dl->rendered_line = line;
    SDL_strlcpy(dl->rendered_current, current, sizeof(dl->rendered_current));
    SDL_strlcpy(dl->rendered_prev, prev != NULL ? prev : "", sizeof(dl->rendered_prev));
}

#endif /* _WIN32 */
