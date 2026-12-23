// Copyright (c) 2026 Nelaric Contributors
// Encode Lua values field by field. Do not expose raw tokens as script numbers or marshal C++ object layouts.
#include "ModLuaRuntime.h"

namespace Mod::Lua
{
namespace
{
struct FObjectProxy
{
	uint64 Receiver;
	uint64 Value;
	uint64 FrameId;
};

template <typename T> T Take(lua_State* L, TConstArrayView<uint8>& Bytes)
{
	T Value{};
	if (!Env::FArguments::Take(Bytes, Value))
		luaL_error(L, "malformed projected value");
	return Value;
}

template <typename T> void Integer(lua_State* L, int Index, Env::FArguments& Out)
{
	if (!lua_isinteger(L, Index))
		luaL_error(L, "expected integer");
	const auto N = lua_tointeger(L, Index);
	if constexpr (sizeof(T) < 8)
	{
		if (N < static_cast<lua_Integer>(TNumericLimits<T>::Min()) ||
		    N > static_cast<lua_Integer>(TNumericLimits<T>::Max()))
			luaL_error(L, "integer out of range");
	}
	// As in the reflected projection, unsigned 64-bit values retain all bits in a signed Lua integer.
	Out.Add(static_cast<T>(N));
}
} // namespace

const FLayout& FRuntime::Layout(const FString& Id)
{
	if (const auto* Cached = Layouts.Find(Id))
		return **Cached;
	const auto* ChannelDesc = Game ? Game->Channels.Find(Id) : nullptr;
	auto Value = MakeUnique<FLayout>();
	if (!ChannelDesc || !ChannelDesc->Id.Equals(Id, ESearchCase::CaseSensitive) || !Value->Read(*ChannelDesc))
		luaL_error(L, "unsupported channel layout: %s", TCHAR_TO_UTF8(*Id));
	return *Layouts.Add(Id, MoveTemp(Value));
}

void FRuntime::Object(uint64 Value, const FString& Type, bool bSource)
{
	if (!Value && !bSource)
	{
		lua_pushnil(L);
		return;
	}
	auto* Proxy = static_cast<FObjectProxy*>(lua_newuserdatauv(L, sizeof(FObjectProxy), 1));
	new (Proxy) FObjectProxy{Frame().Receiver.Id, Value, bSource ? Frame().Serial : 0};
	Push(L, Type);
	lua_setiuservalue(L, -2, 1);
	if (luaL_newmetatable(L, "UMF.Object"))
	{
		lua_pushinteger(L, 2);
		lua_pushcclosure(L, [](lua_State* State) { return Get(State).Lookup(); }, 1);
		lua_setfield(L, -2, "__index");
		lua_pushboolean(L, 0);
		lua_setfield(L, -2, "__metatable");
	}
	lua_setmetatable(L, -2);
}

uint64 FRuntime::Token(int Index)
{
	if (lua_isnil(L, Index))
		return 0;
	if (luaL_testudata(L, Index, "UMF.Asset"))
		return AssetRequest(Index, TEXT("Get"));
	auto* Proxy = static_cast<FObjectProxy*>(luaL_checkudata(L, Index, "UMF.Object"));
	if (Proxy->Receiver != Frame().Receiver.Id || (Proxy->FrameId && Proxy->FrameId != Frame().Serial))
		luaL_error(L, "object belongs to another receiver");
	return Proxy->Value;
}

void FRuntime::Decode(const FString& Type, TConstArrayView<uint8>& Bytes, const Env::FServiceDesc& Types)
{
	luaL_checkstack(L, 6, "decoding projected value");
	if (Type == TEXT("void"))
		return;
	if (Type == TEXT("bool"))
		lua_pushboolean(L, Take<bool>(L, Bytes));
	else if (Type == TEXT("float"))
		lua_pushnumber(L, Take<float>(L, Bytes));
	else if (Type == TEXT("double"))
		lua_pushnumber(L, Take<double>(L, Bytes));
	else if (Type == TEXT("int8"))
		lua_pushinteger(L, Take<int8>(L, Bytes));
	else if (Type == TEXT("uint8"))
		lua_pushinteger(L, Take<uint8>(L, Bytes));
	else if (Type == TEXT("int16"))
		lua_pushinteger(L, Take<int16>(L, Bytes));
	else if (Type == TEXT("uint16"))
		lua_pushinteger(L, Take<uint16>(L, Bytes));
	else if (Type == TEXT("int32"))
		lua_pushinteger(L, Take<int32>(L, Bytes));
	else if (Type == TEXT("uint32"))
		lua_pushinteger(L, Take<uint32>(L, Bytes));
	else if (Type == TEXT("int64") || Type == TEXT("uint64"))
		lua_pushinteger(L, Take<int64>(L, Bytes));
	else if (Type.StartsWith(TEXT("object:")))
		Object(Take<uint64>(L, Bytes), Type.Mid(7));
	else if (Type == TEXT("string"))
	{
		const auto Size = Take<uint32>(L, Bytes);
		if (Size > 4096 || Size > static_cast<uint32>(Bytes.Num()))
			luaL_error(L, "malformed string length");
		lua_pushlstring(L, reinterpret_cast<const char*>(Bytes.GetData()), Size);
		Bytes = Bytes.RightChop(Size);
	}
	else if (const auto* Record = Types.FindType(Type))
	{
		if (Record->Fields.IsEmpty())
		{
			const auto* Name = Record->Enumerators.FindKey(Take<int64>(L, Bytes));
			if (!Name)
				luaL_error(L, "unknown enum value");
			Push(L, *Name);
			return;
		}
		lua_createtable(L, 0, Record->Fields.Num());
		for (const auto& Field : Record->Fields)
		{
			Decode(Field.Type, Bytes, Types);
			lua_setfield(L, -2, TCHAR_TO_UTF8(*Field.Name));
		}
	}
	else
		luaL_error(L, "unsupported projected type: %s", TCHAR_TO_UTF8(*Type));
}

void FRuntime::Encode(const FString& Type, int Index, Env::FArguments& Out, const Env::FServiceDesc& Types)
{
	luaL_checkstack(L, 6, "encoding projected value");
	if (Type == TEXT("bool"))
	{
		luaL_checktype(L, Index, LUA_TBOOLEAN);
		Out.Add(lua_toboolean(L, Index) != 0);
	}
	else if (Type == TEXT("float") || Type == TEXT("double"))
	{
		luaL_checktype(L, Index, LUA_TNUMBER);
		const double Value = lua_tonumber(L, Index);
		if (Type == TEXT("float"))
			Out.Add(static_cast<float>(Value));
		else
			Out.Add(Value);
	}
	else if (Type == TEXT("int8"))
		Integer<int8>(L, Index, Out);
	else if (Type == TEXT("uint8"))
		Integer<uint8>(L, Index, Out);
	else if (Type == TEXT("int16"))
		Integer<int16>(L, Index, Out);
	else if (Type == TEXT("uint16"))
		Integer<uint16>(L, Index, Out);
	else if (Type == TEXT("int32"))
		Integer<int32>(L, Index, Out);
	else if (Type == TEXT("uint32"))
		Integer<uint32>(L, Index, Out);
	else if (Type == TEXT("int64") || Type == TEXT("uint64"))
		Integer<int64>(L, Index, Out);
	else if (Type.StartsWith(TEXT("object:")))
		Out.Add(Token(Index));
	else if (Type == TEXT("string"))
		Out.AddText(String(L, Index, 4096));
	else if (const auto* Record = Types.FindType(Type))
	{
		if (Record->Fields.IsEmpty())
		{
			const int64* Number = Record->Enumerators.Find(String(L, Index));
			if (!Number)
				luaL_error(L, "unknown enum symbol");
			Out.Add(*Number);
			return;
		}
		Index = lua_absindex(L, Index);
		luaL_checktype(L, Index, LUA_TTABLE);
		for (const auto& Field : Record->Fields)
		{
			Push(L, Field.Name);
			lua_rawget(L, Index);
			Encode(Field.Type, -1, Out, Types);
			lua_pop(L, 1);
		}
	}
	else
		luaL_error(L, "unsupported projected type: %s", TCHAR_TO_UTF8(*Type));
}
} // namespace Mod::Lua
