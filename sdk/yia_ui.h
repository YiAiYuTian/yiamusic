#ifndef YIA_UI_H
#define YIA_UI_H

/*
 * yiamusic 轻量 UI 节点库（SDK v17）
 *
 * 结构：
 *   yia_ui_desc_t（基类，放在每个派生 desc 的第一位）
 *     ├─ panel / label / button / image / custom
 *   yia_ui_node_t（基类，放在每个派生 node 的第一位）
 *     ├─ panel / label / button / image / custom
 *
 * 一个入口：yia_ui_create(ctx, &desc.base)
 * 内部按 desc->type 转成派生类型；运行期绘制/点击/销毁走 vtable。
 *
 * header-only，所有内存走 host alloc/free。
 */

#include "yia_plugin.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define YIA_UI_DESC_VERSION 1u

typedef struct yia_ui_node_s yia_ui_node_t;

typedef struct yia_ui_context_s
{
    const yia_host_api_t* api;
    void* host;
    yia_ui_node_t* pressed;
    yia_ui_node_t* focused;
} yia_ui_context_t;

typedef enum yia_ui_type
{
    YIA_UI_PANEL = 1,
    YIA_UI_LABEL,
    YIA_UI_BUTTON,
    YIA_UI_IMAGE,
    YIA_UI_CUSTOM
} yia_ui_type;

typedef enum yia_ui_flags
{
    YIA_UI_FLAG_VISIBLE   = 1u << 0,
    YIA_UI_FLAG_MODAL     = 1u << 1,
    YIA_UI_FLAG_FOCUSABLE = 1u << 2
} yia_ui_flags;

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

typedef struct yia_ui_anim_s
{
    int prop;
    float from;
    float to;
    float elapsed;
    float duration;
    float delay;
    int ease;
    struct yia_ui_anim_s* next;
} yia_ui_anim_t;

/* ---------- desc 继承 ---------- */

typedef struct yia_ui_desc_s
{
    uint32_t size;      /* sizeof(具体 desc)，ABI 校验 */
    uint32_t version;   /* YIA_UI_DESC_VERSION */
    int type;           /* yia_ui_type */
    int z;
    uint32_t flags;     /* yia_ui_flags */
    float x, y, w, h;
} yia_ui_desc_t;

typedef struct yia_ui_panel_desc_s
{
    yia_ui_desc_t base;
    float radius;
    float color[4];
    float border[4];
    int has_border;
} yia_ui_panel_desc_t;

typedef struct yia_ui_label_desc_s
{
    yia_ui_desc_t base;
    const char* text;
    float size;
    float color[4];
} yia_ui_label_desc_t;

typedef struct yia_ui_button_desc_s
{
    yia_ui_desc_t base;
    const char* text;
    float size;
    float radius;
    float color[4];
    float hover[4];
    float text_color[4];
    void (*on_click)(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user);
    void* user;
} yia_ui_button_desc_t;

typedef struct yia_ui_image_desc_s
{
    yia_ui_desc_t base;
    void* texture;
    float alpha;
} yia_ui_image_desc_t;

typedef void (*yia_ui_draw_fn)(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user);
typedef void (*yia_ui_click_fn)(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user);

typedef struct yia_ui_custom_desc_s
{
    yia_ui_desc_t base;
    yia_ui_draw_fn draw;
    yia_ui_click_fn click;
    void* user;
    void (*free_user)(yia_ui_context_t* ctx, void* user);
} yia_ui_custom_desc_t;

/* ---------- node 继承 ---------- */

typedef struct yia_ui_vtable_s
{
    void (*draw)(yia_ui_context_t* ctx, yia_ui_node_t* node);
    int (*click)(yia_ui_context_t* ctx, yia_ui_node_t* node);
    void (*free)(yia_ui_context_t* ctx, yia_ui_node_t* node);
} yia_ui_vtable_t;

struct yia_ui_node_s
{
    int type;                 /* yia_ui_type */
    const yia_ui_vtable_t* vt;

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

    void* click_user;

    yia_ui_node_t* parent;
    yia_ui_node_t* first_child;
    yia_ui_node_t* next_sibling;

    yia_ui_anim_t* anims;
};

typedef struct yia_ui_panel_node_s
{
    yia_ui_node_t base;
    float radius;
    float color[4];
    float border[4];
    int has_border;
} yia_ui_panel_node_t;

typedef struct yia_ui_label_node_s
{
    yia_ui_node_t base;
    char* text;
    float size;
    float color[4];
} yia_ui_label_node_t;

typedef struct yia_ui_button_node_s
{
    yia_ui_node_t base;
    char* text;
    float size;
    float radius;
    float color[4];
    float hover[4];
    float text_color[4];
    void (*on_click)(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user);
} yia_ui_button_node_t;

typedef struct yia_ui_image_node_s
{
    yia_ui_node_t base;
    void* texture;
    float alpha;
} yia_ui_image_node_t;

typedef struct yia_ui_custom_node_s
{
    yia_ui_node_t base;
    yia_ui_draw_fn draw;
    yia_ui_click_fn click;
    void* user;
    void (*free_user)(yia_ui_context_t* ctx, void* user);
} yia_ui_custom_node_t;

/* ---------- 基础工具 ---------- */

static inline char* yia_ui_strdup(yia_ui_context_t* ctx, const char* text)
{
    if (ctx == NULL || ctx->api == NULL || ctx->api->alloc == NULL)
    {
        return NULL;
    }
    if (text == NULL)
    {
        text = "";
    }
    size_t n = strlen(text) + 1;
    char* out = (char*)ctx->api->alloc(ctx->host, n);
    if (out != NULL)
    {
        memcpy(out, text, n);
    }
    return out;
}

static inline yia_ui_node_t* yia_ui_node_alloc(yia_ui_context_t* ctx, size_t size,
                                             const yia_ui_desc_t* desc,
                                             const yia_ui_vtable_t* vt)
{
    if (ctx == NULL || ctx->api == NULL || desc == NULL || vt == NULL)
    {
        return NULL;
    }
    if (desc->version != YIA_UI_DESC_VERSION || desc->size < sizeof(yia_ui_desc_t))
    {
        return NULL;
    }
    yia_ui_node_t* n = (yia_ui_node_t*)ctx->api->alloc(ctx->host, size);
    if (n == NULL)
    {
        return NULL;
    }
    memset(n, 0, size);
    n->type = desc->type;
    n->vt = vt;
    n->z = desc->z;
    n->visible = (desc->flags & YIA_UI_FLAG_VISIBLE) || desc->flags == 0;
    n->modal = (desc->flags & YIA_UI_FLAG_MODAL) ? 1 : 0;
    n->focusable = (desc->flags & YIA_UI_FLAG_FOCUSABLE) ? 1 : 0;
    n->alpha = 1.0f;
    n->scale = 1.0f;
    n->x = desc->x;
    n->y = desc->y;
    n->w = desc->w;
    n->h = desc->h;
    return n;
}

static inline void yia_ui_destroy(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    if (ctx == NULL || ctx->api == NULL || node == NULL)
    {
        return;
    }
    yia_ui_node_t* child = node->first_child;
    while (child != NULL)
    {
        yia_ui_node_t* next = child->next_sibling;
        yia_ui_destroy(ctx, child);
        child = next;
    }
    yia_ui_anim_t* anim = node->anims;
    while (anim != NULL)
    {
        yia_ui_anim_t* next = anim->next;
        ctx->api->free_fn(ctx->host, anim);
        anim = next;
    }
    if (node->vt != NULL && node->vt->free != NULL)
    {
        node->vt->free(ctx, node);
    }
    ctx->api->free_fn(ctx->host, node);
}

static inline void yia_ui_add_child(yia_ui_node_t* parent, yia_ui_node_t* child)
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
    yia_ui_node_t* last = parent->first_child;
    while (last->next_sibling != NULL)
    {
        last = last->next_sibling;
    }
    last->next_sibling = child;
}

static inline void yia_ui_set_rect(yia_ui_node_t* node, float x, float y, float w, float h)
{
    if (node != NULL)
    {
        node->x = x;
        node->y = y;
        node->w = w;
        node->h = h;
    }
}

static inline void yia_ui_set_visible(yia_ui_node_t* node, int visible)
{
    if (node != NULL) node->visible = visible ? 1 : 0;
}

static inline void yia_ui_set_disabled(yia_ui_node_t* node, int disabled)
{
    if (node != NULL) node->disabled = disabled ? 1 : 0;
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

static inline void yia_ui_animate(yia_ui_context_t* ctx, yia_ui_node_t* node, int prop,
                                  float to, float duration, float delay, int ease)
{
    if (ctx == NULL || node == NULL || ctx->api == NULL || duration <= 0.0f)
    {
        return;
    }
    yia_ui_anim_t* a = (yia_ui_anim_t*)ctx->api->alloc(ctx->host, sizeof(yia_ui_anim_t));
    if (a == NULL) return;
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

static inline void yia_ui_update(yia_ui_context_t* ctx, yia_ui_node_t* node, float dt)
{
    if (node == NULL || dt <= 0.0f) return;

    yia_ui_anim_t* a = node->anims;
    yia_ui_anim_t* prev = NULL;
    while (a != NULL)
    {
        yia_ui_anim_t* next = a->next;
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

    for (yia_ui_node_t* c = node->first_child; c != NULL; c = c->next_sibling)
    {
        yia_ui_update(ctx, c, dt);
    }
}

static inline void yia_ui_show(yia_ui_context_t* ctx, yia_ui_node_t* node, int visible, int animated)
{
    if (ctx == NULL || node == NULL) return;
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

/* ---------- 树绘制 ---------- */

static inline yia_ui_node_t* yia_ui_next_child(yia_ui_node_t* parent, float min_z, float* out_z)
{
    yia_ui_node_t* best = NULL;
    float best_z = 1e9f;
    for (yia_ui_node_t* c = parent->first_child; c != NULL; c = c->next_sibling)
    {
        if (c->visible && (float)c->z >= min_z && (float)c->z < best_z)
        {
            best = c;
            best_z = (float)c->z;
        }
    }
    if (out_z != NULL) *out_z = best_z;
    return best;
}

static inline void yia_ui_draw_node(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    if (ctx == NULL || node == NULL || !node->visible) return;

    ctx->api->set_layer(ctx->host, (float)node->z / 1000.0f);
    ctx->api->set_ui_alpha(ctx->host, node->alpha);
    ctx->api->set_ui_offset(ctx->host, node->offset_x, node->offset_y);
    ctx->api->set_ui_scale(ctx->host, node->scale);

    if (node->vt != NULL && node->vt->draw != NULL)
    {
        node->vt->draw(ctx, node);
    }

    ctx->api->set_ui_alpha(ctx->host, 1.0f);
    ctx->api->set_ui_offset(ctx->host, 0.0f, 0.0f);
    ctx->api->set_ui_scale(ctx->host, 1.0f);

    float min_z = -1e9f;
    for (;;)
    {
        float z = 0.0f;
        yia_ui_node_t* c = yia_ui_next_child(node, min_z, &z);
        if (c == NULL) break;
        yia_ui_draw_node(ctx, c);
        min_z = z + 0.0001f;
    }
}

static inline void yia_ui_draw(yia_ui_context_t* ctx, yia_ui_node_t* root)
{
    if (ctx == NULL || root == NULL) return;
    float min_z = -1e9f;
    for (;;)
    {
        float z = 0.0f;
        yia_ui_node_t* c = yia_ui_next_child(root, min_z, &z);
        if (c == NULL) break;
        yia_ui_draw_node(ctx, c);
        min_z = z + 0.0001f;
    }
}

/* ---------- 命中 / 点击 / 焦点 ---------- */

static inline int yia_ui_contains(const yia_ui_node_t* n, float x, float y)
{
    return n != NULL && x >= n->x && x <= n->x + n->w &&
           y >= n->y && y <= n->y + n->h;
}

static inline yia_ui_node_t* yia_ui_hit_node(yia_ui_node_t* node, float x, float y)
{
    if (node == NULL || !node->visible) return NULL;

    yia_ui_node_t* best = NULL;
    float best_z = -1e9f;
    for (yia_ui_node_t* c = node->first_child; c != NULL; c = c->next_sibling)
    {
        yia_ui_node_t* hit = yia_ui_hit_node(c, x, y);
        if (hit != NULL && (float)hit->z >= best_z)
        {
            best = hit;
            best_z = (float)hit->z;
        }
    }
    if (best != NULL) return best;
    return yia_ui_contains(node, x, y) ? node : NULL;
}

static inline yia_ui_node_t* yia_ui_hit(yia_ui_node_t* root, float x, float y)
{
    return yia_ui_hit_node(root, x, y);
}

static inline int yia_ui_node_click(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    if (node == NULL || node->disabled) return 0;
    if (node->vt != NULL && node->vt->click != NULL)
    {
        return node->vt->click(ctx, node);
    }
    return 0;
}

static inline int yia_ui_click(yia_ui_context_t* ctx, yia_ui_node_t* root, float x, float y)
{
    yia_ui_node_t* hit = yia_ui_hit(root, x, y);
    while (hit != NULL)
    {
        if (yia_ui_node_click(ctx, hit)) return 1;
        hit = hit->parent;
    }
    return 0;
}

static inline int yia_ui_pointer(yia_ui_context_t* ctx, yia_ui_node_t* root,
                                 float x, float y, int pressed, int released)
{
    if (ctx == NULL || root == NULL) return 0;
    if (pressed)
    {
        ctx->pressed = yia_ui_hit(root, x, y);
        ctx->focused = ctx->pressed;
        if (ctx->pressed != NULL) ctx->pressed->pressed = 1;
        return ctx->pressed != NULL;
    }
    if (released && ctx->pressed != NULL)
    {
        yia_ui_node_t* was = ctx->pressed;
        yia_ui_node_t* hit = yia_ui_hit(root, x, y);
        ctx->pressed = NULL;
        was->pressed = 0;
        if (hit == was && yia_ui_node_click(ctx, was)) return 1;
    }
    return 0;
}

static inline void yia_ui_collect_focus(yia_ui_node_t* node, yia_ui_node_t** out, int* count, int max)
{
    if (node == NULL || !node->visible || *count >= max) return;
    if (node->focusable) out[(*count)++] = node;
    for (yia_ui_node_t* c = node->first_child; c != NULL; c = c->next_sibling)
    {
        yia_ui_collect_focus(c, out, count, max);
    }
}

static inline yia_ui_node_t* yia_ui_focus_next(yia_ui_context_t* ctx, yia_ui_node_t* root, int dir)
{
    if (ctx == NULL || root == NULL) return NULL;
    yia_ui_node_t* list[64];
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

/* ---------- vtable ---------- */

static inline void yia_ui_panel_draw(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_panel_node_t* self = (yia_ui_panel_node_t*)node;
    ctx->api->draw_rounded_rect(ctx->host, node->x, node->y, node->w, node->h,
                                self->radius, self->color);
    if (self->has_border)
    {
        ctx->api->draw_rounded_rect_outline(ctx->host, node->x, node->y, node->w, node->h,
                                            self->radius, 1.0f, self->border);
    }
}

static inline void yia_ui_label_draw(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_label_node_t* self = (yia_ui_label_node_t*)node;
    ctx->api->draw_text(ctx->host, node->x, node->y, self->text, self->size, self->color);
}

static inline void yia_ui_button_draw(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_button_node_t* self = (yia_ui_button_node_t*)node;

    float mx = 0.0f, my = 0.0f;
    int inside = 0;
    ctx->api->get_mouse_state(ctx->host, &mx, &my, &inside);
    node->hovered = inside && yia_ui_contains(node, mx, my);

    float bg[4];
    const float* src = node->hovered ? self->hover : self->color;
    memcpy(bg, src, sizeof(bg));
    if (node->disabled) bg[3] *= 0.35f;
    else if (node->pressed) bg[3] *= 0.72f;
    ctx->api->draw_rounded_rect(ctx->host, node->x, node->y, node->w, node->h,
                                self->radius, bg);
    if (ctx->focused == node)
    {
        ctx->api->draw_rounded_rect_outline(ctx->host, node->x, node->y, node->w, node->h,
                                            self->radius, 1.0f, self->text_color);
    }
    if (self->text != NULL)
    {
        float tw = ctx->api->measure_text(ctx->host, self->text, self->size);
        float tc[4];
        memcpy(tc, self->text_color, sizeof(tc));
        if (node->disabled) tc[3] *= 0.4f;
        ctx->api->draw_text(ctx->host, node->x + (node->w - tw) * 0.5f,
                           node->y + (node->h - self->size) * 0.5f,
                           self->text, self->size, tc);
    }
}

static inline void yia_ui_image_draw(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_image_node_t* self = (yia_ui_image_node_t*)node;
    if (self->texture != NULL)
    {
        ctx->api->draw_texture(ctx->host, self->texture, node->x, node->y,
                               node->w, node->h, self->alpha);
    }
}

static inline void yia_ui_custom_draw(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_custom_node_t* self = (yia_ui_custom_node_t*)node;
    if (self->draw != NULL) self->draw(ctx, node, self->user);
}

static inline int yia_ui_button_click(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_button_node_t* self = (yia_ui_button_node_t*)node;
    if (self->on_click != NULL)
    {
        self->on_click(ctx, node, node->click_user);
        return 1;
    }
    return 0;
}

static inline int yia_ui_custom_click(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_custom_node_t* self = (yia_ui_custom_node_t*)node;
    if (self->click != NULL)
    {
        self->click(ctx, node, self->user);
        return 1;
    }
    return 0;
}

static inline void yia_ui_panel_free(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    (void)ctx;
    (void)node;
}

static inline void yia_ui_label_free(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_label_node_t* self = (yia_ui_label_node_t*)node;
    if (self->text != NULL) ctx->api->free_fn(ctx->host, self->text);
}

static inline void yia_ui_button_free(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_button_node_t* self = (yia_ui_button_node_t*)node;
    if (self->text != NULL) ctx->api->free_fn(ctx->host, self->text);
}

static inline void yia_ui_image_free(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    (void)ctx;
    (void)node;
}

static inline void yia_ui_custom_free(yia_ui_context_t* ctx, yia_ui_node_t* node)
{
    yia_ui_custom_node_t* self = (yia_ui_custom_node_t*)node;
    if (self->free_user != NULL) self->free_user(ctx, self->user);
}

static const yia_ui_vtable_t yia_ui_panel_vt = { yia_ui_panel_draw, NULL, yia_ui_panel_free };
static const yia_ui_vtable_t yia_ui_label_vt = { yia_ui_label_draw, NULL, yia_ui_label_free };
static const yia_ui_vtable_t yia_ui_button_vt = { yia_ui_button_draw, yia_ui_button_click, yia_ui_button_free };
static const yia_ui_vtable_t yia_ui_image_vt = { yia_ui_image_draw, NULL, yia_ui_image_free };
static const yia_ui_vtable_t yia_ui_custom_vt = { yia_ui_custom_draw, yia_ui_custom_click, yia_ui_custom_free };

/* ---------- 统一 create ---------- */

static inline yia_ui_node_t* yia_ui_create(yia_ui_context_t* ctx, const yia_ui_desc_t* desc)
{
    if (ctx == NULL || desc == NULL) return NULL;

    switch (desc->type)
    {
    case YIA_UI_PANEL:
    {
        if (desc->size < sizeof(yia_ui_panel_desc_t)) return NULL;
        const yia_ui_panel_desc_t* d = (const yia_ui_panel_desc_t*)desc;
        yia_ui_panel_node_t* n = (yia_ui_panel_node_t*)yia_ui_node_alloc(
            ctx, sizeof(*n), desc, &yia_ui_panel_vt);
        if (n == NULL) return NULL;
        n->radius = d->radius;
        memcpy(n->color, d->color, sizeof(n->color));
        memcpy(n->border, d->border, sizeof(n->border));
        n->has_border = d->has_border;
        return &n->base;
    }
    case YIA_UI_LABEL:
    {
        if (desc->size < sizeof(yia_ui_label_desc_t)) return NULL;
        const yia_ui_label_desc_t* d = (const yia_ui_label_desc_t*)desc;
        yia_ui_label_node_t* n = (yia_ui_label_node_t*)yia_ui_node_alloc(
            ctx, sizeof(*n), desc, &yia_ui_label_vt);
        if (n == NULL) return NULL;
        n->text = yia_ui_strdup(ctx, d->text);
        n->size = d->size;
        memcpy(n->color, d->color, sizeof(n->color));
        return &n->base;
    }
    case YIA_UI_BUTTON:
    {
        if (desc->size < sizeof(yia_ui_button_desc_t)) return NULL;
        const yia_ui_button_desc_t* d = (const yia_ui_button_desc_t*)desc;
        yia_ui_button_node_t* n = (yia_ui_button_node_t*)yia_ui_node_alloc(
            ctx, sizeof(*n), desc, &yia_ui_button_vt);
        if (n == NULL) return NULL;
        n->text = yia_ui_strdup(ctx, d->text);
        n->size = d->size;
        n->radius = d->radius;
        memcpy(n->color, d->color, sizeof(n->color));
        memcpy(n->hover, d->hover, sizeof(n->hover));
        memcpy(n->text_color, d->text_color, sizeof(n->text_color));
        n->on_click = d->on_click;
        n->base.click_user = d->user;
        n->base.focusable = 1;
        return &n->base;
    }
    case YIA_UI_IMAGE:
    {
        if (desc->size < sizeof(yia_ui_image_desc_t)) return NULL;
        const yia_ui_image_desc_t* d = (const yia_ui_image_desc_t*)desc;
        yia_ui_image_node_t* n = (yia_ui_image_node_t*)yia_ui_node_alloc(
            ctx, sizeof(*n), desc, &yia_ui_image_vt);
        if (n == NULL) return NULL;
        n->texture = d->texture;
        n->alpha = d->alpha;
        return &n->base;
    }
    case YIA_UI_CUSTOM:
    {
        if (desc->size < sizeof(yia_ui_custom_desc_t)) return NULL;
        const yia_ui_custom_desc_t* d = (const yia_ui_custom_desc_t*)desc;
        yia_ui_custom_node_t* n = (yia_ui_custom_node_t*)yia_ui_node_alloc(
            ctx, sizeof(*n), desc, &yia_ui_custom_vt);
        if (n == NULL) return NULL;
        n->draw = d->draw;
        n->click = d->click;
        n->user = d->user;
        n->free_user = d->free_user;
        n->base.click_user = d->user;
        return &n->base;
    }
    default:
        return NULL;
    }
}

#endif /* YIA_UI_H */
