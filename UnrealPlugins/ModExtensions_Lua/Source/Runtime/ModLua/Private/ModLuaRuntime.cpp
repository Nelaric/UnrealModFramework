// Copyright (c) 2026 Nelaric Contributors
// Per-file lexical scopes, frozen callback bindings and host-owned activation lifetimes.
#include "ModLuaRuntime.h"
#include "Authoring/LuaNames.h"

namespace Mod::Lua
{
FString String(lua_State* L, int Index, int32 Limit)
{
	if (lua_type(L, Index) != LUA_TSTRING)
		luaL_error(L, "expected string");
	size_t Size;
	const char* Data = lua_tolstring(L, Index, &Size);
	if (Size > static_cast<size_t>(Limit) || std::memchr(Data, 0, Size))
		luaL_error(L, "invalid or oversized text");
	const FUTF8ToTCHAR Decoded(Data, static_cast<int32>(Size));
	const FTCHARToUTF8 Back(Decoded.Get(), Decoded.Length());
	if (static_cast<size_t>(Back.Length()) != Size || FMemory::Memcmp(Back.Get(), Data, Size))
		luaL_error(L, "invalid UTF-8");
	return FString(Decoded.Length(), Decoded.Get());
}

void Push(lua_State* L, const FString& Text)
{
	const FTCHARToUTF8 Bytes(*Text, Text.Len());
	lua_pushlstring(L, Bytes.Get(), Bytes.Length());
}

FFrame& FRuntime::Frame()
{
	if (!Active || Loading || Fault)
		luaL_error(L, "game access requires a live Mod callback");
	Charge(0);
	return *Active;
}

void FRuntime::Load(const FString& File)
{
	auto* Item = Modules.Find(File);
	if (!Item)
		luaL_error(L, "unknown Lua module %s", TCHAR_TO_UTF8(*File));
	if (Item->bLoading)
		luaL_error(L, "cyclic Lua module %s", TCHAR_TO_UTF8(*File));
	if (Item->Result != LUA_NOREF)
	{
		lua_rawgeti(L, LUA_REGISTRYINDEX, Item->Result);
		return;
	}
	if (!lua_checkstack(L, 16))
		luaL_error(L, "module stack exhausted");
	const TGuardValue FileGuard(Loading, &File);
	const TGuardValue Busy(Item->bLoading, true);
	lua_rawgeti(L, LUA_REGISTRYINDEX, Item->Chunk);
	lua_getfield(L, LUA_REGISTRYINDEX, "UMF.environment");
	lua_newtable(L);
	for (auto& Pair : Implementations)
	{
		auto& Impl = Pair.Value;
		FString Path, Alias;
		Impl.Class.Entry.Split(TEXT("#"), &Path, &Alias);
		if (!Path.Equals(File, ESearchCase::CaseSensitive))
			continue;
		lua_newtable(L);
		lua_pushvalue(L, -1);
		Impl.Prototype = luaL_ref(L, LUA_REGISTRYINDEX);
		lua_setfield(L, -2, TCHAR_TO_UTF8(*Alias));
	}
	lua_call(L, 1, 1);
	if (!lua_setupvalue(L, -2, 1))
		luaL_error(L, "missing file environment");
	lua_call(L, 0, 1);
	if (lua_isnil(L, -1))
	{
		lua_pop(L, 1);
		lua_pushboolean(L, 1);
	}
	lua_pushvalue(L, -1);
	Item->Result = luaL_ref(L, LUA_REGISTRYINDEX);
	luaL_unref(L, LUA_REGISTRYINDEX, Item->Chunk);
	Item->Chunk = LUA_NOREF;
}

void FRuntime::Bind(FImplementation& Impl)
{
	if (Impl.Prototype == LUA_NOREF)
		luaL_error(L, "missing SDK parent for %s", TCHAR_TO_UTF8(*Impl.Class.Entry));
	lua_rawgeti(L, LUA_REGISTRYINDEX, Impl.Prototype);
	const auto BindFunction = [&](const FString& Key, const FString& Name)
	{
		Push(L, Name);
		lua_rawget(L, -2);
		if (!lua_isfunction(L, -1) || lua_iscfunction(L, -1))
			luaL_error(L, "%s: missing Lua implementation of %s", TCHAR_TO_UTF8(*Impl.Class.Entry),
			           TCHAR_TO_UTF8(*Name));
		Impl.Functions.Add(Key, luaL_ref(L, LUA_REGISTRYINDEX));
	};
	for (const auto& Callback : Impl.Class.Callbacks)
	{
		const FString Key = Callback.Stage + TEXT("/") + Callback.OperationId;
		if (Callback.Stage == TEXT("Lifecycle"))
		{
			BindFunction(Key, Callback.OperationId);
			continue;
		}
		const auto* Channel = Game ? Game->Channels.Find(Callback.OperationId) : nullptr;
		if (!Channel || !Channel->Stages.Contains(Callback.Stage) || Channel->Member.IsEmpty() ||
		    !Channel->Signature.Equals(Callback.SignatureId, ESearchCase::CaseSensitive))
			luaL_error(L, "unpublished channel %s", TCHAR_TO_UTF8(*Callback.OperationId));
		Layout(Callback.OperationId);
		const FString MethodName = CallbackName(*Channel, Callback.Stage);
		BindFunction(Key, MethodName);
		lua_getfield(L, -1, "Order");
		if (lua_istable(L, -1))
		{
			lua_getfield(L, -1, TCHAR_TO_UTF8(*MethodName));
			if (lua_istable(L, -1))
			{
				auto& Order = Impl.Orders.Add(Key);
				lua_getfield(L, -1, "Priority");
				const auto Priority = luaL_optinteger(L, -1, 0);
				if (Priority < MIN_int32 || Priority > MAX_int32)
					luaL_error(L, "invalid priority");
				Order.Priority = static_cast<int32>(Priority);
				lua_pop(L, 1);
				auto ReadIds = [&](const char* Field, TArray<FString>& Values)
				{
					lua_getfield(L, -1, Field);
					if (!lua_isnil(L, -1))
					{
						luaL_checktype(L, -1, LUA_TTABLE);
						const auto Size = lua_rawlen(L, -1);
						if (Size > 32)
							luaL_error(L, "too many ordering constraints");
						for (int I = 1; I <= static_cast<int>(Size); ++I)
						{
							lua_rawgeti(L, -1, I);
							Values.Add(String(L, -1, 32));
							lua_pop(L, 1);
						}
					}
					lua_pop(L, 1);
				};
				ReadIds("Before", Order.Before);
				ReadIds("After", Order.After);
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}
	for (const auto& Service : Impl.Class.Services)
	{
		for (const auto& MethodDesc : Service->Methods)
			BindFunction(TEXT("Service/") + Service->Name + TEXT("/") + MethodDesc.Name, MethodDesc.Name);
	}
	lua_pop(L, 1);
}

bool FRuntime::Prepare(const Env::FProgramView& Program, FString& Error)
{
	Game = Env::GetGameCatalog();
	for (const auto& Class : Program.Classes)
	{
		FString Path, Alias;
		Class.Entry.Split(TEXT("#"), &Path, &Alias);
		if (!(Game                           ? ParentId(*Game, Alias)
		      : Alias == TEXT("ModInstance") ? FString(SessionParent)
		                                     : FString())
		         .Equals(Class.ParentTypeId, ESearchCase::CaseSensitive))
		{
			Error = TEXT("Unknown Lua SDK parent: ") + Class.Entry;
			return false;
		}
		Implementations.Add(Class.ClassId).Class = Class;
	}
	L = lua_newstate(&Allocate, this, luaL_makeseed(nullptr));
	if (!L)
	{
		Error = TEXT("Could not allocate a Lua state.");
		return false;
	}
	*static_cast<FRuntime**>(lua_getextraspace(L)) = this;
	return Run(
	    [&]
	    {
		    Open();
		    for (const auto& File : Program.Files)
		    {
			    auto Bytes = File.Bytes;
			    if (Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf)
				    Bytes = Bytes.RightChop(3);
			    const FString Name = TEXT("@Scripts/Lua/") + File.Path;
			    if (luaL_loadbufferx(L, reinterpret_cast<const char*>(Bytes.GetData()), Bytes.Num(),
			                         TCHAR_TO_UTF8(*Name), "t") != LUA_OK)
				    lua_error(L);
			    Modules.Add(File.Path).Chunk = luaL_ref(L, LUA_REGISTRYINDEX);
		    }
		    // Execute entry files in manifest order. Helpers share the same cache through require.
		    for (const auto& Class : Program.Classes)
		    {
			    FString File, Alias;
			    Class.Entry.Split(TEXT("#"), &File, &Alias);
			    Load(File);
			    lua_pop(L, 1);
		    }
		    for (auto& Pair : Implementations)
			    Bind(Pair.Value);
	    },
	    Error);
}

bool FRuntime::Create(FReceiver& Receiver, const FString& Id, FString& Error)
{
	Receiver.Type = Find(Id);
	if (!Receiver.Type)
	{
		Error = TEXT("Unprepared Lua class: ") + Id;
		return false;
	}
	return Run(
	    [&]
	    {
		    lua_newtable(L);
		    lua_newtable(L);
		    lua_pushinteger(L, 1);
		    lua_rawgeti(L, LUA_REGISTRYINDEX, Receiver.Type->Prototype);
		    lua_pushcclosure(L, [](lua_State* State) { return Get(State).Lookup(); }, 2);
		    lua_setfield(L, -2, "__index");
		    lua_pushboolean(L, 0);
		    lua_setfield(L, -2, "__metatable");
		    lua_setmetatable(L, -2);
		    Receiver.Self = luaL_ref(L, LUA_REGISTRYINDEX);
	    },
	    Error);
}

void FRuntime::Release(FReceiver& Receiver)
{
	if (Receiver.Self == LUA_NOREF)
		return;
	for (auto& Pair : Receiver.Events)
		luaL_unref(L, LUA_REGISTRYINDEX, Pair.Value.Ref);
	for (auto& Pair : Receiver.Pending)
		luaL_unref(L, LUA_REGISTRYINDEX, Pair.Value);
	for (auto& Pair : Receiver.AssetCallbacks)
		luaL_unref(L, LUA_REGISTRYINDEX, Pair.Value);
	luaL_unref(L, LUA_REGISTRYINDEX, Receiver.Self);
	Receiver = FReceiver{};
}

int FRuntime::Callback() const
{
	const auto& Call = Active->Call;
	const int* Ref = Active->Receiver.Type->Functions.Find(Call.Stage + TEXT("/") + Call.OperationId);
	if (!Ref)
		luaL_error(L, "undeclared Lua callback");
	return *Ref;
}

bool FRuntime::Dispatch(FReceiver& Receiver, const Env::FCall& Call, Env::IModCallContext& Context,
                        const Env::FEventSubscription* Subscription, Env::FReply& Reply, FString& Error)
{
	Reply = {};
	Env::FReply Result;
	FFrame Current{Receiver, Context, Call, ++Serial,
	               !Call.Service && Call.Stage != TEXT("Lifecycle") && Call.Stage != TEXT("Asset")};
	const TGuardValue Guard(Active, &Current);
	if (!Run(
	        [&]
	        {
		        if (Call.Service)
			        DeliverService(Result);
		        else if (Call.Stage == TEXT("Asset"))
			        DeliverAsset();
		        else if (Call.Stage == TEXT("Lifecycle"))
		        {
			        lua_rawgeti(L, LUA_REGISTRYINDEX, Callback());
			        lua_rawgeti(L, LUA_REGISTRYINDEX, Receiver.Self);
			        lua_call(L, 1, LUA_MULTRET);
			        if (lua_gettop(L) != 0)
				        luaL_error(L, "lifecycle callbacks cannot return values");
		        }
		        else
			        Channel(Subscription, Result);
	        },
	        Error))
	{
		Error = Receiver.Type->Class.Entry + TEXT(" / ") + Call.OperationId + TEXT(": ") + Error;
		return false;
	}
	Reply = MoveTemp(Result);
	return true;
}
} // namespace Mod::Lua
