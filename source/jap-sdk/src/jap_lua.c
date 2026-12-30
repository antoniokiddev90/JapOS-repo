#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <gui.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#define JAP_LUA_VERSION "1.5.0"
#define WINDOW_MT "jap.window"
#define WIDGET_MT "jap.widget"
#define CONN_MT "jap.connection"
#define MAX_TIMERS 64

struct jap_window {
    int id;
    int closed;
    int width;
    int height;
    int next_widget;
    int on_mouse;
    int on_key;
    int on_close;
    int on_focus;
    int on_drop;
    int on_event;
    char title[128];
};

struct jap_widget {
    int window_id;
    int id;
    int kind;
    int x;
    int y;
    int width;
    int height;
    gui_color_t color;
    int on_click;
    int on_change;
    int on_enter;
    char text[128];
};

struct jap_conn {
    int fd;
};

struct jap_timer {
    int id;
    int active;
    int repeat;
    long long interval_ms;
    long long next_ms;
    int fn;
};

static gui_t *g_gui;
static char g_app_name[64] = "jap-lua";
static int g_open_windows;
static int g_windows_created;
static int g_quit;
static struct jap_timer g_timers[MAX_TIMERS];
static int g_next_timer_id = 1;

static long long now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return 0;
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static gui_t *ensure_gui(lua_State *L) {
    if (!g_gui) {
        g_gui = gui_connect(g_app_name);
        if (!g_gui)
            luaL_error(L, "cannot connect to the JapOS desktop (is ui running?): %s",
                       strerror(errno));
    }
    return g_gui;
}

static int check_rc(lua_State *L, int rc, const char *what) {
    if (rc < 0) luaL_error(L, "%s failed: %s", what, strerror(errno));
    return rc;
}

static gui_color_t named_color(const char *name, int *found) {
    struct {
        const char *name;
        gui_color_t color;
    } table[] = {
        {"black", GUI_BLACK},       {"white", GUI_WHITE},
        {"red", GUI_RED},           {"green", GUI_GREEN},
        {"blue", GUI_BLUE},         {"yellow", GUI_YELLOW},
        {"orange", GUI_ORANGE},     {"purple", GUI_PURPLE},
        {"cyan", GUI_CYAN},         {"gray", GUI_GRAY},
        {"grey", GUI_GRAY},         {"light_gray", GUI_LIGHT_GRAY},
        {"dark_gray", GUI_DARK_GRAY}, {"transparent", GUI_TRANSPARENT},
    };
    *found = 0;
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        if (strcmp(name, table[i].name) == 0) {
            *found = 1;
            return table[i].color;
        }
    }
    if (name[0] == '#' && strlen(name) == 7) {
        unsigned int value = 0;
        for (int i = 1; i < 7; i++) {
            char c = name[i];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= (unsigned int)(c - '0');
            else if (c >= 'a' && c <= 'f') value |= (unsigned int)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= (unsigned int)(c - 'A' + 10);
            else return GUI_BLACK;
        }
        *found = 1;
        return GUI_RGB((value >> 16) & 255, (value >> 8) & 255, value & 255);
    }
    return GUI_BLACK;
}

static gui_color_t parse_color(lua_State *L, int index, gui_color_t fallback) {
    if (lua_isnoneornil(L, index)) return fallback;
    if (lua_isinteger(L, index)) return (gui_color_t)lua_tointeger(L, index);
    if (lua_isnumber(L, index)) return (gui_color_t)lua_tonumber(L, index);
    if (lua_type(L, index) == LUA_TSTRING) {
        int found;
        gui_color_t color = named_color(lua_tostring(L, index), &found);
        if (!found) luaL_argerror(L, index, "unknown color name");
        return color;
    }
    if (lua_istable(L, index)) {
        int parts[4] = {0, 0, 0, 255};
        const char *keys[4] = {"r", "g", "b", "a"};
        for (int i = 0; i < 4; i++) {
            lua_rawgeti(L, index, i + 1);
            if (lua_isnumber(L, -1)) parts[i] = (int)lua_tonumber(L, -1);
            lua_pop(L, 1);
            lua_getfield(L, index, keys[i]);
            if (lua_isnumber(L, -1)) parts[i] = (int)lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
        return GUI_RGBA(parts[0] & 255, parts[1] & 255, parts[2] & 255,
                        parts[3] & 255);
    }
    return (gui_color_t)luaL_argerror(L, index, "color expected");
}

static int opt_int_field(lua_State *L, int index, const char *name, int fallback) {
    int value = fallback;
    lua_getfield(L, index, name);
    if (lua_isnumber(L, -1)) value = (int)lua_tonumber(L, -1);
    lua_pop(L, 1);
    return value;
}

static const char *opt_str_field(lua_State *L, int index, const char *name,
                                 const char *fallback) {
    const char *value = fallback;
    lua_getfield(L, index, name);
    if (lua_type(L, -1) == LUA_TSTRING) value = lua_tostring(L, -1);
    lua_pop(L, 1);
    return value;
}

static int ref_field(lua_State *L, int index, const char *name) {
    lua_getfield(L, index, name);
    if (lua_isfunction(L, -1)) return luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pop(L, 1);
    return LUA_NOREF;
}

static void registry_set(lua_State *L, const char *table, lua_Integer key) {
    lua_getfield(L, LUA_REGISTRYINDEX, table);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, table);
    }
    lua_pushvalue(L, -2);
    lua_rawseti(L, -2, key);
    lua_pop(L, 2);
}

static void registry_clear(lua_State *L, const char *table, lua_Integer key) {
    lua_getfield(L, LUA_REGISTRYINDEX, table);
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        lua_rawseti(L, -2, key);
    }
    lua_pop(L, 1);
}

static int registry_get(lua_State *L, const char *table, lua_Integer key) {
    lua_getfield(L, LUA_REGISTRYINDEX, table);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_pushnil(L);
        return 0;
    }
    lua_rawgeti(L, -1, key);
    lua_remove(L, -2);
    return !lua_isnil(L, -1);
}

static lua_Integer widget_key(int window_id, int widget_id) {
    return (lua_Integer)window_id * 100000 + widget_id;
}

static struct jap_window *check_window(lua_State *L, int index) {
    struct jap_window *win =
        (struct jap_window *)luaL_checkudata(L, index, WINDOW_MT);
    return win;
}

static struct jap_window *open_window(lua_State *L, int index) {
    struct jap_window *win = check_window(L, index);
    if (win->closed) luaL_error(L, "window is closed");
    return win;
}

static struct jap_widget *check_widget(lua_State *L, int index) {
    return (struct jap_widget *)luaL_checkudata(L, index, WIDGET_MT);
}

static int l_color(lua_State *L) {
    if (lua_istable(L, 1) || lua_type(L, 1) == LUA_TSTRING) {
        lua_pushinteger(L, (lua_Integer)parse_color(L, 1, GUI_BLACK));
        return 1;
    }
    int r = (int)luaL_checkinteger(L, 1);
    int g = (int)luaL_checkinteger(L, 2);
    int b = (int)luaL_checkinteger(L, 3);
    int a = (int)luaL_optinteger(L, 4, 255);
    lua_pushinteger(L, (lua_Integer)GUI_RGBA(r & 255, g & 255, b & 255, a & 255));
    return 1;
}

static int l_app(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    snprintf(g_app_name, sizeof(g_app_name), "%s", name);
    return 0;
}

static int l_screen_size(lua_State *L) {
    int width = 0;
    int height = 0;
    check_rc(L, gui_screen_size(ensure_gui(L), &width, &height), "screen size");
    lua_pushinteger(L, width);
    lua_pushinteger(L, height);
    return 2;
}

static int l_notify(lua_State *L) {
    const char *title = luaL_checkstring(L, 1);
    const char *body = luaL_optstring(L, 2, "");
    int urgency = GUI_NOTIFY_NORMAL;
    if (lua_isinteger(L, 3)) {
        urgency = (int)lua_tointeger(L, 3);
    } else if (lua_type(L, 3) == LUA_TSTRING) {
        const char *name = lua_tostring(L, 3);
        if (strcmp(name, "low") == 0) urgency = GUI_NOTIFY_LOW;
        else if (strcmp(name, "critical") == 0) urgency = GUI_NOTIFY_CRITICAL;
        else if (strcmp(name, "normal") != 0)
            return luaL_argerror(L, 3, "urgency must be low, normal or critical");
    }
    check_rc(L, gui_notify(ensure_gui(L), title, body, urgency), "notify");
    return 0;
}

static int l_sleep(lua_State *L) {
    lua_Integer ms = luaL_checkinteger(L, 1);
    if (ms > 0) usleep((unsigned int)ms * 1000);
    return 0;
}

static int l_now_ms(lua_State *L) {
    lua_pushinteger(L, (lua_Integer)now_ms());
    return 1;
}

static int l_quit(lua_State *L) {
    (void)L;
    g_quit = 1;
    return 0;
}

static int window_close_internal(lua_State *L, struct jap_window *win) {
    if (win->closed) return 0;
    win->closed = 1;
    g_open_windows--;
    registry_clear(L, "jap.windows", win->id);
    if (g_gui) gui_destroy_window(g_gui, win->id);
    return 0;
}

static int l_window_close(lua_State *L) {
    return window_close_internal(L, check_window(L, 1));
}

static int l_window_gc(lua_State *L) {
    struct jap_window *win = check_window(L, 1);
    int refs[] = {win->on_mouse, win->on_key, win->on_close,
                  win->on_focus, win->on_drop, win->on_event};
    for (size_t i = 0; i < sizeof(refs) / sizeof(refs[0]); i++)
        if (refs[i] != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, refs[i]);
    if (!win->closed) window_close_internal(L, win);
    return 0;
}

static int l_window_tostring(lua_State *L) {
    struct jap_window *win = check_window(L, 1);
    lua_pushfstring(L, "jap.window(%s, %dx%d%s)", win->title, win->width,
                    win->height, win->closed ? ", closed" : "");
    return 1;
}

static int l_window_index(lua_State *L) {
    struct jap_window *win = check_window(L, 1);
    const char *key = luaL_checkstring(L, 2);
    if (strcmp(key, "width") == 0) lua_pushinteger(L, win->width);
    else if (strcmp(key, "height") == 0) lua_pushinteger(L, win->height);
    else if (strcmp(key, "title") == 0) lua_pushstring(L, win->title);
    else if (strcmp(key, "id") == 0) lua_pushinteger(L, win->id);
    else if (strcmp(key, "closed") == 0) lua_pushboolean(L, win->closed);
    else {
        luaL_getmetatable(L, WINDOW_MT);
        lua_getfield(L, -1, key);
        lua_remove(L, -2);
    }
    return 1;
}

static int l_window_newindex(lua_State *L) {
    struct jap_window *win = check_window(L, 1);
    const char *key = luaL_checkstring(L, 2);
    if (strcmp(key, "title") == 0) {
        const char *title = luaL_checkstring(L, 3);
        snprintf(win->title, sizeof(win->title), "%s", title);
        if (!win->closed)
            check_rc(L, gui_set_title(ensure_gui(L), win->id, win->title),
                     "set title");
        return 0;
    }
    return luaL_error(L, "jap.window field %s is read-only", key);
}

static int l_window(lua_State *L) {
    const char *title = "JapOS app";
    const char *icon = NULL;
    int width = 480;
    int height = 320;
    int on_mouse = LUA_NOREF;
    int on_key = LUA_NOREF;
    int on_close = LUA_NOREF;
    int on_focus = LUA_NOREF;
    int on_drop = LUA_NOREF;
    int on_event = LUA_NOREF;
    if (lua_istable(L, 1)) {
        title = opt_str_field(L, 1, "title", title);
        icon = opt_str_field(L, 1, "icon", NULL);
        width = opt_int_field(L, 1, "width", width);
        height = opt_int_field(L, 1, "height", height);
        on_mouse = ref_field(L, 1, "on_mouse");
        on_key = ref_field(L, 1, "on_key");
        on_close = ref_field(L, 1, "on_close");
        on_focus = ref_field(L, 1, "on_focus");
        on_drop = ref_field(L, 1, "on_drop");
        on_event = ref_field(L, 1, "on_event");
    } else {
        title = luaL_optstring(L, 1, title);
        width = (int)luaL_optinteger(L, 2, width);
        height = (int)luaL_optinteger(L, 3, height);
        icon = luaL_optstring(L, 4, NULL);
    }
    char title_copy[128];
    char icon_copy[64];
    snprintf(title_copy, sizeof(title_copy), "%s", title);
    if (icon) snprintf(icon_copy, sizeof(icon_copy), "%s", icon);
    gui_t *gui = ensure_gui(L);
    int id = gui_create_window(gui, title_copy, width, height,
                               icon ? icon_copy : g_app_name);
    if (id < 0) luaL_error(L, "cannot create window: %s", strerror(errno));
    struct jap_window *win =
        (struct jap_window *)lua_newuserdata(L, sizeof(*win));
    memset(win, 0, sizeof(*win));
    win->id = id;
    win->width = width;
    win->height = height;
    win->next_widget = 1;
    win->on_mouse = on_mouse;
    win->on_key = on_key;
    win->on_close = on_close;
    win->on_focus = on_focus;
    win->on_drop = on_drop;
    win->on_event = on_event;
    snprintf(win->title, sizeof(win->title), "%s", title_copy);
    luaL_getmetatable(L, WINDOW_MT);
    lua_setmetatable(L, -2);
    lua_pushvalue(L, -1);
    registry_set(L, "jap.windows", id);
    g_open_windows++;
    g_windows_created++;
    return 1;
}

static int l_win_clear(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    gui_color_t color = parse_color(L, 2, GUI_WHITE);
    check_rc(L, gui_clear(ensure_gui(L), win->id, color), "clear");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_rect(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int x = (int)luaL_checkinteger(L, 2);
    int y = (int)luaL_checkinteger(L, 3);
    int w = (int)luaL_checkinteger(L, 4);
    int h = (int)luaL_checkinteger(L, 5);
    gui_color_t color = parse_color(L, 6, GUI_BLACK);
    check_rc(L, gui_fill_rect(ensure_gui(L), win->id, x, y, w, h, color), "rect");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_round_rect(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int x = (int)luaL_checkinteger(L, 2);
    int y = (int)luaL_checkinteger(L, 3);
    int w = (int)luaL_checkinteger(L, 4);
    int h = (int)luaL_checkinteger(L, 5);
    int radius = (int)luaL_optinteger(L, 6, 8);
    gui_color_t fill = parse_color(L, 7, GUI_WHITE);
    gui_color_t border = parse_color(L, 8, fill);
    check_rc(L, gui_round_rect(ensure_gui(L), win->id, x, y, w, h, radius, fill,
                               border),
             "round_rect");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_line(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int x1 = (int)luaL_checkinteger(L, 2);
    int y1 = (int)luaL_checkinteger(L, 3);
    int x2 = (int)luaL_checkinteger(L, 4);
    int y2 = (int)luaL_checkinteger(L, 5);
    gui_color_t color = parse_color(L, 6, GUI_BLACK);
    check_rc(L, gui_line(ensure_gui(L), win->id, x1, y1, x2, y2, color), "line");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_circle(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int cx = (int)luaL_checkinteger(L, 2);
    int cy = (int)luaL_checkinteger(L, 3);
    int radius = (int)luaL_checkinteger(L, 4);
    gui_color_t color = parse_color(L, 5, GUI_BLACK);
    int filled = lua_isnoneornil(L, 6) ? 1 : lua_toboolean(L, 6);
    check_rc(L, gui_circle(ensure_gui(L), win->id, cx, cy, radius, filled, color),
             "circle");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_text(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int x = (int)luaL_checkinteger(L, 2);
    int y = (int)luaL_checkinteger(L, 3);
    const char *text = luaL_checkstring(L, 4);
    gui_color_t color = parse_color(L, 5, GUI_BLACK);
    int scale = (int)luaL_optinteger(L, 6, 1);
    if (scale < 1) scale = 1;
    check_rc(L, gui_text(ensure_gui(L), win->id, x, y, scale, color, text),
             "text");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_image(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    const char *path = luaL_checkstring(L, 2);
    int x = (int)luaL_optinteger(L, 3, 0);
    int y = (int)luaL_optinteger(L, 4, 0);
    int w = (int)luaL_optinteger(L, 5, win->width);
    int h = (int)luaL_optinteger(L, 6, win->height);
    check_rc(L, gui_draw_image_file(ensure_gui(L), win->id, path, x, y, w, h),
             "image");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_present(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    check_rc(L, gui_present(ensure_gui(L), win->id), "present");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_set_title(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    const char *title = luaL_checkstring(L, 2);
    snprintf(win->title, sizeof(win->title), "%s", title);
    check_rc(L, gui_set_title(ensure_gui(L), win->id, win->title), "set title");
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_size(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int width = win->width;
    int height = win->height;
    gui_window_size(ensure_gui(L), win->id, &width, &height);
    win->width = width;
    win->height = height;
    lua_pushinteger(L, width);
    lua_pushinteger(L, height);
    return 2;
}

static int set_handler(lua_State *L, int *slot) {
    if (!lua_isfunction(L, 2) && !lua_isnil(L, 2))
        return luaL_argerror(L, 2, "function expected");
    if (*slot != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, *slot);
    *slot = LUA_NOREF;
    if (lua_isfunction(L, 2)) {
        lua_pushvalue(L, 2);
        *slot = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    lua_pushvalue(L, 1);
    return 1;
}

static int l_win_on_mouse(lua_State *L) {
    return set_handler(L, &check_window(L, 1)->on_mouse);
}
static int l_win_on_key(lua_State *L) {
    return set_handler(L, &check_window(L, 1)->on_key);
}
static int l_win_on_close(lua_State *L) {
    return set_handler(L, &check_window(L, 1)->on_close);
}
static int l_win_on_focus(lua_State *L) {
    return set_handler(L, &check_window(L, 1)->on_focus);
}
static int l_win_on_drop(lua_State *L) {
    return set_handler(L, &check_window(L, 1)->on_drop);
}
static int l_win_on_event(lua_State *L) {
    return set_handler(L, &check_window(L, 1)->on_event);
}

static int l_win_drag_text(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    const char *text = luaL_checkstring(L, 2);
    int action = GUI_DRAG_COPY;
    if (lua_type(L, 3) == LUA_TSTRING && strcmp(lua_tostring(L, 3), "move") == 0)
        action = GUI_DRAG_MOVE;
    check_rc(L, gui_drag_start_text(ensure_gui(L), win->id, text, action),
             "drag text");
    return 0;
}

static char *join_paths(lua_State *L, int index) {
    luaL_Buffer buffer;
    luaL_buffinit(L, &buffer);
    if (lua_type(L, index) == LUA_TSTRING) {
        luaL_addstring(&buffer, lua_tostring(L, index));
    } else if (lua_istable(L, index)) {
        lua_Unsigned count = lua_rawlen(L, index);
        for (lua_Unsigned i = 1; i <= count; i++) {
            lua_rawgeti(L, index, (lua_Integer)i);
            const char *path = luaL_checkstring(L, -1);
            if (i > 1) luaL_addchar(&buffer, '\n');
            luaL_addstring(&buffer, path);
            lua_pop(L, 1);
        }
    } else {
        luaL_argerror(L, index, "string or table of paths expected");
    }
    luaL_pushresult(&buffer);
    return (char *)lua_tostring(L, -1);
}

static int l_win_drag_files(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    char *paths = join_paths(L, 2);
    int action = GUI_DRAG_COPY;
    if (lua_type(L, 3) == LUA_TSTRING && strcmp(lua_tostring(L, 3), "move") == 0)
        action = GUI_DRAG_MOVE;
    check_rc(L, gui_drag_start_files(ensure_gui(L), win->id, paths, action),
             "drag files");
    lua_pop(L, 1);
    return 0;
}

static int l_widget_gc(lua_State *L) {
    struct jap_widget *widget = check_widget(L, 1);
    int refs[] = {widget->on_click, widget->on_change, widget->on_enter};
    for (size_t i = 0; i < sizeof(refs) / sizeof(refs[0]); i++)
        if (refs[i] != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, refs[i]);
    return 0;
}

static int l_widget_tostring(lua_State *L) {
    struct jap_widget *widget = check_widget(L, 1);
    const char *kind = widget->kind == 1 ? "button"
                       : widget->kind == 2 ? "textbox" : "label";
    lua_pushfstring(L, "jap.%s(%s)", kind, widget->text);
    return 1;
}

static int l_widget_index(lua_State *L) {
    struct jap_widget *widget = check_widget(L, 1);
    const char *key = luaL_checkstring(L, 2);
    if (strcmp(key, "text") == 0 || strcmp(key, "label") == 0)
        lua_pushstring(L, widget->text);
    else if (strcmp(key, "x") == 0) lua_pushinteger(L, widget->x);
    else if (strcmp(key, "y") == 0) lua_pushinteger(L, widget->y);
    else if (strcmp(key, "width") == 0) lua_pushinteger(L, widget->width);
    else if (strcmp(key, "height") == 0) lua_pushinteger(L, widget->height);
    else if (strcmp(key, "id") == 0) lua_pushinteger(L, widget->id);
    else {
        luaL_getmetatable(L, WIDGET_MT);
        lua_getfield(L, -1, key);
        lua_remove(L, -2);
    }
    return 1;
}

static int widget_redraw(lua_State *L, struct jap_widget *widget) {
    gui_t *gui = ensure_gui(L);
    int rc = 0;
    if (widget->kind == 1)
        rc = gui_button(gui, widget->window_id, widget->id, widget->x, widget->y,
                        widget->width, widget->height, widget->text);
    else if (widget->kind == 2)
        rc = gui_textbox(gui, widget->window_id, widget->id, widget->x, widget->y,
                         widget->width, widget->height, widget->text);
    else
        rc = gui_label(gui, widget->window_id, widget->id, widget->x, widget->y,
                       widget->color, widget->text);
    check_rc(L, rc, "widget");
    gui_present(gui, widget->window_id);
    return 0;
}

static int l_widget_set_text(lua_State *L) {
    struct jap_widget *widget = check_widget(L, 1);
    const char *text = luaL_checkstring(L, 2);
    snprintf(widget->text, sizeof(widget->text), "%s", text);
    widget_redraw(L, widget);
    lua_pushvalue(L, 1);
    return 1;
}

static int l_widget_get_text(lua_State *L) {
    lua_pushstring(L, check_widget(L, 1)->text);
    return 1;
}

static int l_widget_remove(lua_State *L) {
    struct jap_widget *widget = check_widget(L, 1);
    check_rc(L, gui_widget_remove(ensure_gui(L), widget->window_id, widget->id),
             "remove widget");
    registry_clear(L, "jap.widgets", widget_key(widget->window_id, widget->id));
    gui_present(ensure_gui(L), widget->window_id);
    return 0;
}

static int l_widget_on_click(lua_State *L) {
    struct jap_widget *widget = check_widget(L, 1);
    if (!lua_isfunction(L, 2)) return luaL_argerror(L, 2, "function expected");
    if (widget->on_click != LUA_NOREF)
        luaL_unref(L, LUA_REGISTRYINDEX, widget->on_click);
    lua_pushvalue(L, 2);
    widget->on_click = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushvalue(L, 1);
    return 1;
}

static struct jap_widget *new_widget(lua_State *L, struct jap_window *win,
                                     int kind) {
    struct jap_widget *widget =
        (struct jap_widget *)lua_newuserdata(L, sizeof(*widget));
    memset(widget, 0, sizeof(*widget));
    widget->window_id = win->id;
    widget->id = win->next_widget++;
    widget->kind = kind;
    widget->color = GUI_BLACK;
    widget->on_click = LUA_NOREF;
    widget->on_change = LUA_NOREF;
    widget->on_enter = LUA_NOREF;
    luaL_getmetatable(L, WIDGET_MT);
    lua_setmetatable(L, -2);
    lua_pushvalue(L, -1);
    registry_set(L, "jap.widgets", widget_key(widget->window_id, widget->id));
    return widget;
}

static int l_win_button(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int x = 16, y = 16, w = 140, h = 36;
    const char *label = "Button";
    int on_click = LUA_NOREF;
    if (lua_istable(L, 2)) {
        x = opt_int_field(L, 2, "x", x);
        y = opt_int_field(L, 2, "y", y);
        w = opt_int_field(L, 2, "width", opt_int_field(L, 2, "w", w));
        h = opt_int_field(L, 2, "height", opt_int_field(L, 2, "h", h));
        label = opt_str_field(L, 2, "label", opt_str_field(L, 2, "text", label));
        on_click = ref_field(L, 2, "on_click");
        if (on_click == LUA_NOREF) on_click = ref_field(L, 2, "on_press");
    } else {
        x = (int)luaL_checkinteger(L, 2);
        y = (int)luaL_checkinteger(L, 3);
        w = (int)luaL_checkinteger(L, 4);
        h = (int)luaL_checkinteger(L, 5);
        label = luaL_checkstring(L, 6);
        if (lua_isfunction(L, 7)) {
            lua_pushvalue(L, 7);
            on_click = luaL_ref(L, LUA_REGISTRYINDEX);
        }
    }
    char label_copy[128];
    snprintf(label_copy, sizeof(label_copy), "%s", label);
    struct jap_widget *widget = new_widget(L, win, 1);
    widget->x = x;
    widget->y = y;
    widget->width = w;
    widget->height = h;
    widget->on_click = on_click;
    snprintf(widget->text, sizeof(widget->text), "%s", label_copy);
    widget_redraw(L, widget);
    return 1;
}

static int l_win_textbox(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int x = 16, y = 16, w = 240, h = 36;
    const char *initial = "";
    int on_change = LUA_NOREF;
    int on_enter = LUA_NOREF;
    if (lua_istable(L, 2)) {
        x = opt_int_field(L, 2, "x", x);
        y = opt_int_field(L, 2, "y", y);
        w = opt_int_field(L, 2, "width", opt_int_field(L, 2, "w", w));
        h = opt_int_field(L, 2, "height", opt_int_field(L, 2, "h", h));
        initial = opt_str_field(L, 2, "text", opt_str_field(L, 2, "initial", ""));
        on_change = ref_field(L, 2, "on_change");
        on_enter = ref_field(L, 2, "on_enter");
    } else {
        x = (int)luaL_checkinteger(L, 2);
        y = (int)luaL_checkinteger(L, 3);
        w = (int)luaL_checkinteger(L, 4);
        h = (int)luaL_checkinteger(L, 5);
        initial = luaL_optstring(L, 6, "");
        if (lua_isfunction(L, 7)) {
            lua_pushvalue(L, 7);
            on_enter = luaL_ref(L, LUA_REGISTRYINDEX);
        }
    }
    char initial_copy[128];
    snprintf(initial_copy, sizeof(initial_copy), "%s", initial);
    struct jap_widget *widget = new_widget(L, win, 2);
    widget->x = x;
    widget->y = y;
    widget->width = w;
    widget->height = h;
    widget->on_change = on_change;
    widget->on_enter = on_enter;
    snprintf(widget->text, sizeof(widget->text), "%s", initial_copy);
    widget_redraw(L, widget);
    return 1;
}

static int l_win_label(lua_State *L) {
    struct jap_window *win = open_window(L, 1);
    int x = 16, y = 16;
    const char *text = "";
    gui_color_t color = GUI_BLACK;
    if (lua_istable(L, 2)) {
        x = opt_int_field(L, 2, "x", x);
        y = opt_int_field(L, 2, "y", y);
        text = opt_str_field(L, 2, "text", "");
        lua_getfield(L, 2, "color");
        color = parse_color(L, -1, GUI_BLACK);
        lua_pop(L, 1);
    } else {
        x = (int)luaL_checkinteger(L, 2);
        y = (int)luaL_checkinteger(L, 3);
        text = luaL_checkstring(L, 4);
        color = parse_color(L, 5, GUI_BLACK);
    }
    char text_copy[128];
    snprintf(text_copy, sizeof(text_copy), "%s", text);
    struct jap_widget *widget = new_widget(L, win, 3);
    widget->x = x;
    widget->y = y;
    widget->width = gui_text_width(text_copy, 1);
    widget->height = gui_text_height(1);
    widget->color = color;
    snprintf(widget->text, sizeof(widget->text), "%s", text_copy);
    widget_redraw(L, widget);
    return 1;
}

static const char *event_name(int type) {
    switch (type) {
    case GUI_EV_MOUSE: return "mouse";
    case GUI_EV_KEY: return "key";
    case GUI_EV_BUTTON: return "button";
    case GUI_EV_TEXT: return "text";
    case GUI_EV_TEXT_ENTER: return "text_enter";
    case GUI_EV_CLOSE: return "close";
    case GUI_EV_FOCUS: return "focus";
    case GUI_EV_DISCONNECTED: return "disconnected";
    case GUI_EV_DROP: return "drop";
    case GUI_EV_DRAG_DONE: return "drag_done";
    default: return "none";
    }
}

static void push_event_table(lua_State *L, const struct gui_event *event) {
    lua_newtable(L);
    lua_pushstring(L, event_name(event->type));
    lua_setfield(L, -2, "type");
    lua_pushinteger(L, event->type);
    lua_setfield(L, -2, "code");
    lua_pushinteger(L, event->window);
    lua_setfield(L, -2, "window_id");
    lua_pushinteger(L, event->x);
    lua_setfield(L, -2, "x");
    lua_pushinteger(L, event->y);
    lua_setfield(L, -2, "y");
    lua_pushinteger(L, event->buttons);
    lua_setfield(L, -2, "buttons");
    lua_pushinteger(L, event->wheel);
    lua_setfield(L, -2, "wheel");
    const char *kind = "move";
    if (event->type == GUI_EV_MOUSE) {
        if (event->kind == GUI_MOUSE_DOWN) kind = "down";
        else if (event->kind == GUI_MOUSE_UP) kind = "up";
    } else if (event->type == GUI_EV_KEY) {
        kind = event->kind ? "down" : "up";
    } else if (event->type == GUI_EV_FOCUS) {
        kind = event->kind ? "in" : "out";
    }
    lua_pushstring(L, kind);
    lua_setfield(L, -2, "kind");
    lua_pushboolean(L, event->type == GUI_EV_FOCUS && event->kind);
    lua_setfield(L, -2, "focused");
    lua_pushinteger(L, event->key);
    lua_setfield(L, -2, "key");
    if (event->key >= 32 && event->key < 127) {
        char ch[2] = {(char)event->key, 0};
        lua_pushstring(L, ch);
    } else {
        lua_pushnil(L);
    }
    lua_setfield(L, -2, "char");
    lua_pushstring(L, event->text);
    lua_setfield(L, -2, "text");
    lua_pushinteger(L, event->widget);
    lua_setfield(L, -2, "widget_id");
    if (event->type == GUI_EV_DROP) {
        lua_pushstring(L, event->drop_format == GUI_CLIPBOARD_FILES ? "files"
                                                                    : "text");
        lua_setfield(L, -2, "drop_format");
        lua_pushstring(L, event->drop_action == GUI_DRAG_MOVE ? "move" : "copy");
        lua_setfield(L, -2, "drop_action");
        if (event->drop_data && event->drop_size > 0)
            lua_pushlstring(L, event->drop_data, (size_t)event->drop_size);
        else
            lua_pushstring(L, "");
        lua_setfield(L, -2, "data");
    }
}

static void call_ref(lua_State *L, int ref, int nargs) {
    if (ref == LUA_NOREF) {
        lua_pop(L, nargs);
        return;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_insert(L, -(nargs + 1));
    if (lua_pcall(L, nargs, 0, 0) != LUA_OK) lua_error(L);
}

static void dispatch_event(lua_State *L, const struct gui_event *event) {
    int have_window = registry_get(L, "jap.windows", event->window);
    struct jap_window *win = NULL;
    if (have_window && lua_isuserdata(L, -1))
        win = (struct jap_window *)lua_touserdata(L, -1);
    if (!win) {
        lua_pop(L, 1);
        return;
    }
    int window_index = lua_gettop(L);
    if (event->type == GUI_EV_BUTTON || event->type == GUI_EV_TEXT ||
        event->type == GUI_EV_TEXT_ENTER) {
        int have_widget = registry_get(
            L, "jap.widgets", widget_key(event->window, event->widget));
        if (have_widget && lua_isuserdata(L, -1)) {
            struct jap_widget *widget =
                (struct jap_widget *)lua_touserdata(L, -1);
            if (event->type != GUI_EV_BUTTON)
                snprintf(widget->text, sizeof(widget->text), "%s", event->text);
            int ref = event->type == GUI_EV_BUTTON ? widget->on_click
                      : event->type == GUI_EV_TEXT ? widget->on_change
                                                   : widget->on_enter;
            if (ref != LUA_NOREF) {
                lua_pushvalue(L, -1);
                push_event_table(L, event);
                lua_pushvalue(L, window_index);
                lua_setfield(L, -2, "window");
                call_ref(L, ref, 2);
            }
        }
        lua_pop(L, 1);
    }
    int ref = LUA_NOREF;
    if (event->type == GUI_EV_MOUSE) ref = win->on_mouse;
    else if (event->type == GUI_EV_KEY) ref = win->on_key;
    else if (event->type == GUI_EV_CLOSE) ref = win->on_close;
    else if (event->type == GUI_EV_FOCUS) ref = win->on_focus;
    else if (event->type == GUI_EV_DROP) ref = win->on_drop;
    if (ref != LUA_NOREF) {
        push_event_table(L, event);
        lua_pushvalue(L, window_index);
        lua_setfield(L, -2, "window");
        call_ref(L, ref, 1);
    }
    if (win->on_event != LUA_NOREF) {
        push_event_table(L, event);
        lua_pushvalue(L, window_index);
        lua_setfield(L, -2, "window");
        call_ref(L, win->on_event, 1);
    }
    if (event->type == GUI_EV_CLOSE && !win->closed)
        window_close_internal(L, win);
    lua_pop(L, 1);
}

static int add_timer(lua_State *L, int repeat) {
    lua_Integer ms = luaL_checkinteger(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (ms < 1) ms = 1;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!g_timers[i].active) {
            lua_pushvalue(L, 2);
            g_timers[i].fn = luaL_ref(L, LUA_REGISTRYINDEX);
            g_timers[i].id = g_next_timer_id++;
            g_timers[i].active = 1;
            g_timers[i].repeat = repeat;
            g_timers[i].interval_ms = ms;
            g_timers[i].next_ms = now_ms() + ms;
            lua_pushinteger(L, g_timers[i].id);
            return 1;
        }
    }
    return luaL_error(L, "too many timers");
}

static int l_every(lua_State *L) { return add_timer(L, 1); }
static int l_after(lua_State *L) { return add_timer(L, 0); }

static int l_cancel_timer(lua_State *L) {
    int id = (int)luaL_checkinteger(L, 1);
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (g_timers[i].active && g_timers[i].id == id) {
            luaL_unref(L, LUA_REGISTRYINDEX, g_timers[i].fn);
            g_timers[i].active = 0;
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

static long long next_timer_wait(void) {
    long long best = -1;
    long long now = now_ms();
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (g_timers[i].active) {
            long long wait = g_timers[i].next_ms - now;
            if (wait < 0) wait = 0;
            if (best < 0 || wait < best) best = wait;
        }
    }
    return best;
}

static void fire_timers(lua_State *L) {
    long long now = now_ms();
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (g_timers[i].active && g_timers[i].next_ms <= now) {
            int ref = g_timers[i].fn;
            if (g_timers[i].repeat) {
                g_timers[i].next_ms = now + g_timers[i].interval_ms;
            } else {
                g_timers[i].active = 0;
            }
            lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
            if (!g_timers[i].repeat) luaL_unref(L, LUA_REGISTRYINDEX, ref);
            if (lua_pcall(L, 0, 0, 0) != LUA_OK) lua_error(L);
            now = now_ms();
        }
    }
}

static int pump_once(lua_State *L, int timeout_ms) {
    fire_timers(L);
    if (!g_gui) {
        if (timeout_ms > 0) usleep((unsigned int)timeout_ms * 1000);
        fire_timers(L);
        return 0;
    }
    struct gui_event event;
    int rc = gui_poll_event(g_gui, &event, timeout_ms);
    if (rc < 0) {
        if (event.type == GUI_EV_DISCONNECTED) {
            g_quit = 1;
            return -1;
        }
        luaL_error(L, "event loop failed: %s", strerror(errno));
    }
    if (rc > 0 && event.type != GUI_EV_NONE) {
        dispatch_event(L, &event);
        fire_timers(L);
        return 1;
    }
    fire_timers(L);
    return 0;
}

static int l_poll(lua_State *L) {
    int timeout = (int)luaL_optinteger(L, 1, 0);
    long long wait = next_timer_wait();
    if (wait >= 0 && (timeout < 0 || wait < timeout)) timeout = (int)wait;
    lua_pushboolean(L, pump_once(L, timeout) > 0);
    return 1;
}

static int l_run(lua_State *L) {
    g_quit = 0;
    while (!g_quit && (g_open_windows > 0 ||
                        (g_windows_created == 0 && next_timer_wait() >= 0))) {
        long long wait = next_timer_wait();
        int timeout = wait < 0 ? -1 : (int)wait;
        if (pump_once(L, timeout) < 0) break;
    }
    return 0;
}

static int l_clip_get_text(lua_State *L) {
    char *text = gui_clipboard_get_text(ensure_gui(L));
    if (!text) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushstring(L, text);
    free(text);
    return 1;
}

static int l_clip_set_text(lua_State *L) {
    const char *text = luaL_checkstring(L, 1);
    check_rc(L, gui_clipboard_set_text(ensure_gui(L), text), "clipboard set text");
    return 0;
}

static int push_path_list(lua_State *L, const char *paths) {
    lua_newtable(L);
    int index = 1;
    const char *start = paths;
    while (*start) {
        const char *end = strchr(start, '\n');
        size_t length = end ? (size_t)(end - start) : strlen(start);
        while (length && start[length - 1] == '\r') length--;
        if (length) {
            lua_pushlstring(L, start, length);
            lua_rawseti(L, -2, index++);
        }
        if (!end) break;
        start = end + 1;
    }
    return 1;
}

static int l_clip_get_files(lua_State *L) {
    char *paths = gui_clipboard_get_files(ensure_gui(L));
    if (!paths) {
        lua_newtable(L);
        return 1;
    }
    push_path_list(L, paths);
    free(paths);
    return 1;
}

static int l_clip_set_files(lua_State *L) {
    char *paths = join_paths(L, 1);
    check_rc(L, gui_clipboard_set_files(ensure_gui(L), paths),
             "clipboard set files");
    lua_pop(L, 1);
    return 0;
}

static int l_fs_read(lua_State *L) {
    const char *path = luaL_checkstring(L, 1);
    FILE *file = fopen(path, "rb");
    if (!file) {
        lua_pushnil(L);
        lua_pushstring(L, strerror(errno));
        return 2;
    }
    luaL_Buffer buffer;
    luaL_buffinit(L, &buffer);
    char chunk[4096];
    size_t got;
    while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0)
        luaL_addlstring(&buffer, chunk, got);
    int failed = ferror(file);
    fclose(file);
    if (failed) {
        lua_pushnil(L);
        lua_pushstring(L, "read failed");
        return 2;
    }
    luaL_pushresult(&buffer);
    return 1;
}

static int l_fs_write(lua_State *L) {
    const char *path = luaL_checkstring(L, 1);
    size_t length;
    const char *data = luaL_checklstring(L, 2, &length);
    const char *mode = luaL_optstring(L, 3, "w");
    FILE *file = fopen(path, strcmp(mode, "a") == 0 ? "ab" : "wb");
    if (!file) {
        lua_pushnil(L);
        lua_pushstring(L, strerror(errno));
        return 2;
    }
    int ok = fwrite(data, 1, length, file) == length;
    if (fclose(file) != 0) ok = 0;
    if (!ok) {
        lua_pushnil(L);
        lua_pushstring(L, "write failed");
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int l_fs_list(lua_State *L) {
    const char *path = luaL_optstring(L, 1, ".");
    DIR *dir = opendir(path);
    if (!dir) {
        lua_pushnil(L);
        lua_pushstring(L, strerror(errno));
        return 2;
    }
    lua_newtable(L);
    int index = 1;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        lua_pushstring(L, entry->d_name);
        lua_rawseti(L, -2, index++);
    }
    closedir(dir);
    return 1;
}

static int l_fs_exists(lua_State *L) {
    struct stat st;
    lua_pushboolean(L, stat(luaL_checkstring(L, 1), &st) == 0);
    return 1;
}

static int l_fs_is_dir(lua_State *L) {
    struct stat st;
    lua_pushboolean(L, stat(luaL_checkstring(L, 1), &st) == 0 && S_ISDIR(st.st_mode));
    return 1;
}

static int l_fs_mkdir(lua_State *L) {
    if (mkdir(luaL_checkstring(L, 1), 0755) < 0 && errno != EEXIST) {
        lua_pushnil(L);
        lua_pushstring(L, strerror(errno));
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int l_pkg_list(lua_State *L) {
    const char *dir_path = "/var/lib/pkg/installed";
    DIR *dir = opendir(dir_path);
    lua_newtable(L);
    if (!dir) return 1;
    int index = 1;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        size_t length = strlen(entry->d_name);
        if (length <= 3 || strcmp(entry->d_name + length - 3, ".db") != 0)
            continue;
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", dir_path, entry->d_name);
        FILE *file = fopen(path, "r");
        if (!file) continue;
        lua_newtable(L);
        char fallback[256];
        snprintf(fallback, sizeof(fallback), "%.*s", (int)(length - 3),
                 entry->d_name);
        lua_pushstring(L, fallback);
        lua_setfield(L, -2, "name");
        char line[1024];
        while (fgets(line, sizeof(line), file)) {
            size_t line_length = strlen(line);
            while (line_length &&
                   (line[line_length - 1] == '\n' || line[line_length - 1] == '\r'))
                line[--line_length] = 0;
            const char *keys[] = {"name=", "version=", "description=", "depends="};
            const char *fields[] = {"name", "version", "description", "depends"};
            for (int i = 0; i < 4; i++) {
                size_t key_length = strlen(keys[i]);
                if (strncmp(line, keys[i], key_length) == 0) {
                    lua_pushstring(L, line + key_length);
                    lua_setfield(L, -2, fields[i]);
                }
            }
        }
        fclose(file);
        lua_rawseti(L, -2, index++);
    }
    closedir(dir);
    return 1;
}

static int l_pkg_installed(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    char path[512];
    snprintf(path, sizeof(path), "/var/lib/pkg/installed/%s.db", name);
    struct stat st;
    lua_pushboolean(L, stat(path, &st) == 0);
    return 1;
}

static int tcp_connect_fd(const char *host, int port, char *error, size_t size) {
    struct addrinfo hints;
    struct addrinfo *result = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char service[16];
    snprintf(service, sizeof(service), "%d", port);
    int rc = getaddrinfo(host, service, &hints, &result);
    if (rc != 0 || !result) {
        snprintf(error, size, "cannot resolve %s", host);
        if (result) freeaddrinfo(result);
        return -1;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        snprintf(error, size, "%s", strerror(errno));
        freeaddrinfo(result);
        return -1;
    }
    struct timeval timeout;
    timeout.tv_sec = 10;
    timeout.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    if (connect(fd, result->ai_addr, result->ai_addrlen) < 0) {
        snprintf(error, size, "%s", strerror(errno));
        close(fd);
        freeaddrinfo(result);
        return -1;
    }
    freeaddrinfo(result);
    return fd;
}

static int l_conn_gc(lua_State *L) {
    struct jap_conn *conn = (struct jap_conn *)luaL_checkudata(L, 1, CONN_MT);
    if (conn->fd >= 0) close(conn->fd);
    conn->fd = -1;
    return 0;
}

static struct jap_conn *check_conn(lua_State *L) {
    struct jap_conn *conn = (struct jap_conn *)luaL_checkudata(L, 1, CONN_MT);
    if (conn->fd < 0) luaL_error(L, "connection is closed");
    return conn;
}

static int l_conn_send(lua_State *L) {
    struct jap_conn *conn = check_conn(L);
    size_t length;
    const char *data = luaL_checklstring(L, 2, &length);
    size_t sent = 0;
    while (sent < length) {
        ssize_t rc = send(conn->fd, data + sent, length - sent, 0);
        if (rc <= 0) {
            lua_pushnil(L);
            lua_pushstring(L, strerror(errno));
            return 2;
        }
        sent += (size_t)rc;
    }
    lua_pushinteger(L, (lua_Integer)sent);
    return 1;
}

static int l_conn_recv(lua_State *L) {
    struct jap_conn *conn = check_conn(L);
    int max = (int)luaL_optinteger(L, 2, 4096);
    if (max < 1) max = 1;
    if (max > 65536) max = 65536;
    char *buffer = (char *)malloc((size_t)max);
    if (!buffer) return luaL_error(L, "out of memory");
    ssize_t rc = recv(conn->fd, buffer, (size_t)max, 0);
    if (rc < 0) {
        free(buffer);
        lua_pushnil(L);
        lua_pushstring(L, strerror(errno));
        return 2;
    }
    if (rc == 0) {
        free(buffer);
        lua_pushnil(L);
        lua_pushstring(L, "closed");
        return 2;
    }
    lua_pushlstring(L, buffer, (size_t)rc);
    free(buffer);
    return 1;
}

static int l_conn_close(lua_State *L) {
    struct jap_conn *conn = (struct jap_conn *)luaL_checkudata(L, 1, CONN_MT);
    if (conn->fd >= 0) close(conn->fd);
    conn->fd = -1;
    return 0;
}

static int l_net_tcp_connect(lua_State *L) {
    const char *host = luaL_checkstring(L, 1);
    int port = (int)luaL_checkinteger(L, 2);
    char error[256];
    int fd = tcp_connect_fd(host, port, error, sizeof(error));
    if (fd < 0) {
        lua_pushnil(L);
        lua_pushstring(L, error);
        return 2;
    }
    struct jap_conn *conn = (struct jap_conn *)lua_newuserdata(L, sizeof(*conn));
    conn->fd = fd;
    luaL_getmetatable(L, CONN_MT);
    lua_setmetatable(L, -2);
    return 1;
}

static int parse_http_url(const char *url, char *host, size_t host_size,
                          int *port, char *path, size_t path_size) {
    if (strncmp(url, "http://", 7) != 0) return -1;
    const char *start = url + 7;
    const char *slash = strchr(start, '/');
    const char *authority_end = slash ? slash : start + strlen(start);
    const char *colon = NULL;
    for (const char *p = start; p < authority_end; p++)
        if (*p == ':') colon = p;
    const char *host_end = colon ? colon : authority_end;
    size_t host_length = (size_t)(host_end - start);
    if (!host_length || host_length >= host_size) return -1;
    memcpy(host, start, host_length);
    host[host_length] = 0;
    *port = colon ? atoi(colon + 1) : 80;
    if (*port < 1 || *port > 65535) return -1;
    snprintf(path, path_size, "%s", slash ? slash : "/");
    return 0;
}

static int http_get_once(lua_State *L, const char *url, char *redirect,
                         size_t redirect_size, int *status) {
    char host[256];
    char path[1024];
    int port;
    redirect[0] = 0;
    *status = 0;
    if (parse_http_url(url, host, sizeof(host), &port, path, sizeof(path)) < 0) {
        lua_pushnil(L);
        lua_pushstring(L, "only http:// URLs are supported by jap.net.http_get");
        return -1;
    }
    char error[256];
    int fd = tcp_connect_fd(host, port, error, sizeof(error));
    if (fd < 0) {
        lua_pushnil(L);
        lua_pushstring(L, error);
        return -1;
    }
    char request[1600];
    int request_length = snprintf(
        request, sizeof(request),
        "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: jap-lua/%s\r\n"
        "Accept: */*\r\nConnection: close\r\n\r\n",
        path, host, JAP_LUA_VERSION);
    size_t sent = 0;
    while (sent < (size_t)request_length) {
        ssize_t rc = send(fd, request + sent, (size_t)request_length - sent, 0);
        if (rc <= 0) break;
        sent += (size_t)rc;
    }
    luaL_Buffer buffer;
    luaL_buffinit(L, &buffer);
    char chunk[4096];
    ssize_t got;
    size_t total = 0;
    while ((got = recv(fd, chunk, sizeof(chunk), 0)) > 0) {
        luaL_addlstring(&buffer, chunk, (size_t)got);
        total += (size_t)got;
        if (total > 8 * 1024 * 1024) break;
    }
    close(fd);
    luaL_pushresult(&buffer);
    size_t length;
    const char *response = lua_tolstring(L, -1, &length);
    const char *body = NULL;
    size_t header_length = 0;
    for (size_t i = 0; i + 3 < length; i++) {
        if (memcmp(response + i, "\r\n\r\n", 4) == 0) {
            body = response + i + 4;
            header_length = i;
            break;
        }
    }
    if (!body) {
        lua_pop(L, 1);
        lua_pushnil(L);
        lua_pushstring(L, "invalid HTTP response");
        return -1;
    }
    if (length > 12 && strncmp(response, "HTTP/", 5) == 0)
        *status = atoi(response + 9);
    if (*status >= 300 && *status < 400) {
        const char *line = response;
        while (line < response + header_length) {
            const char *end = strstr(line, "\r\n");
            if (!end) break;
            if ((size_t)(end - line) > 9 &&
                (strncmp(line, "Location:", 9) == 0 ||
                 strncmp(line, "location:", 9) == 0)) {
                const char *value = line + 9;
                while (*value == ' ') value++;
                size_t value_length = (size_t)(end - value);
                if (value_length >= redirect_size) value_length = redirect_size - 1;
                memcpy(redirect, value, value_length);
                redirect[value_length] = 0;
            }
            line = end + 2;
        }
    }
    lua_pushlstring(L, body, length - (size_t)(body - response));
    lua_remove(L, -2);
    return 0;
}

static int l_net_http_get(lua_State *L) {
    char url[1600];
    snprintf(url, sizeof(url), "%s", luaL_checkstring(L, 1));
    for (int hop = 0; hop <= 3; hop++) {
        char redirect[1600];
        int status = 0;
        if (http_get_once(L, url, redirect, sizeof(redirect), &status) < 0)
            return 2;
        if (redirect[0] && hop < 3) {
            lua_pop(L, 1);
            if (strncmp(redirect, "http://", 7) == 0) {
                snprintf(url, sizeof(url), "%s", redirect);
            } else if (redirect[0] == '/') {
                char host[256];
                char path[1024];
                int port;
                if (parse_http_url(url, host, sizeof(host), &port, path,
                                   sizeof(path)) < 0) {
                    lua_pushnil(L);
                    lua_pushstring(L, "invalid redirect");
                    return 2;
                }
                if (port == 80)
                    snprintf(url, sizeof(url), "http://%s%s", host, redirect);
                else
                    snprintf(url, sizeof(url), "http://%s:%d%s", host, port,
                             redirect);
            } else {
                lua_pushnil(L);
                lua_pushstring(L, "unsupported redirect");
                return 2;
            }
            continue;
        }
        lua_pushinteger(L, status);
        return 2;
    }
    lua_pushnil(L);
    lua_pushstring(L, "too many redirects");
    return 2;
}

static const luaL_Reg window_methods[] = {
    {"clear", l_win_clear},
    {"rect", l_win_rect},
    {"fill_rect", l_win_rect},
    {"round_rect", l_win_round_rect},
    {"line", l_win_line},
    {"circle", l_win_circle},
    {"text", l_win_text},
    {"image", l_win_image},
    {"present", l_win_present},
    {"set_title", l_win_set_title},
    {"size", l_win_size},
    {"close", l_window_close},
    {"button", l_win_button},
    {"textbox", l_win_textbox},
    {"label", l_win_label},
    {"on_mouse", l_win_on_mouse},
    {"on_key", l_win_on_key},
    {"on_close", l_win_on_close},
    {"on_focus", l_win_on_focus},
    {"on_drop", l_win_on_drop},
    {"on_event", l_win_on_event},
    {"drag_text", l_win_drag_text},
    {"drag_files", l_win_drag_files},
    {NULL, NULL},
};

static const luaL_Reg widget_methods[] = {
    {"set_text", l_widget_set_text},
    {"set_label", l_widget_set_text},
    {"get_text", l_widget_get_text},
    {"remove", l_widget_remove},
    {"on_click", l_widget_on_click},
    {NULL, NULL},
};

static const luaL_Reg conn_methods[] = {
    {"send", l_conn_send},
    {"recv", l_conn_recv},
    {"close", l_conn_close},
    {NULL, NULL},
};

static int luaopen_jap(lua_State *L) {
    luaL_newmetatable(L, WINDOW_MT);
    lua_pushcfunction(L, l_window_index);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, l_window_newindex);
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, l_window_gc);
    lua_setfield(L, -2, "__gc");
    lua_pushcfunction(L, l_window_tostring);
    lua_setfield(L, -2, "__tostring");
    luaL_setfuncs(L, window_methods, 0);
    lua_pop(L, 1);

    luaL_newmetatable(L, WIDGET_MT);
    lua_pushcfunction(L, l_widget_index);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, l_widget_gc);
    lua_setfield(L, -2, "__gc");
    lua_pushcfunction(L, l_widget_tostring);
    lua_setfield(L, -2, "__tostring");
    luaL_setfuncs(L, widget_methods, 0);
    lua_pop(L, 1);

    luaL_newmetatable(L, CONN_MT);
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, l_conn_gc);
    lua_setfield(L, -2, "__gc");
    luaL_setfuncs(L, conn_methods, 0);
    lua_pop(L, 1);

    static const luaL_Reg jap_funcs[] = {
        {"app", l_app},
        {"window", l_window},
        {"color", l_color},
        {"screen_size", l_screen_size},
        {"notify", l_notify},
        {"sleep", l_sleep},
        {"now_ms", l_now_ms},
        {"every", l_every},
        {"after", l_after},
        {"cancel_timer", l_cancel_timer},
        {"poll", l_poll},
        {"run", l_run},
        {"quit", l_quit},
        {NULL, NULL},
    };
    luaL_newlib(L, jap_funcs);
    lua_pushstring(L, JAP_LUA_VERSION);
    lua_setfield(L, -2, "version");

    lua_newtable(L);
    struct {
        const char *name;
        gui_color_t color;
    } colors[] = {
        {"black", GUI_BLACK}, {"white", GUI_WHITE}, {"red", GUI_RED},
        {"green", GUI_GREEN}, {"blue", GUI_BLUE}, {"yellow", GUI_YELLOW},
        {"orange", GUI_ORANGE}, {"purple", GUI_PURPLE}, {"cyan", GUI_CYAN},
        {"gray", GUI_GRAY}, {"light_gray", GUI_LIGHT_GRAY},
        {"dark_gray", GUI_DARK_GRAY}, {"transparent", GUI_TRANSPARENT},
    };
    for (size_t i = 0; i < sizeof(colors) / sizeof(colors[0]); i++) {
        lua_pushinteger(L, (lua_Integer)colors[i].color);
        lua_setfield(L, -2, colors[i].name);
    }
    lua_setfield(L, -2, "colors");

    static const luaL_Reg clipboard_funcs[] = {
        {"get_text", l_clip_get_text},
        {"set_text", l_clip_set_text},
        {"get_files", l_clip_get_files},
        {"set_files", l_clip_set_files},
        {NULL, NULL},
    };
    luaL_newlib(L, clipboard_funcs);
    lua_setfield(L, -2, "clipboard");

    static const luaL_Reg fs_funcs[] = {
        {"read", l_fs_read},
        {"write", l_fs_write},
        {"list", l_fs_list},
        {"exists", l_fs_exists},
        {"is_dir", l_fs_is_dir},
        {"mkdir", l_fs_mkdir},
        {NULL, NULL},
    };
    luaL_newlib(L, fs_funcs);
    lua_setfield(L, -2, "fs");

    static const luaL_Reg pkg_funcs[] = {
        {"list", l_pkg_list},
        {"installed", l_pkg_installed},
        {NULL, NULL},
    };
    luaL_newlib(L, pkg_funcs);
    lua_setfield(L, -2, "pkg");

    static const luaL_Reg net_funcs[] = {
        {"tcp_connect", l_net_tcp_connect},
        {"http_get", l_net_http_get},
        {NULL, NULL},
    };
    luaL_newlib(L, net_funcs);
    lua_setfield(L, -2, "net");

    return 1;
}

static void print_usage(FILE *out) {
    fprintf(out,
            "jap-lua %s - Lua 5.3 with the JapOS desktop API (module jap)\n"
            "usage: jap-lua [script.lua [args...]]\n"
            "       jap-lua -e \"code\"\n"
            "       jap-lua --help | --version\n"
            "With no script, jap-lua reads Lua lines from stdin.\n"
            "Examples live in /usr/share/jap-sdk/examples/lua/.\n",
            JAP_LUA_VERSION);
}

static int report(lua_State *L, int status) {
    if (status != LUA_OK) {
        const char *message = lua_tostring(L, -1);
        fprintf(stderr, "jap-lua: %s\n", message ? message : "unknown error");
        lua_pop(L, 1);
        return 1;
    }
    return 0;
}

static int run_repl(lua_State *L) {
    char line[4096];
    int interactive = isatty(0);
    if (interactive)
        printf("jap-lua %s (Lua %s, module jap ready, Ctrl-D to exit)\n",
               JAP_LUA_VERSION, LUA_VERSION_MAJOR "." LUA_VERSION_MINOR);
    for (;;) {
        if (interactive) {
            printf("> ");
            fflush(stdout);
        }
        if (!fgets(line, sizeof(line), stdin)) break;
        if (luaL_loadstring(L, line) != LUA_OK) {
            char wrapped[4200];
            lua_pop(L, 1);
            snprintf(wrapped, sizeof(wrapped), "print(%s)", line);
            if (luaL_loadstring(L, wrapped) != LUA_OK) {
                fprintf(stderr, "jap-lua: %s\n", lua_tostring(L, -1));
                lua_pop(L, 1);
                continue;
            }
        }
        report(L, lua_pcall(L, 0, 0, 0));
    }
    if (interactive) printf("\n");
    return 0;
}

int main(int argc, char **argv) {
    lua_State *L = luaL_newstate();
    if (!L) {
        fprintf(stderr, "jap-lua: cannot create Lua state\n");
        return 1;
    }
    luaL_openlibs(L);
    luaL_requiref(L, "jap", luaopen_jap, 1);
    lua_pop(L, 1);

    int result = 0;
    if (argc >= 2 && (strcmp(argv[1], "--help") == 0 ||
                      strcmp(argv[1], "-h") == 0)) {
        print_usage(stdout);
    } else if (argc >= 2 && (strcmp(argv[1], "--version") == 0 ||
                             strcmp(argv[1], "-v") == 0)) {
        printf("jap-lua %s (Lua %s)\n", JAP_LUA_VERSION,
               LUA_VERSION_MAJOR "." LUA_VERSION_MINOR "." LUA_VERSION_RELEASE);
    } else if (argc >= 3 && strcmp(argv[1], "-e") == 0) {
        lua_newtable(L);
        for (int i = 3; i < argc; i++) {
            lua_pushstring(L, argv[i]);
            lua_rawseti(L, -2, i - 2);
        }
        lua_setglobal(L, "arg");
        result = report(L, luaL_dostring(L, argv[2]));
    } else if (argc >= 2 && argv[1][0] == '-' && argv[1][1]) {
        fprintf(stderr, "jap-lua: unknown option %s\n", argv[1]);
        print_usage(stderr);
        result = 1;
    } else if (argc >= 2) {
        lua_newtable(L);
        lua_pushstring(L, argv[1]);
        lua_rawseti(L, -2, 0);
        for (int i = 2; i < argc; i++) {
            lua_pushstring(L, argv[i]);
            lua_rawseti(L, -2, i - 1);
        }
        lua_setglobal(L, "arg");
        if (luaL_loadfile(L, argv[1]) != LUA_OK) {
            result = report(L, LUA_ERRFILE);
        } else {
            result = report(L, lua_pcall(L, 0, 0, 0));
        }
    } else {
        lua_newtable(L);
        lua_setglobal(L, "arg");
        result = run_repl(L);
    }
    if (g_gui) gui_disconnect(g_gui);
    lua_close(L);
    return result;
}
