#include "app/media_keys.h"
#include "utils/std.h"

#include "utils/logger.h"

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <SDL3/SDL_system.h>
#include <windows.h>

enum
{
    MEDIA_HOTKEY_PLAY_PAUSE = 1,
    MEDIA_HOTKEY_NEXT = 2,
    MEDIA_HOTKEY_PREV = 3,
    MEDIA_HOTKEY_STOP = 4
};

/* 消息钩子与主循环之间的交接：只允许写这个原子变量 */
static volatile LONG g_pending = MEDIA_KEY_NONE;

static bool SDLCALL media_key_message_hook(void* userdata, MSG* msg)
{
    (void)userdata;
    /* SDL3 语义：返回 true = 消息继续分发，false = 阻止后续处理。
       这里只旁路记录，永远放行（否则会吞掉 WM_CLOSE/鼠标/键盘）。 */
    if (msg != NULL && msg->message == WM_HOTKEY)
    {
        switch ((int)msg->wParam)
        {
        case MEDIA_HOTKEY_PLAY_PAUSE:
            InterlockedExchange(&g_pending, MEDIA_KEY_PLAY_PAUSE);
            break;
        case MEDIA_HOTKEY_NEXT:
            InterlockedExchange(&g_pending, MEDIA_KEY_NEXT);
            break;
        case MEDIA_HOTKEY_PREV:
            InterlockedExchange(&g_pending, MEDIA_KEY_PREV);
            break;
        case MEDIA_HOTKEY_STOP:
            InterlockedExchange(&g_pending, MEDIA_KEY_STOP);
            break;
        default:
            break;
        }
    }
    return true;
}

void media_keys_set_playing(int playing)
{
    (void)playing;
}

#else /* Linux：MPRIS（D-Bus） */

static int g_linux_playing;
static int g_linux_pending = MEDIA_KEY_NONE;

void media_keys_set_playing(int playing)
{
    g_linux_playing = playing;
}

#ifdef YIA_HAVE_DBUS
#include <dbus/dbus.h>

static DBusConnection* g_bus;

static const char* const k_mpris_xml =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\"\n"
    " \"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node>\n"
    "  <interface name=\"org.freedesktop.DBus.Introspectable\">\n"
    "    <method name=\"Introspect\"><arg direction=\"out\" type=\"s\"/></method>\n"
    "  </interface>\n"
    "  <interface name=\"org.freedesktop.DBus.Properties\">\n"
    "    <method name=\"Get\">\n"
    "      <arg direction=\"in\" type=\"s\"/><arg direction=\"in\" type=\"s\"/>\n"
    "      <arg direction=\"out\" type=\"v\"/>\n"
    "    </method>\n"
    "    <method name=\"GetAll\">\n"
    "      <arg direction=\"in\" type=\"s\"/><arg direction=\"out\" type=\"a{sv}\"/>\n"
    "    </method>\n"
    "    <method name=\"Set\">\n"
    "      <arg direction=\"in\" type=\"s\"/><arg direction=\"in\" type=\"s\"/>\n"
    "      <arg direction=\"in\" type=\"v\"/>\n"
    "    </method>\n"
    "  </interface>\n"
    "  <interface name=\"org.mpris.MediaPlayer2\">\n"
    "    <method name=\"Raise\"/><method name=\"Quit\"/>\n"
    "  </interface>\n"
    "  <interface name=\"org.mpris.MediaPlayer2.Player\">\n"
    "    <method name=\"Next\"/><method name=\"Previous\"/>\n"
    "    <method name=\"Pause\"/><method name=\"PlayPause\"/>\n"
    "    <method name=\"Stop\"/><method name=\"Play\"/>\n"
    "  </interface>\n"
    "</node>\n";

static void append_variant_string(DBusMessageIter* parent, const char* value)
{
    DBusMessageIter variant;
    dbus_message_iter_open_container(parent, DBUS_TYPE_VARIANT, "s", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &value);
    dbus_message_iter_close_container(parent, &variant);
}

static void append_variant_bool(DBusMessageIter* parent, dbus_bool_t value)
{
    DBusMessageIter variant;
    dbus_message_iter_open_container(parent, DBUS_TYPE_VARIANT, "b", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &value);
    dbus_message_iter_close_container(parent, &variant);
}

static void append_dict_string(DBusMessageIter* array, const char* key, const char* value)
{
    DBusMessageIter dict;
    dbus_message_iter_open_container(array, DBUS_TYPE_DICT_ENTRY, NULL, &dict);
    dbus_message_iter_append_basic(&dict, DBUS_TYPE_STRING, &key);
    append_variant_string(&dict, value);
    dbus_message_iter_close_container(array, &dict);
}

static void append_dict_bool(DBusMessageIter* array, const char* key, dbus_bool_t value)
{
    DBusMessageIter dict;
    dbus_message_iter_open_container(array, DBUS_TYPE_DICT_ENTRY, NULL, &dict);
    dbus_message_iter_append_basic(&dict, DBUS_TYPE_STRING, &key);
    append_variant_bool(&dict, value);
    dbus_message_iter_close_container(array, &dict);
}

static DBusMessage* mpris_properties_get(DBusMessage* msg)
{
    const char* interface = NULL;
    const char* property = NULL;
    if (!dbus_message_get_args(msg, NULL,
                               DBUS_TYPE_STRING, &interface,
                               DBUS_TYPE_STRING, &property,
                               DBUS_TYPE_INVALID))
    {
        return dbus_message_new_error(msg, DBUS_ERROR_INVALID_ARGS, "Get: 参数错误");
    }

    DBusMessage* reply = dbus_message_new_method_return(msg);
    DBusMessageIter iter;
    dbus_message_iter_init_append(reply, &iter);

    if (yia_strcmp(property, "PlaybackStatus") == 0)
    {
        append_variant_string(&iter, g_linux_playing ? "Playing" : "Paused");
    }
    else if (yia_strcmp(property, "CanControl") == 0 ||
             yia_strcmp(property, "CanGoNext") == 0 ||
             yia_strcmp(property, "CanGoPrevious") == 0 ||
             yia_strcmp(property, "CanPlay") == 0 ||
             yia_strcmp(property, "CanPause") == 0 ||
             yia_strcmp(property, "CanSeek") == 0)
    {
        append_variant_bool(&iter, TRUE);
    }
    else if (yia_strcmp(property, "CanQuit") == 0 || yia_strcmp(property, "CanRaise") == 0)
    {
        append_variant_bool(&iter, TRUE);
    }
    else if (yia_strcmp(property, "Identity") == 0)
    {
        append_variant_string(&iter, "yiamusic");
    }
    else if (yia_strcmp(property, "DesktopEntry") == 0)
    {
        append_variant_string(&iter, "yiamusic");
    }
    else
    {
        dbus_message_unref(reply);
        return dbus_message_new_error(msg, DBUS_ERROR_UNKNOWN_PROPERTY, "未知属性");
    }
    return reply;
}

static DBusMessage* mpris_properties_get_all(DBusMessage* msg)
{
    const char* interface = NULL;
    if (!dbus_message_get_args(msg, NULL, DBUS_TYPE_STRING, &interface, DBUS_TYPE_INVALID))
    {
        return dbus_message_new_error(msg, DBUS_ERROR_INVALID_ARGS, "GetAll: 参数错误");
    }

    DBusMessage* reply = dbus_message_new_method_return(msg);
    DBusMessageIter iter;
    DBusMessageIter array;
    dbus_message_iter_init_append(reply, &iter);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &array);

    if (yia_strcmp(interface, "org.mpris.MediaPlayer2.Player") == 0)
    {
        append_dict_string(&array, "PlaybackStatus", g_linux_playing ? "Playing" : "Paused");
        append_dict_bool(&array, "CanControl", TRUE);
        append_dict_bool(&array, "CanGoNext", TRUE);
        append_dict_bool(&array, "CanGoPrevious", TRUE);
        append_dict_bool(&array, "CanPlay", TRUE);
        append_dict_bool(&array, "CanPause", TRUE);
        append_dict_bool(&array, "CanSeek", TRUE);
    }
    else if (yia_strcmp(interface, "org.mpris.MediaPlayer2") == 0)
    {
        append_dict_string(&array, "Identity", "yiamusic");
        append_dict_string(&array, "DesktopEntry", "yiamusic");
        append_dict_bool(&array, "CanQuit", TRUE);
        append_dict_bool(&array, "CanRaise", TRUE);
    }
    dbus_message_iter_close_container(&iter, &array);
    return reply;
}

static DBusHandlerResult mpris_message(DBusConnection* connection, DBusMessage* msg, void* user_data)
{
    (void)user_data;
    DBusMessage* reply = NULL;

    if (dbus_message_is_method_call(msg, "org.freedesktop.DBus.Introspectable", "Introspect"))
    {
        LOG_INFO("media_keys: MPRIS 请求 -> %s", dbus_message_get_member(msg));
        reply = dbus_message_new_method_return(msg);
        const char* xml = k_mpris_xml;
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
    }
    else if (dbus_message_is_method_call(msg, "org.freedesktop.DBus.Properties", "Get"))
    {
        reply = mpris_properties_get(msg);
    }
    else if (dbus_message_is_method_call(msg, "org.freedesktop.DBus.Properties", "GetAll"))
    {
        reply = mpris_properties_get_all(msg);
    }
    else if (dbus_message_is_method_call(msg, "org.freedesktop.DBus.Properties", "Set"))
    {
        LOG_INFO("media_keys: MPRIS 请求 -> %s", dbus_message_get_member(msg));
        reply = dbus_message_new_method_return(msg);
    }
    else if (dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "PlayPause") ||
             dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Play") ||
             dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Pause"))
    {
        /* Player.Play/Pause 用同一动作近似（宿主按当前状态切换） */
        if (dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Play"))
        {
            if (!g_linux_playing)
            {
                g_linux_pending = MEDIA_KEY_PLAY_PAUSE;
            }
        }
        else if (dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Pause"))
        {
            if (g_linux_playing)
            {
                g_linux_pending = MEDIA_KEY_PLAY_PAUSE;
            }
        }
        else
        {
            g_linux_pending = MEDIA_KEY_PLAY_PAUSE;
        }
        LOG_INFO("media_keys: MPRIS 请求 -> %s", dbus_message_get_member(msg));
        reply = dbus_message_new_method_return(msg);
    }
    else if (dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Next"))
    {
        g_linux_pending = MEDIA_KEY_NEXT;
        LOG_INFO("media_keys: MPRIS 请求 -> %s", dbus_message_get_member(msg));
        reply = dbus_message_new_method_return(msg);
    }
    else if (dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Previous"))
    {
        g_linux_pending = MEDIA_KEY_PREV;
        LOG_INFO("media_keys: MPRIS 请求 -> %s", dbus_message_get_member(msg));
        reply = dbus_message_new_method_return(msg);
    }
    else if (dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Stop"))
    {
        g_linux_pending = MEDIA_KEY_STOP;
        LOG_INFO("media_keys: MPRIS 请求 -> %s", dbus_message_get_member(msg));
        reply = dbus_message_new_method_return(msg);
    }
    else if (dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2", "Raise") ||
             dbus_message_is_method_call(msg, "org.mpris.MediaPlayer2", "Quit"))
    {
        LOG_INFO("media_keys: MPRIS 请求 -> %s", dbus_message_get_member(msg));
        reply = dbus_message_new_method_return(msg);
    }

    if (reply != NULL)
    {
        dbus_connection_send(connection, reply, NULL);
        dbus_message_unref(reply);
    }
    return DBUS_HANDLER_RESULT_HANDLED;
}

static int mpris_init(void)
{
    DBusError error;
    dbus_error_init(&error);
    g_bus = dbus_bus_get(DBUS_BUS_SESSION, &error);
    if (g_bus == NULL)
    {
        LOG_WARN("media_keys: 无法连接会话 D-Bus（%s），MPRIS 未启用",
                 dbus_error_is_set(&error) ? error.message : "no session bus");
        dbus_error_free(&error);
        return 0;
    }
    dbus_connection_set_exit_on_disconnect(g_bus, FALSE);

    int request = dbus_bus_request_name(g_bus, "org.mpris.MediaPlayer2.yiamusic",
                                        DBUS_NAME_FLAG_DO_NOT_QUEUE, &error);
    if (dbus_error_is_set(&error))
    {
        LOG_WARN("media_keys: 请求 MPRIS 名称失败: %s", error.message);
        dbus_error_free(&error);
        return 0;
    }
    if (request != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER)
    {
        LOG_WARN("media_keys: MPRIS 名称已被其他实例占用");
        return 0;
    }

    static DBusObjectPathVTable vtable;
    YIA_ZERO(vtable);
    vtable.message_function = mpris_message;
    if (!dbus_connection_register_object_path(g_bus, "/org/mpris/MediaPlayer2", &vtable, NULL))
    {
        LOG_WARN("media_keys: 注册 MPRIS 对象路径失败");
        return 0;
    }
    LOG_INFO("media_keys: MPRIS 已注册（org.mpris.MediaPlayer2.yiamusic）");
    return 1;
}

static void mpris_shutdown(void)
{
    if (g_bus != NULL)
    {
        dbus_connection_unregister_object_path(g_bus, "/org/mpris/MediaPlayer2");
        dbus_connection_flush(g_bus);
        dbus_connection_unref(g_bus);
        g_bus = NULL;
    }
}

static int mpris_poll(void)
{
    if (g_bus == NULL)
    {
        return MEDIA_KEY_NONE;
    }
    dbus_connection_read_write_dispatch(g_bus, 0);
    if (!dbus_connection_get_is_connected(g_bus))
    {
        LOG_WARN("media_keys: D-Bus 连接已断开，MPRIS 停止");
        dbus_connection_unref(g_bus);
        g_bus = NULL;
        return MEDIA_KEY_NONE;
    }
    int key = g_linux_pending;
    g_linux_pending = MEDIA_KEY_NONE;
    return key;
}
#endif /* YIA_HAVE_DBUS */

#endif /* _WIN32 */

int media_keys_init(void)
{
#ifdef _WIN32
    SDL_SetWindowsMessageHook(media_key_message_hook, NULL);

    int registered = 0;
    registered += RegisterHotKey(NULL, MEDIA_HOTKEY_PLAY_PAUSE, 0, VK_MEDIA_PLAY_PAUSE) ? 1 : 0;
    registered += RegisterHotKey(NULL, MEDIA_HOTKEY_NEXT, 0, VK_MEDIA_NEXT_TRACK) ? 1 : 0;
    registered += RegisterHotKey(NULL, MEDIA_HOTKEY_PREV, 0, VK_MEDIA_PREV_TRACK) ? 1 : 0;
    registered += RegisterHotKey(NULL, MEDIA_HOTKEY_STOP, 0, VK_MEDIA_STOP) ? 1 : 0;

    LOG_INFO("media_keys: 已注册 %d/4 个全局媒体键", registered);
    return registered;
#elif defined(YIA_HAVE_DBUS)
    return mpris_init();
#else
    LOG_INFO("media_keys: 未编译 D-Bus 支持，Linux 媒体键不可用");
    return 0;
#endif
}

void media_keys_shutdown(void)
{
#ifdef _WIN32
    UnregisterHotKey(NULL, MEDIA_HOTKEY_PLAY_PAUSE);
    UnregisterHotKey(NULL, MEDIA_HOTKEY_NEXT);
    UnregisterHotKey(NULL, MEDIA_HOTKEY_PREV);
    UnregisterHotKey(NULL, MEDIA_HOTKEY_STOP);
    SDL_SetWindowsMessageHook(NULL, NULL);
#elif defined(YIA_HAVE_DBUS)
    mpris_shutdown();
#endif
}

int media_keys_poll(void)
{
#ifdef _WIN32
    return (int)InterlockedExchange(&g_pending, MEDIA_KEY_NONE);
#elif defined(YIA_HAVE_DBUS)
    return mpris_poll();
#else
    return MEDIA_KEY_NONE;
#endif
}
