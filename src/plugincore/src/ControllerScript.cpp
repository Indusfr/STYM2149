// STYM2149 — plugincore: the Lua script of a controller
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of ControllerScript.h. Lua is compiled as C++ (cmake/Lua.cmake): an error raised by the script, by
// luaL_check* or by luaL_error is a C++ exception, so the functions below may hold strings and vectors across them.
#include "plugincore/ControllerScript.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
#include "plugincore/Controllers.h"

namespace stym::plugin {

namespace {

ControllerScript& self(lua_State* L) {
    ControllerScript* s = nullptr;
    std::memcpy(&s, lua_getextraspace(L), sizeof s);
    return *s;
}

// The allocator: the ceiling of memory (nullptr past it, which Lua turns into a memory error).
void* allocate(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* s = static_cast<ControllerScript*>(ud);
    const size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        s->used_ -= old;
        std::free(ptr);
        return nullptr;
    }
    if (nsize > old && s->used_ + (nsize - old) > ControllerScript::kMemory) return nullptr;
    void* p = std::realloc(ptr, nsize);
    if (p) s->used_ = s->used_ - old + nsize;
    return p;
}

// The budget: counted every 1000 instructions.
void hook(lua_State* L, lua_Debug*) {
    ControllerScript& s = self(L);
    s.steps_ += 1000;
    if (s.steps_ > ControllerScript::kBudget) luaL_error(L, "the script ran too long (more than %d instructions)",
                                                         int(ControllerScript::kBudget));
}

int argInt(lua_State* L, int i) { return int(luaL_checkinteger(L, i)); }
std::string argString(lua_State* L, int i) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, i, &n);
    return std::string(s, n);
}

// A C++ exception from the editor becomes a Lua error.
template <int (*F)(lua_State*, ControllerApi&)>
int bind(lua_State* L) {
    try {
        return F(L, self(L).api());
    } catch (const std::exception& e) {
        return luaL_error(L, "%s", e.what());
    }
}

// MIDI bytes from the arguments (numbers) or a text in hexadecimal or a table of numbers.
std::vector<uint8_t> bytesOf(lua_State* L, int first) {
    std::vector<uint8_t> out;
    const int top = lua_gettop(L);
    if (top >= first && lua_type(L, first) == LUA_TSTRING) {
        auto b = parseMidiHex(argString(L, first));
        if (!b) luaL_error(L, "not a MIDI message in hexadecimal");
        return *b;
    }
    if (top >= first && lua_istable(L, first)) {
        const lua_Integer n = luaL_len(L, first);
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_geti(L, first, i);
            const lua_Integer v = luaL_checkinteger(L, -1);
            lua_pop(L, 1);
            if (v < 0 || v > 255) luaL_error(L, "a MIDI byte is 0 to 255");
            out.push_back(uint8_t(v));
        }
    } else
        for (int i = first; i <= top; ++i) {
            const lua_Integer v = luaL_checkinteger(L, i);
            if (v < 0 || v > 255) luaL_error(L, "a MIDI byte is 0 to 255");
            out.push_back(uint8_t(v));
        }
    if (out.empty() || out[0] < 0x80) luaL_error(L, "a MIDI message starts with a status byte (0x80 to 0xFF)");
    if (out[0] == 0xF0 && out.back() != 0xF7) luaL_error(L, "a SysEx ends with 0xF7");
    return out;
}

int fSend(lua_State* L, ControllerApi& a) {
    a.send(bytesOf(L, 1));
    return 0;
}
int fKeyboard(lua_State* L, ControllerApi& a) {
    a.keyboard(bytesOf(L, 1));
    return 0;
}
int fGet(lua_State* L, ControllerApi& a) {
    if (const auto v = a.get(argString(L, 1))) lua_pushnumber(L, *v);
    else lua_pushnil(L);
    return 1;
}
int fSet(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.set(argString(L, 1), luaL_checknumber(L, 2)));
    return 1;
}
int fPress(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.press(argString(L, 1)));
    return 1;
}
int fLog(lua_State* L, ControllerApi& a) {
    std::string text;
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; ++i) {
        if (i > 1) text += ' ';
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        text.append(s, len);
        lua_pop(L, 1);
    }
    a.log(text);
    return 0;
}
int fTime(lua_State* L, ControllerApi& a) {
    lua_pushnumber(L, a.timeMs());
    return 1;
}
int fStore(lua_State* L, ControllerApi& a) {
    a.store(argString(L, 1), argString(L, 2));
    return 0;
}
int fLoad(lua_State* L, ControllerApi& a) {
    const std::string v = a.load(argString(L, 1));
    lua_pushlstring(L, v.data(), v.size());
    return 1;
}
int fTrackRgb(lua_State* L, ControllerApi&) {
    const int k = argInt(L, 1);
    const uint32_t c = k >= 1 && k <= 16 ? kGridTrackRgb[size_t(k - 1)] : 0;
    lua_pushinteger(L, (c >> 16) & 0xFF);
    lua_pushinteger(L, (c >> 8) & 0xFF);
    lua_pushinteger(L, c & 0xFF);
    return 3;
}
int fPlay(lua_State*, ControllerApi& a) {
    a.play();
    return 0;
}
int fStop(lua_State*, ControllerApi& a) {
    a.stop();
    return 0;
}
int fRecord(lua_State*, ControllerApi& a) {
    a.record();
    return 0;
}
int fPlaying(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.playing());
    return 1;
}
int fRecording(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.recording());
    return 1;
}
int fMetronome(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.metronome());
    return 1;
}
int fPosition(lua_State* L, ControllerApi& a) {
    const auto [bar, step] = a.position();
    lua_pushinteger(L, bar);
    lua_pushinteger(L, step);
    return 2;
}
int fPattern(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.pattern());
    return 1;
}
int fPatternName(lua_State* L, ControllerApi& a) {
    const std::string s = a.patternName(lua_isnoneornil(L, 1) ? a.pattern() : argInt(L, 1));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int fPatternUsed(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.patternUsed(lua_isnoneornil(L, 1) ? a.pattern() : argInt(L, 1)));
    return 1;
}
int fTrackName(lua_State* L, ControllerApi& a) {
    const std::string s = a.trackName(lua_isnoneornil(L, 1) ? a.track() : argInt(L, 1));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int fTrackUsed(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.trackUsed(lua_isnoneornil(L, 1) ? a.track() : argInt(L, 1)));
    return 1;
}
int fSetPattern(lua_State* L, ControllerApi& a) {
    a.setPattern(argInt(L, 1));
    return 0;
}
int fTrack(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.track());
    return 1;
}
int fSetTrack(lua_State* L, ControllerApi& a) {
    a.setTrack(argInt(L, 1));
    return 0;
}
int fTracks(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.tracks());
    return 1;
}
int fLaunch(lua_State* L, ControllerApi& a) {
    a.launch(argInt(L, 1), argInt(L, 2));
    return 0;
}
int fStopTrack(lua_State* L, ControllerApi& a) {
    a.stopTrack(argInt(L, 1));
    return 0;
}
int fClip(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.playingClip(argInt(L, 1)));
    return 1;
}
int fScene(lua_State* L, ControllerApi& a) {
    a.scene(argInt(L, 1));
    return 0;
}
int fState(lua_State* L, ControllerApi& a) {
    const std::string s = a.cellState(argInt(L, 1), argInt(L, 2));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int fBank(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.bank());
    return 1;
}
int fSetBank(lua_State* L, ControllerApi& a) {
    a.setBank(argInt(L, 1));
    return 0;
}
int fRows(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.sessionRows());
    return 1;
}
int fCols(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.sessionCols());
    return 1;
}
int fGridRows(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.gridLayout().rows);
    return 1;
}
int fGridCols(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.gridLayout().cols);
    return 1;
}
// A pad of the grid from its arguments (column, row from the top).
bool padArgs(lua_State* L, const GridLayout& g, int& c, int& r) {
    c = argInt(L, 1);
    r = argInt(L, 2);
    return c >= 0 && c < g.cols && r >= 0 && r < g.rows;
}
int fGridNote(lua_State* L, ControllerApi& a) {
    const GridLayout g = a.gridLayout();
    int c = 0, r = 0;
    if (padArgs(L, g, c, r)) lua_pushinteger(L, g.noteOf(c, r));
    else lua_pushnil(L);
    return 1;
}
int fGridPress(lua_State* L, ControllerApi& a) {
    int c = 0, r = 0;
    // The velocity, 3rd and optional (the Maschine's Fixed Vel): 100 when not given.
    const int velocity = lua_isnoneornil(L, 3) ? 100 : std::clamp(argInt(L, 3), 1, 127);
    if (padArgs(L, a.gridLayout(), c, r)) a.padPress(c, r, velocity);
    return 0;
}
int fGridRelease(lua_State* L, ControllerApi& a) {
    int c = 0, r = 0;
    if (padArgs(L, a.gridLayout(), c, r)) a.padRelease(c, r);
    return 0;
}
int fGridRefresh(lua_State*, ControllerApi& a) {
    a.refreshLights();
    return 0;
}
// The pad lit in RGB (0-255 each) by the message of the JSON's grid.rgb.
int fGridRgb(lua_State* L, ControllerApi& a) {
    const GridLayout g = a.gridLayout();
    int c = 0, r = 0;
    if (!padArgs(L, g, c, r)) return 0;
    if (g.rgb.empty()) return luaL_error(L, "the controller's grid has no \"rgb\" message");
    const auto channel = [&](int i) { return uint32_t(std::clamp<lua_Integer>(luaL_checkinteger(L, i), 0, 255)); };
    const uint32_t rgb = channel(3) << 16 | channel(4) << 8 | channel(5);
    const auto scale = [&](uint32_t v) { return uint8_t((v * uint32_t(g.rgbMax) + 127) / 255); };
    GridMessage m;
    for (const int b : g.rgb) switch (b) {
        case GridLayout::kRgbNote: m.push_back(uint8_t(g.noteOf(c, r))); break;
        case GridLayout::kRgbIndex: m.push_back(uint8_t(g.indexOf(c, r))); break;
        case GridLayout::kRgbRed: m.push_back(scale((rgb >> 16) & 0xFF)); break;
        case GridLayout::kRgbGreen: m.push_back(scale((rgb >> 8) & 0xFF)); break;
        case GridLayout::kRgbBlue: m.push_back(scale(rgb & 0xFF)); break;
        default: m.push_back(uint8_t(b)); break;
        }
    a.send(m);
    return 0;
}
int fVolume(lua_State* L, ControllerApi& a) {
    lua_pushnumber(L, a.volume(argInt(L, 1)));
    return 1;
}
int fSetVolume(lua_State* L, ControllerApi& a) {
    a.setVolume(argInt(L, 1), luaL_checknumber(L, 2));
    return 0;
}
int fMute(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.mute(argInt(L, 1)));
    return 1;
}
int fSetMute(lua_State* L, ControllerApi& a) {
    a.setMute(argInt(L, 1), lua_toboolean(L, 2));
    return 0;
}
int fSolo(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.solo(argInt(L, 1)));
    return 1;
}
int fSetSolo(lua_State* L, ControllerApi& a) {
    a.setSolo(argInt(L, 1), lua_toboolean(L, 2));
    return 0;
}

// the window in front, the grid's frame on it, the Mixer's bank, the knobs' page.
int fWindow(lua_State* L, ControllerApi& a) {
    const std::string s = a.window();
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int fRole(lua_State* L, ControllerApi& a) {
    const std::string s = a.role();
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
template <int I>
int fFrame(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.frame()[I]);
    return 1;
}
int fFrameCanMove(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.frameCanMove(argInt(L, 1), argInt(L, 2)));
    return 1;
}
int fFrameMove(lua_State* L, ControllerApi& a) {
    a.moveFrame(argInt(L, 1), argInt(L, 2));
    return 0;
}
int fFramePlace(lua_State* L, ControllerApi& a) {
    a.placeFrame(argInt(L, 1), argInt(L, 2));
    return 0;
}
int fGridHold(lua_State* L, ControllerApi& a) {  // stym.grid.hold("delete", true)
    lua_pushboolean(L, a.hold(luaL_checkstring(L, 1), lua_toboolean(L, 2) != 0));
    return 1;
}
int fTrackColor(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.trackColor(argInt(L, 1)));
    return 1;
}
int fNotePlaying(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.notePlaying());
    return 1;
}
int fTempo(lua_State* L, ControllerApi& a) {
    lua_pushnumber(L, a.tempo());
    return 1;
}
int fSetTempo(lua_State* L, ControllerApi& a) {
    const double bpm = luaL_checknumber(L, 1);
    if (std::isfinite(bpm)) a.setTempo(bpm);
    return 0;
}
int fKeyScale(lua_State* L, ControllerApi& a) {
    const auto [scale, root] = a.keyScale();
    lua_pushinteger(L, scale);
    lua_pushinteger(L, root);
    return 2;
}
int fSetKeyScale(lua_State* L, ControllerApi& a) {
    a.setKeyScale(argInt(L, 1), argInt(L, 2));
    return 0;
}
int fCanUndo(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.canUndo());
    return 1;
}
int fCanRedo(lua_State* L, ControllerApi& a) {
    lua_pushboolean(L, a.canRedo());
    return 1;
}
int fMixerBank(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.mixerBank());
    return 1;
}
int fMixerWidth(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.mixerWidth());
    return 1;
}
int fSetMixerBank(lua_State* L, ControllerApi& a) {
    a.setMixerBank(argInt(L, 1));
    return 0;
}
int fKnobPage(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.knobPage());
    return 1;
}
int fSetKnobPage(lua_State* L, ControllerApi& a) {
    a.setKnobPage(argInt(L, 1));
    return 0;
}
int fKnobPages(lua_State* L, ControllerApi& a) {
    lua_pushinteger(L, a.knobPages());
    return 1;
}
int fKnobName(lua_State* L, ControllerApi& a) {
    const std::string s = a.knobPageName(lua_isnoneornil(L, 1) ? a.knobPage() : argInt(L, 1));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

int fParam(lua_State* L, ControllerApi& a) {
    const auto [name, value] = a.param(argString(L, 1));
    lua_pushlstring(L, name.data(), name.size());
    lua_pushlstring(L, value.data(), value.size());
    return 2;
}

void table(lua_State* L, const luaL_Reg* fns) {
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
}

// The global `name` (a light userdata), raw: a metatable on _G runs no script code here (review 22/11/2026, R19).
// Called under lua_pcall, so that even a memory error stays inside Lua.
int rawGlobal(lua_State* L) {
    const char* name = static_cast<const char*>(lua_touserdata(L, 1));
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    lua_pushstring(L, name);
    lua_rawget(L, -2);
    return 1;
}

// Pushes the global function `name`: false (nothing pushed) when it is not a function or could not be read.
bool pushFunction(lua_State* L, const char* name) {
    lua_pushcfunction(L, rawGlobal);
    lua_pushlightuserdata(L, const_cast<char*>(name));
    if (lua_pcall(L, 1, 1, 0) != LUA_OK || !lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    return true;
}

// coroutine.resume and coroutine.close catch the errors of the coroutine, the budget's too: past the budget, the
// error is raised again in the caller (review 22/11/2026, R32). Upvalue 1: Lua's function.
int budgetChecked(lua_State* L) {
    const int n = lua_gettop(L);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, n, LUA_MULTRET);
    if (self(L).steps_ > ControllerScript::kBudget)
        luaL_error(L, "the script ran too long (more than %d instructions)", int(ControllerScript::kBudget));
    return lua_gettop(L);
}

// setmetatable refuses __gc: Lua runs finalizers without the hook, out of the budget's reach (review 22/11/2026,
// R32). Upvalue 1: Lua's function.
int noFinalizer(lua_State* L) {
    if (lua_istable(L, 2)) {
        lua_pushliteral(L, "__gc");
        if (lua_rawget(L, 2) != LUA_TNIL) luaL_error(L, "__gc is not allowed in a controller script");
        lua_pop(L, 1);
    }
    const int n = lua_gettop(L);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, n, LUA_MULTRET);
    return lua_gettop(L);
}

const char* lightName(GridLight l) {
    switch (l) {
    case GridLight::Clip: return "clip";
    case GridLight::Playing: return "playing";
    case GridLight::Queued: return "queued";
    case GridLight::Stopping: return "stopping";
    case GridLight::Recording: return "recording";
    case GridLight::RecQueued: return "recqueued";
    case GridLight::Held: return "held";
    default: return "off";
    }
}

// stym.grid.light(state, color, blink, pulse, button): the light's velocity, channel and RGB (0xRRGGBB) from
// the controller's own table, as the JSON lights it.
int fGridLight(lua_State* L, ControllerApi& a) {
    const std::string name = argString(L, 1);
    GridLight l = GridLight::Off;
    for (const GridLight k : {GridLight::Clip, GridLight::Playing, GridLight::Queued, GridLight::Stopping,
                              GridLight::Recording, GridLight::RecQueued, GridLight::Held})
        if (name == lightName(k)) l = k;
    const GridColor c = gridLightColor(a.gridLayout(), l, argInt(L, 2), lua_toboolean(L, 3) != 0,
                                       std::clamp(argInt(L, 4), 0, kGridPulses - 1), lua_toboolean(L, 5) != 0);
    lua_pushinteger(L, c.velocity);
    lua_pushinteger(L, c.channel);
    lua_pushinteger(L, lua_Integer(c.rgb));
    return 3;
}

}  // namespace

ControllerScript::ControllerScript(ControllerApi& api) : api_(api) {
    L_ = lua_newstate(allocate, this);
    if (!L_) {
        fail("Lua could not start");
        return;
    }
    ControllerScript* me = this;
    std::memcpy(lua_getextraspace(L_), &me, sizeof me);
    lua_sethook(L_, hook, LUA_MASKCOUNT, 1000);
    // Only the libraries without files, system, modules or debugging.
    const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base},          {LUA_COLIBNAME, luaopen_coroutine},
                             {LUA_STRLIBNAME, luaopen_string},   {LUA_TABLIBNAME, luaopen_table},
                             {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8}};
    try {
        for (const luaL_Reg& l : libs) {
            luaL_requiref(L_, l.name, l.func, 1);
            lua_pop(L_, 1);
        }
        // pcall and xpcall would catch the budget's error, and an endless loop around them would never stop (review
        // 22/11/2026, R32).
        for (const char* name : {"dofile", "loadfile", "load", "require", "pcall", "xpcall"}) {
            lua_pushnil(L_);
            lua_setglobal(L_, name);
        }
        lua_getglobal(L_, "string");
        lua_pushnil(L_);
        lua_setfield(L_, -2, "dump");
        lua_pop(L_, 1);
        lua_getglobal(L_, "coroutine");
        for (const char* name : {"resume", "close"}) {
            lua_getfield(L_, -1, name);
            lua_pushcclosure(L_, budgetChecked, 1);
            lua_setfield(L_, -2, name);
        }
        lua_pop(L_, 1);
        lua_getglobal(L_, "setmetatable");
        lua_pushcclosure(L_, noFinalizer, 1);
        lua_setglobal(L_, "setmetatable");
        const luaL_Reg top[] = {{"send", bind<fSend>},
                                {"send_sysex", bind<fSend>},
                                {"keyboard", bind<fKeyboard>},
                                {"get", bind<fGet>},
                                {"set", bind<fSet>},
                                {"param", bind<fParam>},
                                {"press", bind<fPress>},
                                {"log", bind<fLog>},
                                {"time", bind<fTime>},
                                {"store", bind<fStore>},
                                {"load", bind<fLoad>},
                                {"track_rgb", bind<fTrackRgb>},
                                {"window", bind<fWindow>},
                                {"role", bind<fRole>},
                                {"can_undo", bind<fCanUndo>},
                                {"can_redo", bind<fCanRedo>},
                                {nullptr, nullptr}};
        const luaL_Reg frame[] = {{"col", bind<fFrame<0>>},   {"row", bind<fFrame<1>>},
                                  {"cols", bind<fFrame<2>>},  {"rows", bind<fFrame<3>>},
                                  {"can_move", bind<fFrameCanMove>}, {"move", bind<fFrameMove>},
                                  {"place", bind<fFramePlace>},
                                  {nullptr, nullptr}};
        const luaL_Reg knobs[] = {{"page", bind<fKnobPage>}, {"set_page", bind<fSetKnobPage>},
                                  {"pages", bind<fKnobPages>}, {"name", bind<fKnobName>},
                                  {nullptr, nullptr}};
        const luaL_Reg transport[] = {{"play", bind<fPlay>},         {"stop", bind<fStop>},
                                      {"record", bind<fRecord>},     {"playing", bind<fPlaying>},
                                      {"recording", bind<fRecording>}, {"position", bind<fPosition>},
                                      {"tempo", bind<fTempo>},       {"set_tempo", bind<fSetTempo>},
                                      {"metronome", bind<fMetronome>},
                                      {nullptr, nullptr}};
        const luaL_Reg song[] = {{"pattern", bind<fPattern>}, {"set_pattern", bind<fSetPattern>},
                                 {"track", bind<fTrack>},     {"set_track", bind<fSetTrack>},
                                 {"tracks", bind<fTracks>},   {"pattern_name", bind<fPatternName>},
                                 {"pattern_used", bind<fPatternUsed>},
                                 {"track_name", bind<fTrackName>}, {"track_used", bind<fTrackUsed>}, {"track_color", bind<fTrackColor>},
                                 {"note_playing", bind<fNotePlaying>}, {"scale", bind<fKeyScale>},
                                 {"set_scale", bind<fSetKeyScale>}, {nullptr, nullptr}};
        const luaL_Reg session[] = {{"launch", bind<fLaunch>}, {"stop", bind<fStopTrack>}, {"scene", bind<fScene>},
                                    {"clip", bind<fClip>},
                                    {"state", bind<fState>},   {"bank", bind<fBank>},      {"set_bank", bind<fSetBank>},
                                    {"rows", bind<fRows>},     {"cols", bind<fCols>},      {nullptr, nullptr}};
        const luaL_Reg grid[] = {{"rows", bind<fGridRows>},   {"cols", bind<fGridCols>},
                                 {"note", bind<fGridNote>},   {"press", bind<fGridPress>},
                                 {"release", bind<fGridRelease>}, {"rgb", bind<fGridRgb>},
                                 {"refresh", bind<fGridRefresh>}, {"light", bind<fGridLight>},
                                 {"hold", bind<fGridHold>},
                                 {nullptr, nullptr}};
        const luaL_Reg mixer[] = {{"volume", bind<fVolume>}, {"set_volume", bind<fSetVolume>},
                                  {"mute", bind<fMute>},     {"set_mute", bind<fSetMute>},
                                  {"solo", bind<fSolo>},     {"set_solo", bind<fSetSolo>},
                                  {"bank", bind<fMixerBank>}, {"set_bank", bind<fSetMixerBank>},
                                  {"width", bind<fMixerWidth>},
                                  {nullptr, nullptr}};
        table(L_, top);
        table(L_, transport);
        lua_setfield(L_, -2, "transport");
        table(L_, song);
        lua_setfield(L_, -2, "song");
        table(L_, session);
        lua_setfield(L_, -2, "session");
        table(L_, grid);
        lua_setfield(L_, -2, "grid");
        table(L_, mixer);
        lua_setfield(L_, -2, "mixer");
        table(L_, frame);
        lua_setfield(L_, -2, "frame");
        table(L_, knobs);
        lua_setfield(L_, -2, "knobs");
        lua_setglobal(L_, "stym");
        // print writes to the controller's log.
        lua_pushcfunction(L_, bind<fLog>);
        lua_setglobal(L_, "print");
    } catch (...) {
        fail("Lua could not start");
    }
}

ControllerScript::~ControllerScript() {
    if (L_) lua_close(L_);
}

void ControllerScript::fail(std::string why) {
    failed_ = true;
    error_ = std::move(why);
}

bool ControllerScript::load(std::string_view source, const std::string& name) {
    if (failed_ || !L_) return false;
    steps_ = 0;
    const std::string chunk = "=" + name;
    // Text only: a precompiled chunk is refused ("t").
    if (luaL_loadbufferx(L_, source.data(), source.size(), chunk.c_str(), "t") != LUA_OK) {
        fail(lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "the script does not compile");
        lua_pop(L_, 1);
        return false;
    }
    if (lua_pcall(L_, 0, 0, 0) != LUA_OK) {
        fail(lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "the script failed");
        lua_pop(L_, 1);
        return false;
    }
    return true;
}

bool ControllerScript::has(const char* function) const {
    if (failed_ || !L_) return false;
    if (!pushFunction(L_, function)) return false;
    lua_pop(L_, 1);
    return true;
}

bool ControllerScript::call(const char* name, int args, bool* result) {
    if (!L_) return false;  // Lua did not start: no stack (review 22/11/2026, R39)
    if (failed_ || !pushFunction(L_, name)) {
        lua_settop(L_, 0);
        return false;
    }
    lua_insert(L_, -1 - args);  // the function under its arguments
    steps_ = 0;
    if (lua_pcall(L_, args, 1, 0) != LUA_OK) {
        fail(std::string(name) + ": " + (lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "error"));
        lua_settop(L_, 0);
        return false;
    }
    if (result) *result = lua_toboolean(L_, -1);
    lua_settop(L_, 0);
    return true;
}

void ControllerScript::init() { call("init", 0); }
void ControllerScript::exit() { call("exit", 0); }
void ControllerScript::onTick() { call("on_tick", 0); }
void ControllerScript::onState() { call("on_state", 0); }

void ControllerScript::onParam(const std::string& name, const std::string& value) {
    if (failed_ || !L_ || !has("on_param")) return;
    try {
        lua_pushlstring(L_, name.data(), name.size());
        lua_pushlstring(L_, value.data(), value.size());
    } catch (...) {
        lua_settop(L_, 0);
        return;
    }
    call("on_param", 2);
}

bool ControllerScript::onMidi(const std::vector<uint8_t>& m) {
    if (failed_ || !L_ || m.empty() || !has("on_midi")) return false;
    try {
        lua_createtable(L_, 0, 5);
        const int st = m[0] & 0xF0;
        const int b1 = m.size() > 1 ? m[1] : 0, b2 = m.size() > 2 ? m[2] : 0;
        const char* kind = "other";
        int number = b1, value = b2;
        if (m[0] == 0xF0) kind = "sysex", number = 0, value = 0;
        else if (st == 0x90 && b2 > 0) kind = "note_on";
        else if (st == 0x80 || st == 0x90) kind = "note_off";
        else if (st == 0xB0) kind = "cc";
        else if (st == 0xE0) kind = "pb", number = 0, value = b1 | b2 << 7;
        else if (st == 0xD0) kind = "at", number = 0, value = b1;
        else if (st == 0xA0) kind = "poly_at";
        else if (st == 0xC0) kind = "pc", value = b1;
        lua_pushstring(L_, kind);
        lua_setfield(L_, -2, "kind");
        lua_pushinteger(L_, m[0] < 0xF0 ? (m[0] & 0x0F) + 1 : 0);
        lua_setfield(L_, -2, "channel");
        lua_pushinteger(L_, number);
        lua_setfield(L_, -2, "number");
        lua_pushinteger(L_, value);
        lua_setfield(L_, -2, "value");
        lua_createtable(L_, int(m.size()), 0);
        for (size_t i = 0; i < m.size(); ++i) {
            lua_pushinteger(L_, m[i]);
            lua_rawseti(L_, -2, lua_Integer(i + 1));
        }
        lua_setfield(L_, -2, "bytes");
    } catch (...) {
        fail("on_midi: out of memory");
        lua_settop(L_, 0);
        return false;
    }
    bool handled = false;
    return call("on_midi", 1, &handled) && handled;
}

bool ControllerScript::onLights(const GridLights& lights, const GridTints& tints, int rows, int cols, bool blinkOn,
                                int pulse) {
    if (failed_ || !L_ || !has("on_lights")) return false;
    const GridLayout g = api_.gridLayout();
    try {
        lua_createtable(L_, int(lights.size()), 4);
        lua_pushinteger(L_, pulse);
        lua_setfield(L_, -2, "pulse");
        lua_pushinteger(L_, rows);
        lua_setfield(L_, -2, "rows");
        lua_pushinteger(L_, cols);
        lua_setfield(L_, -2, "cols");
        lua_pushboolean(L_, blinkOn);
        lua_setfield(L_, -2, "blink");
        for (size_t i = 0; i < lights.size(); ++i) {
            lua_createtable(L_, 0, 5);
            lua_pushstring(L_, lightName(lights[i]));
            lua_setfield(L_, -2, "state");
            const int tint = i < tints.size() ? tints[i] : 0;
            lua_pushinteger(L_, tint);
            lua_setfield(L_, -2, "color");
            // The JSON's colour of the light, for a script that only sends it its own way.
            const GridColor c = gridLightColor(g, lights[i], tint, blinkOn, pulse);
            lua_pushinteger(L_, c.velocity);
            lua_setfield(L_, -2, "velocity");
            lua_pushinteger(L_, c.channel);
            lua_setfield(L_, -2, "channel");
            lua_pushinteger(L_, lua_Integer(c.rgb));
            lua_setfield(L_, -2, "rgb");
            lua_rawseti(L_, -2, lua_Integer(i + 1));
        }
    } catch (...) {
        fail("on_lights: out of memory");
        lua_settop(L_, 0);
        return false;
    }
    call("on_lights", 1);
    return true;
}

}  // namespace stym::plugin
