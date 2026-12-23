// Copyright (c) 2026 Nelaric Contributors
/** @file ModLuaAssets.cpp
 * @brief Typed declarations are inert at file scope. Only callbacks resolve
 * a view
 * through the host, with no engine objects stored in Lua memory.
 */
#include "ModLuaRuntime.h"

namespace Mod::Lua
{
namespace
{
/// Both strings live in Lua user values and are charged to the VM budget.
struct FAssetProxy
{
	uint64 Receiver = 0;
	uint64 Token = 0;
	uint8 Flags = 0;
	bool bRetained = false;
};

FAssetProxy& AssetAt(lua_State* L, int Index)
{
	return *static_cast<FAssetProxy*>(luaL_checkudata(L, Index, "UMF.Asset"));
}
} // namespace

int FRuntime::AssetReference(const FString& Kind)
{
	if (lua_gettop(L) != 2 || lua_type(L, 1) != LUA_TSTRING || lua_type(L, 2) != LUA_TSTRING)
		return luaL_error(L, "asset references require a type and a path");
	auto* Proxy = new (lua_newuserdatauv(L, sizeof(FAssetProxy), 2)) FAssetProxy{};
	Proxy->Flags = (Kind.EndsWith(TEXT("ClassRef")) ? 1 : 0) | (Kind.StartsWith(TEXT("Soft")) ? 2 : 0);
	for (int I = 1; I <= 2; ++I)
	{
		lua_pushvalue(L, I);
		lua_setiuservalue(L, -2, I);
	}
	if (luaL_newmetatable(L, "UMF.Asset"))
	{
		lua_newtable(L);
		for (const auto* Name : {"GetPath", "GetType", "IsNull", "IsValid", "IsLoaded", "IsChildOf", "Get",
		                         "LoadSynchronous", "LoadAsync", "Release"})
		{
			lua_pushstring(L, Name);
			lua_pushcclosure(L, [](lua_State* State) { return Get(State).AssetMethod(); }, 1);
			lua_setfield(L, -2, Name);
		}
		lua_setfield(L, -2, "__index");
		lua_pushboolean(L, 0);
		lua_setfield(L, -2, "__metatable");
	}
	lua_setmetatable(L, -2);
	return 1;
}

void FRuntime::AssetView(int Index, uint64 Id, bool bRetained)
{
	if (!Id)
	{
		lua_pushnil(L);
		return;
	}
	Index = lua_absindex(L, Index);
	const auto& Source = AssetAt(L, Index);
	new (lua_newuserdatauv(L, sizeof(FAssetProxy), 2)) FAssetProxy{Frame().Receiver.Id, Id, Source.Flags, bRetained};
	for (int I = 1; I <= 2; ++I)
	{
		lua_getiuservalue(L, Index, I);
		lua_setiuservalue(L, -2, I);
	}
	luaL_setmetatable(L, "UMF.Asset");
}

uint64 FRuntime::AssetRequest(int Index, const FString& Operation, uint64 Ticket)
{
	const auto& Receiver = Frame().Receiver;
	Env::FArguments Args;
	Args.AddText(Operation);
	if (Ticket)
	{
		Args.Add(Ticket);
	}
	else
	{
		Index = lua_absindex(L, Index);
		const auto& Proxy = AssetAt(L, Index);
		if (Proxy.Receiver)
		{
			if (Proxy.Receiver != Receiver.Id)
				return luaL_error(L, "asset belongs to another receiver");
			if (Operation == TEXT("Get"))
				return Proxy.Token && AssetRequest(0, TEXT("Valid"), Proxy.Token) ? Proxy.Token : 0;
		}
		Args.Add(Proxy.Flags);
		for (int I = 1; I <= 2; ++I)
		{
			lua_getiuservalue(L, Index, I);
			Args.AddText(String(L, -1));
			lua_pop(L, 1);
		}
		if (Operation == TEXT("IsChildOf"))
			Args.AddText(String(L, 2));
	}
	TArray<uint8> Data;
	if (!Args.Finish(Data))
		return luaL_error(L, "invalid asset arguments");
	const auto Result = Invoke({TEXT("Asset"), TEXT("umf.asset.v1"), TEXT("SDK"), Data});
	uint64 Value = 0;
	if (!Env::FArguments::Read(Result.Output, Value))
		return luaL_error(L, "invalid asset response");
	return Value;
}

int FRuntime::AssetMethod()
{
	auto& Proxy = AssetAt(L, 1);
	const FString Name = String(L, lua_upvalueindex(1));
	if (Name == TEXT("GetType") || Name == TEXT("GetPath"))
	{
		lua_getiuservalue(L, 1, Name == TEXT("GetType") ? 1 : 2);
		return 1;
	}
	if (Name == TEXT("IsNull"))
	{
		lua_getiuservalue(L, 1, 2);
		lua_pushboolean(L, !lua_rawlen(L, -1) || (Proxy.Receiver && !Proxy.Token));
		return 1;
	}
	if (Name == TEXT("IsLoaded") || Name == TEXT("IsValid"))
	{
		lua_pushboolean(L, AssetRequest(1, TEXT("Get")) != 0);
		return 1;
	}
	if (Name == TEXT("IsChildOf"))
	{
		if (!(Proxy.Flags & 1))
			return luaL_error(L, "expected a class reference");
		lua_pushboolean(L, AssetRequest(1, Name) != 0);
		return 1;
	}
	if (Name == TEXT("Release"))
	{
		const bool bReleased =
		    Proxy.bRetained && Proxy.Receiver == Frame().Receiver.Id && AssetRequest(0, Name, Proxy.Token);
		if (bReleased)
		{
			Proxy.bRetained = false;
			Proxy.Token = 0;
		}
		lua_pushboolean(L, bReleased);
		return 1;
	}
	if (Name == TEXT("Get"))
	{
		AssetView(1, AssetRequest(1, Name), false);
		return 1;
	}
	if (!(Proxy.Flags & 2) || Proxy.Receiver)
		return luaL_error(L, "loading requires a soft asset declaration");
	if (Name == TEXT("LoadSynchronous"))
	{
		AssetView(1, AssetRequest(1, Name), true);
		return 1;
	}
	luaL_checktype(L, 2, LUA_TFUNCTION);
	auto& Receiver = Frame().Receiver;
	if (Receiver.AssetCallbacks.Num() >= 256)
		return luaL_error(L, "too many pending asset requests");
	const uint64 Ticket = AssetRequest(1, Name);
	if (!Ticket)
	{
		lua_pushnil(L);
		return 1;
	}
	lua_createtable(L, 2, 0);
	lua_pushvalue(L, 1);
	lua_rawseti(L, -2, 1);
	lua_pushvalue(L, 2);
	lua_rawseti(L, -2, 2);
	Receiver.AssetCallbacks.Add(Ticket, luaL_ref(L, LUA_REGISTRYINDEX));
	lua_pushinteger(L, static_cast<lua_Integer>(Ticket));
	return 1;
}

int FRuntime::CancelAsset()
{
	const uint64 Ticket = static_cast<uint64>(luaL_checkinteger(L, 1));
	int Ref;
	if (!Frame().Receiver.AssetCallbacks.RemoveAndCopyValue(Ticket, Ref))
	{
		lua_pushboolean(L, false);
		return 1;
	}
	luaL_unref(L, LUA_REGISTRYINDEX, Ref);
	lua_pushboolean(L, AssetRequest(0, TEXT("Cancel"), Ticket) != 0);
	return 1;
}

void FRuntime::DeliverAsset()
{
	auto& Current = Frame();
	auto Bytes = Current.Call.Input;
	uint64 Ticket, Token;
	int Ref;
	if (!Env::FArguments::Take(Bytes, Ticket) || !Env::FArguments::Take(Bytes, Token) || !Bytes.IsEmpty() ||
	    !Current.Receiver.AssetCallbacks.RemoveAndCopyValue(Ticket, Ref))
	{
		luaL_error(L, "unknown asset request");
		return;
	}
	if (Token == MAX_uint64)
	{
		luaL_unref(L, LUA_REGISTRYINDEX, Ref);
		return;
	}
	lua_rawgeti(L, LUA_REGISTRYINDEX, Ref);
	luaL_unref(L, LUA_REGISTRYINDEX, Ref);
	lua_rawgeti(L, -1, 1);
	lua_rawgeti(L, -2, 2);
	AssetView(-2, Token, true);
	if (Token)
		lua_pushnil(L);
	else
		lua_pushliteral(L, "missing asset or incompatible type");
	lua_call(L, 2, 0);
	lua_pop(L, 2);
}
} // namespace Mod::Lua
