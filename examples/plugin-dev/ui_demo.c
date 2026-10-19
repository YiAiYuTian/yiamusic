/* yia_ui.h 示例：一个带淡入/滑入/缩放动画的节点面板 + 可点击按钮。
 * 构建方式见同目录 CMakeLists.txt；插件加载后会显示在窗口左上角。 */
#include "yia_plugin.h"
#include "yia_ui.h"

#include <stdio.h>
#include <string.h>

static const yia_host_api_t* g_api;
static void* g_host;
static yia_ui_context_t g_ui;
static yia_ui_node_t* g_root;
static double g_last_time;
static int g_clicks;

static void on_ui_click(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx;
    (void)node;
    (void)user;
    g_clicks++;
    char text[96];
    snprintf(text, sizeof(text), "yia_ui 按钮点击 %d 次", g_clicks);
    g_api->toast(g_host, text);
}

static void* create(const yia_host_api_t* api, void* host, uint32_t host_api_size)
{
    if (host_api_size < (uint32_t)sizeof(yia_host_api_t))
    {
        return NULL;
    }
    g_api = api;
    g_host = host;
    g_ui.api = api;
    g_ui.host = host;

    yia_ui_custom_desc_t root_desc;
    memset(&root_desc, 0, sizeof(root_desc));
    root_desc.base.size = (uint32_t)sizeof(root_desc);
    root_desc.base.version = YIA_UI_DESC_VERSION;
    root_desc.base.type = YIA_UI_CUSTOM;
    g_root = yia_ui_create(&g_ui, &root_desc.base);
    if (g_root == NULL)
    {
        return NULL;
    }

    const float* scrim = api->get_theme_color(host, YIA_THEME_COLOR_SCRIM);
    const float* accent = api->get_theme_color(host, YIA_THEME_COLOR_ACCENT);
    const float* text = api->get_theme_color(host, YIA_THEME_COLOR_TEXT);
    float panel[4] = { scrim[0], scrim[1], scrim[2], 0.92f };
    float btn[4] = { accent[0], accent[1], accent[2], 0.30f };
    float btn_hover[4] = { accent[0], accent[1], accent[2], 0.52f };
    float txt[4] = { text[0], text[1], text[2], 1.0f };

    yia_ui_panel_desc_t pd;
    memset(&pd, 0, sizeof(pd));
    pd.base.size = (uint32_t)sizeof(pd);
    pd.base.version = YIA_UI_DESC_VERSION;
    pd.base.type = YIA_UI_PANEL;
    pd.base.z = 500;
    pd.base.x = 40.0f; pd.base.y = 40.0f;
    pd.base.w = 300.0f; pd.base.h = 120.0f;
    pd.radius = 12.0f;
    memcpy(pd.color, panel, sizeof(pd.color));

    yia_ui_label_desc_t ld;
    memset(&ld, 0, sizeof(ld));
    ld.base.size = (uint32_t)sizeof(ld);
    ld.base.version = YIA_UI_DESC_VERSION;
    ld.base.type = YIA_UI_LABEL;
    ld.base.z = 510;
    ld.base.x = 60.0f; ld.base.y = 58.0f;
    ld.text = "yia_ui.h node demo";
    ld.size = 15.0f;
    memcpy(ld.color, txt, sizeof(ld.color));

    yia_ui_button_desc_t bd;
    memset(&bd, 0, sizeof(bd));
    bd.base.size = (uint32_t)sizeof(bd);
    bd.base.version = YIA_UI_DESC_VERSION;
    bd.base.type = YIA_UI_BUTTON;
    bd.base.z = 520;
    bd.base.x = 60.0f; bd.base.y = 96.0f;
    bd.base.w = 140.0f; bd.base.h = 30.0f;
    bd.text = "Click me";
    bd.size = 13.0f;
    bd.radius = 7.0f;
    memcpy(bd.color, btn, sizeof(bd.color));
    memcpy(bd.hover, btn_hover, sizeof(bd.hover));
    memcpy(bd.text_color, txt, sizeof(bd.text_color));
    bd.on_click = on_ui_click;

    yia_ui_node_t* box = yia_ui_create(&g_ui, &pd.base);
    yia_ui_node_t* title = yia_ui_create(&g_ui, &ld.base);
    yia_ui_node_t* button = yia_ui_create(&g_ui, &bd.base);
    if (box != NULL) yia_ui_add_child(g_root, box);
    if (title != NULL) yia_ui_add_child(g_root, title);
    if (button != NULL) yia_ui_add_child(g_root, button);

    yia_ui_show(&g_ui, box, 1, 1);
    yia_ui_show(&g_ui, title, 1, 1);
    yia_ui_show(&g_ui, button, 1, 1);

    g_last_time = 0.0;
    return &g_ui;
}

static void destroy(void* userdata)
{
    (void)userdata;
    if (g_root != NULL)
    {
        yia_ui_destroy(&g_ui, g_root);
        g_root = NULL;
    }
    g_api = NULL;
    g_host = NULL;
}

static void on_draw(void* userdata, void* host, float w, float h, double time)
{
    (void)userdata;
    (void)host;
    (void)w;
    (void)h;
    if (g_root == NULL)
    {
        return;
    }
    double dt = time - g_last_time;
    if (!(dt > 0.0) || dt > 0.25) dt = 1.0 / 60.0;
    g_last_time = time;
    yia_ui_update(&g_ui, g_root, (float)dt);

    float mx = 0.0f, my = 0.0f;
    int inside = 0;
    g_api->get_mouse_state(g_host, &mx, &my, &inside);
    if (inside && g_api->get_mouse_pressed(g_host))
    {
        yia_ui_click(&g_ui, g_root, mx, my);
    }
    yia_ui_draw(&g_ui, g_root);
}

YIA_PLUGIN_EXPORT const yia_plugin_desc_t* yia_plugin_query(uint32_t host_api_version)
{
    static yia_plugin_desc_t desc;
    if (host_api_version != YIA_PLUGIN_API_VERSION)
    {
        return NULL;
    }
    desc.api_version = YIA_PLUGIN_API_VERSION;
    desc.name = "ui_demo";
    desc.version = "1.0.0";
    desc.author = "yiamusic";
    desc.description = "yia_ui.h 节点/动画/点击示例";
    desc.priority = 200;
    desc.create = create;
    desc.destroy = destroy;
    desc.cbs.on_draw = on_draw;
    return &desc;
}
