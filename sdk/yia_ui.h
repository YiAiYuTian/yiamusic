#ifndef YIA_UI_H
#define YIA_UI_H

/*
 * yiamusic 轻量 UI 节点库（SDK v17）
 *
 * - 节点树：z / visible / alpha / offset / parent / children
 * - 绘制：宿主按颜色→文字→纹理提交，但每个节点先 set_layer(z)，
 *   深度测试保证高 z 覆盖低 z；同层内保持提交顺序。
 * - 动画：alpha / offset_x / offset_y，线性/缓入缓出/回弹
 * - 类型化工厂：panel / label / button / image / custom
 * - 点击：yia_ui_click() 从最高 z 向下命中，模态节点可阻断下层
 *
 * 这是 header-only 库：插件把 yia_ui.h 放到 include 路径即可，
 * 不需要链接额外静态库。所有内存走 host alloc/free。
 */

#include "yia_plugin.h"

#include <math.h>
#include <string.h>

typedef struct yia_ui_node yia_ui_node;

typedef struct yia_ui_context
{
    const yia_host_api* api;
    void* host;
    yia_ui_node* pressed;
    yia_ui_node* focused;
} yia_ui_context;

typedef void (*yia_ui_draw_fn)(yia_ui_context* ctx, yia_ui_node* node, void* user);
typedef void (*yia_ui_click_fn)(yia_ui_context* ctx, yia_ui_node* node, void* user);

typedef enum yia_ui_ease
{
    YIA_UI_EASE_LINEAR = 0,
    YIA_UI_EASE_OUT_CUBIC,
    YIA_UI_EASE_IN_OUT_CUBIC,
    YIA_UI_EASE_OUT_BACK
} yia_ui_ease;

typedef enum yia_ui_prop
{
    YIA_UI_PROP_ALPHA = 0,
    YIA_UI_PROP_OFFSET_X,
    YIA_UI_PROP_OFFSET_Y,
    YIA_UI_PROP_SCALE
} yia_ui_prop;

typedef struct yia_ui_anim
{
    int prop;
    float from;
    float to;
    float elapsed;
    float duration;
    float delay;
    int ease;
    struct yia_ui_anim* next;
} yia_ui_anim;

struct yia_ui_node
{
    int z;
    int visible;
    int modal;
    int focusable;
    int hovered;
    int pressed;
    int disabled;
    float x, y, w, h;
    float alpha;
    float offset_x, offset_y;
    float scale;

    yia_ui_draw_fn draw;
    yia_ui_click_fn on_click;
    void* user;
    void* click_user;
    void (*free_user)(yia_ui_context* ctx, void* user);

    yia_ui_node* parent;
    yia_ui_node* first_child;
    yia_ui_node* next_sibling;

    yia_ui_anim* anims;
};

/* ---------- 基础 ---------- */

static inline yia_ui_node* yia_ui_node_new(yia_ui_context* ctx, int z,
                                    yia_ui_draw_fn draw, void* user)
{
    if (ctx == NULL || ctx->api == NULL || ctx->api->alloc == NULL)
    {
        return NULL;
    }
    yia_ui_node* n = (yia_ui_node*)ctx->api->alloc(ctx->host, sizeof(yia_ui_node));
    if (n == NULL)
    {
        return NULL;
    }
    memset(n, 0, sizeof(*n));
    n->z = z;
    n->visible = 1;
    n->alpha = 1.0f;
    n->scale = 1.0f;
    n->draw = draw;
    n->user = user;
    return n;
}

static inline void yia_ui_destroy(yia_ui_context* ctx, yia_ui_node* node)
{
    if (ctx == NULL || ctx->api == NULL || node == NULL)
    {
        return;
    }
    yia_ui_node* child = node->first_child;
    while (child != NULL)
    {
        yia_ui_node* next = child->next_sibling;
        yia_ui_destroy(ctx, child);
        child = next;
    }
    yia_ui_anim* anim = node->anims;
    while (anim != NULL)
    {
        yia_ui_anim* next = anim->next;
        ctx->api->free_fn(ctx->host, anim);
        anim = next;
    }
    if (node->free_user != NULL && node->user != NULL)
    {
        node->free_user(ctx, node->user);
    }
    ctx->api->free_fn(ctx->host, node);
}

static inline void yia_ui_add_child(yia_ui_node* parent, yia_ui_node* child)
{
    if (parent == NULL || child == NULL)
    {
        return;
    }
    child->parent = parent;
    child->next_sibling = NULL;
    if (parent->first_child == NULL)
    {
        parent->first_child = child;
        return;
    }
    yia_ui_node* last = parent->first_child;
    while (last->next_sibling != NULL)
    {
        last = last->next_sibling;
    }
    last->next_sibling = child;
}

static inline void yia_ui_set_rect(yia_ui_node* node, float x, float y, float w, float h)
{
    if (node == NULL)
    {
        return;
    }
    node->x = x;
    node->y = y;
    node->w = w;
    node->h = h;
}

static inline void yia_ui_set_disabled(yia_ui_node* node, int disabled)
{
    if (node != NULL) node->disabled = disabled ? 1 : 0;
}

static inline void yia_ui_set_visible(yia_ui_node* node, int visible)
{
    if (node != NULL)
    {
        node->visible = visible ? 1 : 0;
    }
}

/* ---------- 动画 ---------- */

static inline float yia_ui_ease_apply(int ease, float t)
{
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    switch (ease)
    {
    case YIA_UI_EASE_OUT_CUBIC:
    {
        float u = 1.0f - t;
        return 1.0f - u * u * u;
    }
    case YIA_UI_EASE_IN_OUT_CUBIC:
        return (t < 0.5f) ? 4.0f * t * t * t
                          : 1.0f - powf(-2.0f * t + 2.0f, 3.0f) * 0.5f;
    case YIA_UI_EASE_OUT_BACK:
    {
        const float c1 = 1.70158f;
        const float c3 = c1 + 1.0f;
        float u = t - 1.0f;
        return 1.0f + c3 * u * u * u + c1 * u * u;
    }
    default:
        return t;
    }
}

static inline void yia_ui_animate(yia_ui_context* ctx, yia_ui_node* node, int prop,
                           float to, float duration, float delay, int ease)
{
    if (ctx == NULL || node == NULL || ctx->api == NULL || duration <= 0.0f)
    {
        return;
    }
    yia_ui_anim* a = (yia_ui_anim*)ctx->api->alloc(ctx->host, sizeof(yia_ui_anim));
    if (a == NULL)
    {
        return;
    }
    memset(a, 0, sizeof(*a));
    a->prop = prop;
    a->from = (prop == YIA_UI_PROP_ALPHA) ? node->alpha
             : (prop == YIA_UI_PROP_OFFSET_X) ? node->offset_x
             : (prop == YIA_UI_PROP_OFFSET_Y) ? node->offset_y : node->scale;
    a->to = to;
    a->duration = duration;
    a->delay = delay;
    a->ease = ease;
    a->next = node->anims;
    node->anims = a;
}

static inline void yia_ui_update(yia_ui_context* ctx, yia_ui_node* node, float dt)
{
    if (node == NULL || dt <= 0.0f)
    {
        return;
    }
    yia_ui_anim* a = node->anims;
    yia_ui_anim* prev = NULL;
    while (a != NULL)
    {
        yia_ui_anim* next = a->next;
        if (a->delay > 0.0f)
        {
            a->delay -= dt;
        }
        else
        {
            a->elapsed += dt;
            float t = a->elapsed / a->duration;
            float k = yia_ui_ease_apply(a->ease, t);
            float value = a->from + (a->to - a->from) * k;
            if (a->prop == YIA_UI_PROP_ALPHA) node->alpha = value;
            else if (a->prop == YIA_UI_PROP_OFFSET_X) node->offset_x = value;
            else if (a->prop == YIA_UI_PROP_OFFSET_Y) node->offset_y = value;
            else node->scale = value;
        }
        if (a->elapsed >= a->duration && a->delay <= 0.0f)
        {
            if (prev == NULL) node->anims = next;
            else prev->next = next;
            ctx->api->free_fn(ctx->host, a);
        }
        else
        {
            prev = a;
        }
        a = next;
    }

    for (yia_ui_node* c = node->first_child; c != NULL; c = c->next_sibling)
    {
        yia_ui_update(ctx, c, dt);
    }
}

/* 打开/关闭过渡：fade + 从下方 8px 滑入 */
static inline void yia_ui_show(yia_ui_context* ctx, yia_ui_node* node, int visible, int animated)
{
    if (ctx == NULL || node == NULL)
    {
        return;
    }
    if (visible)
    {
        node->visible = 1;
        if (animated)
        {
            node->alpha = 0.0f;
            node->offset_y = 8.0f;
            node->scale = 0.96f;
            yia_ui_animate(ctx, node, YIA_UI_PROP_ALPHA, 1.0f, 0.18f, 0.0f, YIA_UI_EASE_OUT_CUBIC);
            yia_ui_animate(ctx, node, YIA_UI_PROP_OFFSET_Y, 0.0f, 0.18f, 0.0f, YIA_UI_EASE_OUT_CUBIC);
            yia_ui_animate(ctx, node, YIA_UI_PROP_SCALE, 1.0f, 0.20f, 0.0f, YIA_UI_EASE_OUT_BACK);
        }
        else
        {
            node->alpha = 1.0f;
            node->offset_y = 0.0f;
            node->scale = 1.0f;
        }
    }
    else
    {
        node->visible = 0;
    }
}

/* ---------- 绘制 ---------- */

static inline yia_ui_node* yia_ui_next_child(yia_ui_node* parent, float min_z, float* out_z)
{
    yia_ui_node* best = NULL;
    float best_z = 1e9f;
    for (yia_ui_node* c = parent->first_child; c != NULL; c = c->next_sibling)
    {
        if (c->visible && c->z >= min_z && c->z < best_z)
        {
            best = c;
            best_z = (float)c->z;
        }
    }
    if (out_z != NULL) *out_z = best_z;
    return best;
}

static inline void yia_ui_draw_node(yia_ui_context* ctx, yia_ui_node* node)
{
    if (ctx == NULL || node == NULL || !node->visible)
    {
        return;
    }
    ctx->api->set_layer(ctx->host, (float)node->z / 1000.0f);
    ctx->api->set_ui_alpha(ctx->host, node->alpha);
    ctx->api->set_ui_offset(ctx->host, node->offset_x, node->offset_y);
    ctx->api->set_ui_scale(ctx->host, node->scale);
    if (node->draw != NULL)
    {
        node->draw(ctx, node, node->user);
    }
    ctx->api->set_ui_alpha(ctx->host, 1.0f);
    ctx->api->set_ui_offset(ctx->host, 0.0f, 0.0f);
    ctx->api->set_ui_scale(ctx->host, 1.0f);

    float min_z = -1e9f;
    for (;;)
    {
        float z = 0.0f;
        yia_ui_node* c = yia_ui_next_child(node, min_z, &z);
        if (c == NULL)
        {
            break;
        }
        yia_ui_draw_node(ctx, c);
        min_z = z + 0.0001f;
    }
}

static inline void yia_ui_draw(yia_ui_context* ctx, yia_ui_node* root)
{
    if (ctx == NULL || root == NULL)
    {
        return;
    }
    float min_z = -1e9f;
    for (;;)
    {
        float z = 0.0f;
        yia_ui_node* c = yia_ui_next_child(root, min_z, &z);
        if (c == NULL)
        {
            break;
        }
        yia_ui_draw_node(ctx, c);
        min_z = z + 0.0001f;
    }
}

/* ---------- 命中测试 / 点击 ---------- */

static inline int yia_ui_contains(const yia_ui_node* n, float x, float y)
{
    return n != NULL && x >= n->x && x <= n->x + n->w &&
           y >= n->y && y <= n->y + n->h;
}

static inline yia_ui_node* yia_ui_hit_node(yia_ui_node* node, float x, float y)
{
    if (node == NULL || !node->visible)
    {
        return NULL;
    }
    /* 子节点优先（高 z 由调用方从高到低遍历） */
    yia_ui_node* best = NULL;
    float best_z = -1e9f;
    for (yia_ui_node* c = node->first_child; c != NULL; c = c->next_sibling)
    {
        yia_ui_node* hit = yia_ui_hit_node(c, x, y);
        if (hit != NULL && hit->z >= best_z)
        {
            best = hit;
            best_z = (float)hit->z;
        }
    }
    if (best != NULL)
    {
        return best;
    }
    return yia_ui_contains(node, x, y) ? node : NULL;
}

static inline yia_ui_node* yia_ui_hit(yia_ui_node* root, float x, float y)
{
    return yia_ui_hit_node(root, x, y);
}

static inline int yia_ui_click(yia_ui_context* ctx, yia_ui_node* root, float x, float y)
{
    yia_ui_node* hit = yia_ui_hit(root, x, y);
    while (hit != NULL)
    {
        if (hit->on_click != NULL && !hit->disabled)
        {
            hit->on_click(ctx, hit, hit->click_user);
            return 1;
        }
        hit = hit->parent;
    }
    return 0;
}

/* 指针状态机：按下记录命中节点，抬起时同一节点才触发 click。
   调用方每帧把宿主鼠标的 pressed/released 传进来即可。 */
static inline int yia_ui_pointer(yia_ui_context* ctx, yia_ui_node* root,
                                 float x, float y, int pressed, int released)
{
    if (ctx == NULL || root == NULL)
    {
        return 0;
    }
    if (pressed)
    {
        ctx->pressed = yia_ui_hit(root, x, y);
        ctx->focused = ctx->pressed;
        if (ctx->pressed != NULL) ctx->pressed->pressed = 1;
        return ctx->pressed != NULL;
    }
    if (released && ctx->pressed != NULL)
    {
        yia_ui_node* hit = yia_ui_hit(root, x, y);
        yia_ui_node* was = ctx->pressed;
        ctx->pressed = NULL;
        was->pressed = 0;
        if (hit == was && was->on_click != NULL && !was->disabled)
        {
            was->on_click(ctx, was, was->click_user);
            return 1;
        }
    }
    return 0;
}

static inline void yia_ui_collect_focus(yia_ui_node* node, yia_ui_node** out, int* count, int max)
{
    if (node == NULL || !node->visible || *count >= max)
    {
        return;
    }
    if (node->focusable)
    {
        out[(*count)++] = node;
    }
    for (yia_ui_node* c = node->first_child; c != NULL; c = c->next_sibling)
    {
        yia_ui_collect_focus(c, out, count, max);
    }
}

static inline yia_ui_node* yia_ui_focus_next(yia_ui_context* ctx, yia_ui_node* root, int dir)
{
    if (ctx == NULL || root == NULL)
    {
        return NULL;
    }
    yia_ui_node* list[64];
    int count = 0;
    yia_ui_collect_focus(root, list, &count, 64);
    if (count == 0)
    {
        ctx->focused = NULL;
        return NULL;
    }
    int current = -1;
    for (int i = 0; i < count; i++)
    {
        if (list[i] == ctx->focused)
        {
            current = i;
            break;
        }
    }
    int next = (current < 0) ? (dir >= 0 ? 0 : count - 1)
                             : (current + (dir >= 0 ? 1 : -1) + count) % count;
    ctx->focused = list[next];
    return ctx->focused;
}
/* ---------- 类型化工厂 ---------- */

typedef struct yia_ui_label_data
{
    char* text;
    float size;
    float color[4];
} yia_ui_label_data;

static inline void yia_ui_free_label(yia_ui_context* ctx, void* user)
{
    yia_ui_label_data* d = (yia_ui_label_data*)user;
    if (d != NULL)
    {
        if (d->text != NULL) ctx->api->free_fn(ctx->host, d->text);
        ctx->api->free_fn(ctx->host, d);
    }
}

static inline void yia_ui_label_draw(yia_ui_context* ctx, yia_ui_node* node, void* user)
{
    yia_ui_label_data* d = (yia_ui_label_data*)user;
    if (d != NULL && d->text != NULL)
    {
        ctx->api->draw_text(ctx->host, node->x, node->y, d->text, d->size, d->color);
    }
}

static inline yia_ui_node* yia_ui_create_label(yia_ui_context* ctx, int z,
                                        float x, float y, const char* text,
                                        float size, const float color[4])
{
    if (ctx == NULL || ctx->api == NULL || text == NULL)
    {
        return NULL;
    }
    yia_ui_node* node = yia_ui_node_new(ctx, z, yia_ui_label_draw, NULL);
    if (node == NULL)
    {
        return NULL;
    }
    yia_ui_label_data* d = (yia_ui_label_data*)ctx->api->alloc(ctx->host, sizeof(yia_ui_label_data));
    if (d == NULL)
    {
        yia_ui_destroy(ctx, node);
        return NULL;
    }
    memset(d, 0, sizeof(*d));
    size_t len = strlen(text);
    d->text = (char*)ctx->api->alloc(ctx->host, len + 1);
    if (d->text == NULL)
    {
        ctx->api->free_fn(ctx->host, d);
        yia_ui_destroy(ctx, node);
        return NULL;
    }
    memcpy(d->text, text, len + 1);
    d->size = size;
    memcpy(d->color, color, sizeof(d->color));
    node->user = d;
    node->free_user = yia_ui_free_label;
    yia_ui_set_rect(node, x, y, 0.0f, 0.0f);
    return node;
}

static inline void yia_ui_free_panel(yia_ui_context* ctx, void* user);

typedef struct yia_ui_panel_data
{
    float radius;
    float color[4];
    float border[4];
    int has_border;
} yia_ui_panel_data;

static inline void yia_ui_panel_draw(yia_ui_context* ctx, yia_ui_node* node, void* user)
{
    yia_ui_panel_data* d = (yia_ui_panel_data*)user;
    if (d == NULL)
    {
        return;
    }
    ctx->api->draw_rounded_rect(ctx->host, node->x, node->y, node->w, node->h, d->radius, d->color);
    if (d->has_border)
    {
        ctx->api->draw_rounded_rect_outline(ctx->host, node->x, node->y, node->w, node->h,
                                            d->radius, 1.0f, d->border);
    }
}

static inline yia_ui_node* yia_ui_create_panel(yia_ui_context* ctx, int z,
                                        float x, float y, float w, float h,
                                        float radius, const float color[4])
{
    yia_ui_node* node = yia_ui_node_new(ctx, z, yia_ui_panel_draw, NULL);
    if (node == NULL)
    {
        return NULL;
    }
    yia_ui_panel_data* d = (yia_ui_panel_data*)ctx->api->alloc(ctx->host, sizeof(yia_ui_panel_data));
    if (d == NULL)
    {
        yia_ui_destroy(ctx, node);
        return NULL;
    }
    memset(d, 0, sizeof(*d));
    d->radius = radius;
    memcpy(d->color, color, sizeof(d->color));
    node->user = d;
    node->free_user = yia_ui_free_panel;
    yia_ui_set_rect(node, x, y, w, h);
    return node;
}

typedef struct yia_ui_button_data
{
    char* text;
    float size;
    float radius;
    float color[4];
    float hover[4];
    float text_color[4];
    int hovered;
} yia_ui_button_data;

static inline void yia_ui_free_panel(yia_ui_context* ctx, void* user)
{
    if (user != NULL) ctx->api->free_fn(ctx->host, user);
}

static inline void yia_ui_free_button(yia_ui_context* ctx, void* user)
{
    yia_ui_button_data* d = (yia_ui_button_data*)user;
    if (d != NULL)
    {
        if (d->text != NULL) ctx->api->free_fn(ctx->host, d->text);
        ctx->api->free_fn(ctx->host, d);
    }
}

static inline void yia_ui_button_draw(yia_ui_context* ctx, yia_ui_node* node, void* user)
{
    yia_ui_button_data* d = (yia_ui_button_data*)user;
    if (d == NULL)
    {
        return;
    }
    float mx = 0.0f, my = 0.0f;
    int inside = 0;
    ctx->api->get_mouse_state(ctx->host, &mx, &my, &inside);
    node->hovered = inside && yia_ui_contains(node, mx, my);
    float bg[4];
    const float* src = node->hovered ? d->hover : d->color;
    memcpy(bg, src, sizeof(bg));
    if (node->disabled) bg[3] *= 0.35f;
    else if (node->pressed) bg[3] *= 0.72f;
    ctx->api->draw_rounded_rect(ctx->host, node->x, node->y, node->w, node->h, d->radius, bg);
    if (ctx->focused == node)
    {
        ctx->api->draw_rounded_rect_outline(ctx->host, node->x, node->y, node->w, node->h,
                                            d->radius, 1.0f, d->text_color);
    }
    if (d->text != NULL)
    {
        float tw = ctx->api->measure_text(ctx->host, d->text, d->size);
        float tc[4];
        memcpy(tc, d->text_color, sizeof(tc));
        if (node->disabled) tc[3] *= 0.4f;
        ctx->api->draw_text(ctx->host, node->x + (node->w - tw) * 0.5f,
                           node->y + (node->h - d->size) * 0.5f,
                           d->text, d->size, tc);
    }
}

static inline yia_ui_node* yia_ui_create_button(yia_ui_context* ctx, int z,
                                         float x, float y, float w, float h,
                                         const char* text, float size, float radius,
                                         const float color[4], const float hover[4],
                                         const float text_color[4],
                                         yia_ui_click_fn on_click, void* user)
{
    yia_ui_node* node = yia_ui_node_new(ctx, z, yia_ui_button_draw, NULL);
    if (node == NULL)
    {
        return NULL;
    }
    yia_ui_button_data* d = (yia_ui_button_data*)ctx->api->alloc(ctx->host, sizeof(yia_ui_button_data));
    if (d == NULL)
    {
        yia_ui_destroy(ctx, node);
        return NULL;
    }
    memset(d, 0, sizeof(*d));
    size_t len = text != NULL ? strlen(text) : 0;
    if (len > 0)
    {
        d->text = (char*)ctx->api->alloc(ctx->host, len + 1);
        if (d->text == NULL)
        {
            ctx->api->free_fn(ctx->host, d);
            yia_ui_destroy(ctx, node);
            return NULL;
        }
        memcpy(d->text, text, len + 1);
    }
    d->size = size;
    d->radius = radius;
    memcpy(d->color, color, sizeof(d->color));
    memcpy(d->hover, hover, sizeof(d->hover));
    memcpy(d->text_color, text_color, sizeof(d->text_color));
    node->user = d;
    node->click_user = user;
    node->on_click = on_click;
    node->free_user = yia_ui_free_button;
    node->focusable = 1;
    yia_ui_set_rect(node, x, y, w, h);
    return node;
}

typedef struct yia_ui_image_data
{
    void* texture;
    float alpha;
} yia_ui_image_data;

static inline void yia_ui_image_draw(yia_ui_context* ctx, yia_ui_node* node, void* user)
{
    yia_ui_image_data* d = (yia_ui_image_data*)user;
    if (d != NULL && d->texture != NULL)
    {
        ctx->api->draw_texture(ctx->host, d->texture, node->x, node->y,
                               node->w, node->h, d->alpha);
    }
}

static inline yia_ui_node* yia_ui_create_image(yia_ui_context* ctx, int z,
                                        float x, float y, float w, float h,
                                        void* texture, float alpha)
{
    yia_ui_node* node = yia_ui_node_new(ctx, z, yia_ui_image_draw, NULL);
    if (node == NULL)
    {
        return NULL;
    }
    yia_ui_image_data* d = (yia_ui_image_data*)ctx->api->alloc(ctx->host, sizeof(yia_ui_image_data));
    if (d == NULL)
    {
        yia_ui_destroy(ctx, node);
        return NULL;
    }
    d->texture = texture;
    d->alpha = alpha;
    node->user = d;
    yia_ui_set_rect(node, x, y, w, h);
    return node;
}

#endif /* YIA_UI_H */
