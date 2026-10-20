#include "app/window_frame.h"
#include "utils/std.h"
#include "utils/logger.h"
#include "utils/memory.h"
#include "app/app.h"
#include "render/render_gpu.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

/*
 * 实现说明：
 * 原生标题栏拖动会让 DefWindowProc 进入模态移动循环（SC_MOVE），
 * 应用主循环被阻塞、渲染停帧。这里全程不用模态循环：
 * 按下时记录起始窗口矩形与全局鼠标坐标，移动时用
 * SDL_SetWindowPosition / SDL_SetWindowSize 跟随，渲染循环每帧照常执行。
 */

#define YIA_RESIZE_BORDER 6.0f
#define YIA_MIN_WIDTH     760.0f
#define YIA_MIN_HEIGHT    480.0f

/* 边缘标志位 */
#define EDGE_L 1
#define EDGE_R 2
#define EDGE_T 4
#define EDGE_B 8

enum frame_drag_mode
{
    DRAG_NONE = 0,
    DRAG_MOVE = 1,
    DRAG_RESIZE = 2
};

struct frame_state_s
{
    int drag_mode;
    int resize_edges;

    int start_mouse_x;      /* 按下时的全局鼠标坐标 */
    int start_mouse_y;
    int start_win_x;        /* 按下时的窗口位置与尺寸 */
    int start_win_y;
    int start_win_w;
    int start_win_h;

    int fullscreen;         /* SDL 全屏状态 */
    int saved_x;            /* 全屏前的窗口矩形 */
    int saved_y;
    int saved_w;
    int saved_h;

    int hover_edges;        /* 当前光标下的边缘命中 */
    SDL_Cursor* cursor_default;
    SDL_Cursor* cursor_ew;
    SDL_Cursor* cursor_ns;
    SDL_Cursor* cursor_nwse;
    SDL_Cursor* cursor_nesw;
};

static struct frame_state_s frame_state;

/* ---------- 光标 ---------- */

static SDL_Cursor* load_system_cursor(SDL_SystemCursor id)
{
    SDL_Cursor* cursor = SDL_CreateSystemCursor(id);
    if (cursor == NULL)
    {
        LOG_DEBUG("window_frame: 创建系统光标失败: %s", SDL_GetError());

    }
    return cursor;
}

static void apply_cursor(int edges)
{
    if (edges == frame_state.hover_edges)
    {
        return;
    }
    frame_state.hover_edges = edges;

    SDL_Cursor* cursor = frame_state.cursor_default;
    if (edges == EDGE_L || edges == EDGE_R)
    {
        cursor = frame_state.cursor_ew;
    }
    else if (edges == EDGE_T || edges == EDGE_B)
    {
        cursor = frame_state.cursor_ns;
    }
    else if (edges == (EDGE_L | EDGE_T) || edges == (EDGE_R | EDGE_B))
    {
        cursor = frame_state.cursor_nwse;
    }
    else if (edges == (EDGE_R | EDGE_T) || edges == (EDGE_L | EDGE_B))
    {
        cursor = frame_state.cursor_nesw;
    }

    if (cursor != NULL)
    {
        SDL_SetCursor(cursor);
    }
}

/* ---------- 命中检测 ---------- */

static int window_is_fullscreen(void)
{
    return frame_state.fullscreen;
}

static int hit_test_edges(struct app_context_s* app, float x, float y)
{
    if (window_is_fullscreen())
    {
        return 0;
    }

    int window_width = render_gpu_get_width(app->renderer);
    int window_height = render_gpu_get_height(app->renderer);
    int edges = 0;

    if (x < YIA_RESIZE_BORDER)
    {
        edges |= EDGE_L;
    }
    else if (x >= (float)window_width - YIA_RESIZE_BORDER)
    {
        edges |= EDGE_R;
    }
    if (y < YIA_RESIZE_BORDER)
    {
        edges |= EDGE_T;
    }
    else if (y >= (float)window_height - YIA_RESIZE_BORDER)
    {
        edges |= EDGE_B;
    }
    return edges;
}

/* ---------- 生命周期 ---------- */

void window_frame_init(struct app_context_s* app)
{
    YIA_ZERO(frame_state);
    frame_state.drag_mode = DRAG_NONE;

    frame_state.cursor_default = load_system_cursor(SDL_SYSTEM_CURSOR_DEFAULT);
    frame_state.cursor_ew = load_system_cursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
    frame_state.cursor_ns = load_system_cursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
    frame_state.cursor_nwse = load_system_cursor(SDL_SYSTEM_CURSOR_NWSE_RESIZE);
    frame_state.cursor_nesw = load_system_cursor(SDL_SYSTEM_CURSOR_NESW_RESIZE);

#ifdef _WIN32
    /* DWM 圆角 + 投影：向客户区底部扩展 1px 逻辑边框，DWM 会按普通窗口绘制阴影 */
    HWND hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(app->window),
                                             SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (hwnd != NULL)
    {
        int preference = 2;   /* DWMWCP_ROUND */
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof(preference));

        MARGINS margins = { 0, 0, 0, 1 };
        DwmExtendFrameIntoClientArea(hwnd, &margins);
    }
#endif
}

void window_frame_toggle_fullscreen(struct app_context_s* app)
{
    if (app == NULL || app->window == NULL)
    {
        return;
    }

    if (frame_state.fullscreen)
    {
        /* 还原窗口矩形后再退出全屏，避免闪烁 */
        SDL_SetWindowFullscreen(app->window, false);
        SDL_SetWindowPosition(app->window, frame_state.saved_x, frame_state.saved_y);
        SDL_SetWindowSize(app->window, frame_state.saved_w, frame_state.saved_h);
        frame_state.fullscreen = 0;
        return;
    }

    /* SDL 全屏（无边框覆盖显示器），交换链与事件全部由 SDL 管理 */
    SDL_GetWindowPosition(app->window, &frame_state.saved_x, &frame_state.saved_y);
    SDL_GetWindowSize(app->window, &frame_state.saved_w, &frame_state.saved_h);

    if (SDL_SetWindowFullscreen(app->window, true))
    {
        frame_state.fullscreen = 1;
    }
    else
    {
        LOG_ERROR("window_frame: 进入全屏失败: %s", SDL_GetError());

    }
}

/* ---------- 拖拽 / 缩放 ---------- */

static void begin_interaction(struct app_context_s* app, int mode, int edges)
{
    int window_x = 0;
    int window_y = 0;
    int window_w = 0;
    int window_h = 0;
    float global_x = 0.0f;
    float global_y = 0.0f;

    SDL_GetWindowPosition(app->window, &window_x, &window_y);
    SDL_GetWindowSize(app->window, &window_w, &window_h);
    SDL_GetGlobalMouseState(&global_x, &global_y);

    frame_state.drag_mode = mode;
    frame_state.resize_edges = edges;
    frame_state.start_mouse_x = (int)global_x;
    frame_state.start_mouse_y = (int)global_y;
    frame_state.start_win_x = window_x;
    frame_state.start_win_y = window_y;
    frame_state.start_win_w = window_w;
    frame_state.start_win_h = window_h;

    SDL_CaptureMouse(true);
}

int window_frame_handle_button_down(struct app_context_s* app, float x, float y)
{
    if (app == NULL || app->window == NULL)
    {
        return 0;
    }

    /* 边缘缩放区 */
    int edges = hit_test_edges(app, x, y);
    if (edges != 0)
    {
        begin_interaction(app, DRAG_RESIZE, edges);
        return 1;
    }
    return 0;
}

void window_frame_start_drag(struct app_context_s* app, float x, float y)
{
    if (app == NULL || window_is_fullscreen())
    {
        return;
    }
    if (app->mouse_over_plugin)
    {
        return;   /* 鼠标在插件组件上：松手属于插件，不作为窗口拖动抓手 */
    }
    (void)x;
    (void)y;
    begin_interaction(app, DRAG_MOVE, 0);
}

void window_frame_handle_button_up(struct app_context_s* app)
{
    (void)app;
    if (frame_state.drag_mode != DRAG_NONE)
    {
        frame_state.drag_mode = DRAG_NONE;
        frame_state.resize_edges = 0;
        SDL_CaptureMouse(false);
    }
    apply_cursor(0);
}

int window_frame_handle_motion(struct app_context_s* app, float x, float y)
{
    if (app == NULL || app->window == NULL)
    {
        return 0;
    }

    if (frame_state.drag_mode == DRAG_MOVE)
    {
        float global_x = 0.0f;
        float global_y = 0.0f;
        SDL_GetGlobalMouseState(&global_x, &global_y);

        int new_x = frame_state.start_win_x + (int)(global_x - (float)frame_state.start_mouse_x);
        int new_y = frame_state.start_win_y + (int)(global_y - (float)frame_state.start_mouse_y);
        SDL_SetWindowPosition(app->window, new_x, new_y);
        return 1;
    }

    if (frame_state.drag_mode == DRAG_RESIZE)
    {
        float global_x = 0.0f;
        float global_y = 0.0f;
        SDL_GetGlobalMouseState(&global_x, &global_y);

        float dx = global_x - (float)frame_state.start_mouse_x;
        float dy = global_y - (float)frame_state.start_mouse_y;

        int left = frame_state.start_win_x;
        int top = frame_state.start_win_y;
        int width = frame_state.start_win_w;
        int height = frame_state.start_win_h;
        int edges = frame_state.resize_edges;

        if (edges & EDGE_R)
        {
            width = (int)(frame_state.start_win_w + dx);
        }
        if (edges & EDGE_B)
        {
            height = (int)(frame_state.start_win_h + dy);
        }
        if (edges & EDGE_L)
        {
            width = (int)(frame_state.start_win_w - dx);
        }
        if (edges & EDGE_T)
        {
            height = (int)(frame_state.start_win_h - dy);
        }

        /* 最小尺寸约束；从左/上缩放时同步补偿位置 */
        if (width < (int)YIA_MIN_WIDTH)
        {
            width = (int)YIA_MIN_WIDTH;
            if (edges & EDGE_L)
            {
                left = frame_state.start_win_x + frame_state.start_win_w - width;
            }
        }
        if (height < (int)YIA_MIN_HEIGHT)
        {
            height = (int)YIA_MIN_HEIGHT;
            if (edges & EDGE_T)
            {
                top = frame_state.start_win_y + frame_state.start_win_h - height;
            }
        }

        SDL_SetWindowPosition(app->window, left, top);
        SDL_SetWindowSize(app->window, width, height);
        return 1;
    }

    /* 空闲状态：更新边缘缩放光标 */
    apply_cursor(hit_test_edges(app, x, y));
    return 0;
}
