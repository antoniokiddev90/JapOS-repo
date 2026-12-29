#ifndef LUACONF_JAPOS_H
#define LUACONF_JAPOS_H
#undef LUA_ROOT
#define LUA_ROOT "/usr/"
#undef LUA_LDIR
#define LUA_LDIR LUA_ROOT "share/lua-5.3/"
#undef LUA_CDIR
#define LUA_CDIR LUA_ROOT "lib/lua-5.3/"
#undef LUA_PATH_DEFAULT
#define LUA_PATH_DEFAULT \
    LUA_LDIR "?.lua;" LUA_LDIR "?/init.lua;" \
    LUA_CDIR "?.lua;" LUA_CDIR "?/init.lua;" \
    "./?.lua;" "./?/init.lua"
#undef LUA_CPATH_DEFAULT
#define LUA_CPATH_DEFAULT \
    LUA_CDIR "?.so;" LUA_CDIR "loadall.so;" "./?.so"
#endif
