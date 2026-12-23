// Copyright (c) 2026 Nelaric Contributors
// Protected interpreter entry and CPU/heap limits. Lua is compiled as C++ so Lua errors unwind local RAII guards.
#include "ModLuaRuntime.h"

#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"

namespace Mod::Lua
{
namespace
{
// Synchronous execution on the game thread. Reentry consumes the remaining outer budget.
constexpr SIZE_T HeapBytes = 32 * 1024 * 1024;
constexpr int Interval = 1000;
constexpr int64 CallFuel = 1000000;
constexpr int64 LoadFuel = 5000000;
constexpr double CallSeconds = 0.050;
constexpr double LoadSeconds = 2.0;

// This chunk is trusted. Only the returned environment factory, never its own globals, is supplied to scripts.
// Restrict native work too: count hooks do not run in native string pattern searches or unbounded formatting.
constexpr char Bootstrap[] = R"lua(
local function readonly(t)
    return setmetatable({}, {__index=t, __metatable=false,
        __newindex=function() error("read-only SDK table", 2) end})
end
local customLength = {}
local function safeMeta(t,mt)
    if mt == nil then return setmetatable(t,nil) end
    assert(type(mt)=="table")
    local copy = {}
    for k,v in next,mt do
        if k ~= "__gc" and k ~= "__close" and k ~= "__mode" then copy[k]=v end
    end
    copy.__metatable=copy.__len~=nil and customLength or false
    return setmetatable(t,copy)
end
local strings = {}
for _,k in ipairs({"byte","char","len","lower","upper","reverse","sub"}) do strings[k]=string[k] end
strings.rep=function(s,n,sep)
    assert(type(s)=="string" and math.type(n)=="integer" and n<=65536)
    assert(sep==nil or type(sep)=="string")
    assert((#s+#(sep or ""))*math.max(n,0)<=1048576)
    return string.rep(s,n,sep)
end
strings.find=function(s,sub,i)
    assert(type(s)=="string" and type(sub)=="string")
    if #sub>#s then return nil end
    Charge(1+(#s*#sub)//16)
    return string.find(s,sub,i,true)
end
-- A second call to an arbitrary __len could change a checked range inside a native loop.
local function length(t)
    assert(type(t)=="table" and getmetatable(t)~=customLength, "expected a sequence without __len")
    return rawlen(t)
end
local function range(first,last)
    assert(math.type(first)=="integer" and math.type(last)=="integer")
    if first<=last then
        local distance=last-first
        Charge(distance<0 and -1 or distance+1)
    end
end
local tables={create=table.create,pack=table.pack}
tables.move=function(t,first,last,dest,out)
    range(first,last)
    return table.move(t,first,last,dest,out)
end
tables.insert=function(t,...)
    local n=length(t)
    if select("#",...)==2 then Charge(n) end
    return table.insert(t,...)
end
tables.remove=function(t,pos)
    local n=length(t)
    if pos~=nil then Charge(n) end
    return table.remove(t,pos)
end
tables.concat=function(t,sep,first,last)
    first=first or 1
    last=last or length(t)
    range(first,last)
    return table.concat(t,sep,first,last)
end
tables.unpack=function(t,first,last)
    first=first or 1
    last=last or length(t)
    range(first,last)
    return table.unpack(t,first,last)
end
local function less(a,b)
    if type(a)=="string" and type(b)=="string" then Charge(1+math.min(#a,#b)//16) end
    return a<b
end
tables.sort=function(t,cmp)
    Charge(length(t))
    return table.sort(t,cmp or less)
end
getmetatable("").__index=readonly(strings)
local function asText(x)
    local t=type(x)
    if t=="table" or t=="userdata" or t=="function" then return t end
    return tostring(x)
end
local base={assert=assert, error=error, pairs=pairs, ipairs=ipairs, next=next, type=type,
    tonumber=tonumber, tostring=asText, select=select, rawequal=rawequal, rawget=rawget,
    setmetatable=safeMeta, math=readonly(math), string=readonly(strings),
    table=readonly(tables), utf8=readonly(utf8), Mod=readonly(Host), require=Import,
    _VERSION=_VERSION}
return function(classes)
    return setmetatable(classes,{__index=function(t,k)
        if base[k]~=nil then return base[k] end
        return Implicit(t,k)
    end,__metatable=false})
end
)lua";

int Traceback(lua_State* State)
{
	const char* Text = lua_type(State, 1) == LUA_TSTRING ? lua_tostring(State, 1) : "Lua error";
	luaL_traceback(State, State, Text, 1);
	return 1;
}
} // namespace

FRuntime::~FRuntime()
{
	if (L)
		lua_close(L);
}

FRuntime& FRuntime::Get(lua_State* State)
{
	return **static_cast<FRuntime**>(lua_getextraspace(State));
}

void* FRuntime::Allocate(void* User, void* Data, size_t Old, size_t Size)
{
	auto& VM = *static_cast<FRuntime*>(User);
	const SIZE_T Prior = Data ? Old : 0;
	if (!Size)
	{
		std::free(Data);
		VM.Used -= Prior;
		return nullptr;
	}
	if (Size > HeapBytes - (VM.Used - Prior))
	{
		VM.Fault = TEXT("Lua heap limit exceeded.");
		return nullptr;
	}
	void* Result = std::realloc(Data, Size);
	if (Result)
		VM.Used = VM.Used - Prior + Size;
	else
		VM.Fault = TEXT("Lua allocation failed.");
	return Result;
}

void FRuntime::Count(lua_State* State, lua_Debug*)
{
	Get(State).Charge(Interval);
}

void FRuntime::Charge(int64 Work)
{
	if (Fault || Work < 0 || Work >= Fuel || FPlatformTime::Seconds() > Deadline)
	{
		if (!Fault)
			Fault = TEXT("Lua execution budget exhausted.");
		luaL_error(L, "Lua execution budget exhausted");
	}
	Fuel -= Work;
}

bool FRuntime::Run(TFunctionRef<void()> Body, FString& Error)
{
	if (!L || Fault || !IsInGameThread() || Depth >= 32 || !lua_checkstack(L, 12))
	{
		Error = Fault ? Fault : TEXT("Lua environment unavailable or nested too deeply.");
		return false;
	}
	const int Base = lua_gettop(L);
	if (!Depth++)
	{
		Fuel = Active ? CallFuel : LoadFuel;
		Deadline = FPlatformTime::Seconds() + (Active ? CallSeconds : LoadSeconds);
	}
	ON_SCOPE_EXIT
	{
		lua_settop(L, Base);
		--Depth;
	};
	// Include argument marshalling and result conversion in the protected call. No host address
	// is visible to guest code, even when a nested dispatch borrows the same Lua stack.
	lua_pushcfunction(L, Traceback);
	lua_pushcfunction(L,
	                  [](lua_State* State) -> int
	                  {
		                  auto* Work = static_cast<TFunctionRef<void()>*>(lua_touserdata(State, 1));
		                  lua_settop(State, 0);
		                  (*Work)();
		                  return 0;
	                  });
	lua_pushlightuserdata(L, &Body);
	const int Status = lua_pcall(L, 1, 0, Base + 1);
	if (Status == LUA_ERRMEM)
		Fault = TEXT("Lua memory exhausted.");
	if (FPlatformTime::Seconds() > Deadline)
		Fault = TEXT("Lua execution deadline exceeded.");
	if (Status != LUA_OK || Fault)
	{
		Error = Fault ? Fault : TEXT("Lua execution failed.");
		if (Status != LUA_OK && lua_type(L, -1) == LUA_TSTRING)
		{
			size_t Size;
			const auto* Data = lua_tolstring(L, -1, &Size);
			const FUTF8ToTCHAR Trace(Data, static_cast<int32>(FMath::Min<size_t>(Size, 8192)));
			Error += TEXT(" ") + FString(Trace.Length(), Trace.Get());
		}
		return false;
	}
	Error.Reset();
	return true;
}

void FRuntime::Open()
{
	lua_sethook(L, &Count, LUA_MASKCOUNT, Interval);
	const luaL_Reg Libraries[] = {{"_G", luaopen_base},
	                              {"table", luaopen_table},
	                              {"math", luaopen_math},
	                              {"string", luaopen_string},
	                              {"utf8", luaopen_utf8}};
	for (const auto& Lib : Libraries)
	{
		luaL_requiref(L, Lib.name, Lib.func, 1);
		lua_pop(L, 1);
	}
	lua_pushcfunction(L,
	                  [](lua_State* State) -> int
	                  {
		                  auto File = String(State, 1, 512);
		                  if (File.Contains(TEXT("/")) || File.Contains(TEXT("\\")))
			                  return luaL_error(State, "expected a dotted module name");
		                  File.ReplaceInline(TEXT("."), TEXT("/"));
		                  Get(State).Load(File + TEXT(".lua"));
		                  return 1;
	                  });
	lua_setglobal(L, "Import");
	lua_pushcfunction(L,
	                  [](lua_State* State) -> int
	                  {
		                  Get(State).Charge(luaL_checkinteger(State, 1));
		                  return 0;
	                  });
	lua_setglobal(L, "Charge");
	lua_pushinteger(L, 0);
	lua_pushcclosure(L, [](lua_State* State) { return Get(State).Lookup(); }, 1);
	lua_setglobal(L, "Implicit");
	lua_newtable(L);
	for (const auto* Name : {"Log",
	                         "Next",
	                         "Cancel",
	                         "FindObject",
	                         "FindPlayerProvider",
	                         "LoadClass",
	                         "CreateObject",
	                         "RetainReference",
	                         "ReleaseReference",
	                         "ValidateReference",
	                         "Subscribe",
	                         "Unsubscribe",
	                         "Service",
	                         "Provide",
	                         "Withdraw",
	                         "CancelRequest",
	                         "Source",
	                         "ObjectRef",
	                         "ClassRef",
	                         "SoftObjectRef",
	                         "SoftClassRef",
	                         "CancelAssetRequest"})
	{
		lua_pushstring(L, Name);
		lua_pushcclosure(L, [](lua_State* State) { return Get(State).Library(); }, 1);
		lua_setfield(L, -2, Name);
	}
	lua_setglobal(L, "Host");
	if (luaL_loadbufferx(L, Bootstrap, sizeof(Bootstrap) - 1, "=UMF", "t") != LUA_OK)
		lua_error(L);
	lua_call(L, 0, 1);
	lua_setfield(L, LUA_REGISTRYINDEX, "UMF.environment");
}
} // namespace Mod::Lua
