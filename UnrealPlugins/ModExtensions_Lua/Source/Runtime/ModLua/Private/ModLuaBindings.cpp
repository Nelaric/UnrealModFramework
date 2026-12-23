// Copyright (c) 2026 Nelaric Contributors
// Resolve only game-published methods. All calls re-enter the current host frame for access and lifetime checks.
#include "ModLuaRuntime.h"
#include "Authoring/LuaNames.h"

namespace Mod::Lua
{
Env::FReply FRuntime::Invoke(const Env::FCall& Call)
{
	Env::FReply Reply;
	FString Error;
	if (!Frame().Context.Invoke(Call, Reply, Error))
		luaL_error(L, "%s: %s", TCHAR_TO_UTF8(*Call.OperationId), TCHAR_TO_UTF8(*Error));
	return Reply;
}

int FRuntime::Lookup()
{
	const auto Kind = lua_tointeger(L, lua_upvalueindex(1));
	if (Kind == 1)
	{
		lua_pushvalue(L, 2);
		lua_rawget(L, lua_upvalueindex(2));
		if (!lua_isnil(L, -1))
			return 1;
		lua_pop(L, 1);
	}
	if (!Active || Loading || !Game || lua_type(L, 2) != LUA_TSTRING)
		return 0;
	const FString Key = String(L, 2);
	FString Type;
	if (Kind == 2)
	{
		Token(1);
		lua_getiuservalue(L, 1, 1);
		Type = String(L, -1);
		lua_pop(L, 1);
	}
	else if (Active->bSource)
	{
		const auto* Source = Game->Channels.Find(Active->Call.OperationId);
		if (Source)
			Type =
			    Active->Call.Stage == TEXT("Delegate") ? Source->SourceType : Active->Receiver.Type->Class.ParentTypeId;
	}
	const Env::FGameOperation* Match = nullptr;
	for (const auto& Pair : Game->Operations)
	{
		const auto& Candidate = Pair.Value;
		if (!Candidate.Method.Name.Equals(Key, ESearchCase::CaseSensitive))
			continue;
		if (Candidate.TargetType.IsEmpty() ? Kind != 0 : !Supports(*Game, Type, Candidate.TargetType))
			continue;
		if (Match && Match->TargetType == Type && Candidate.TargetType != Type)
			continue;
		if (Match && Match->TargetType != Type && Candidate.TargetType != Type)
			return luaL_error(L, "ambiguous inherited method");
		Match = &Candidate;
	}
	if (!Match)
		return 0;
	Push(L, Match->Method.Id);
	lua_pushinteger(L, Kind);
	lua_pushinteger(L, static_cast<lua_Integer>(Active->Serial));
	lua_pushvalue(L, 1);
	lua_pushcclosure(L, [](lua_State* State) { return Get(State).Method(); }, 4);
	return 1;
}

int FRuntime::Method()
{
	const auto& Current = Frame();
	if (static_cast<uint64>(lua_tointeger(L, lua_upvalueindex(3))) != Current.Serial)
		return luaL_error(L, "expired method binding");
	const auto Kind = lua_tointeger(L, lua_upvalueindex(2));
	const int Start = Kind == 0 ? 1 : 2;
	if (Kind && !lua_rawequal(L, 1, lua_upvalueindex(4)))
		return luaL_error(L, "use : to call a bound method");
	if (Kind == 1)
	{
		lua_rawgeti(L, LUA_REGISTRYINDEX, Current.Receiver.Self);
		if (!lua_rawequal(L, 1, -1))
			return luaL_error(L, "inactive self");
		lua_pop(L, 1);
	}
	const auto& Op = Game->Operations.FindChecked(String(L, lua_upvalueindex(1))).Method;
	if (lua_gettop(L) - Start + 1 != Op.Inputs.Num())
		return luaL_error(L, "incorrect argument count for %s", TCHAR_TO_UTF8(*Op.Name));
	Env::FArguments Args(Kind == 2 ? Token(1) : 0);
	for (int32 I = 0; I < Op.Inputs.Num(); ++I)
		Encode(Op.Inputs[I].Type, Start + I, Args, {});
	TArray<uint8> Data;
	if (!Args.Finish(Data))
		return luaL_error(L, "invalid API arguments");
	const auto Result = Invoke({Op.Id, Op.Signature, TEXT("API"), Data});
	TConstArrayView<uint8> Bytes = Result.Output;
	Decode(Op.Result, Bytes, {});
	if (!Bytes.IsEmpty())
		return luaL_error(L, "trailing API result");
	return Op.Result == TEXT("void") ? 0 : 1;
}

int FRuntime::Library()
{
	const FString Name = String(L, lua_upvalueindex(1));
	if (Name.EndsWith(TEXT("Ref")))
		return AssetReference(Name);
	if (Name == TEXT("CancelAssetRequest"))
		return CancelAsset();
	// The author adapter publishes literal service declarations. The host validates implementations independently.
	if (Name == TEXT("Provide"))
	{
		if (!Loading)
			return luaL_error(L, "declare services at module scope");
		return 0;
	}
	const auto& Current = Frame();
	if (Name == TEXT("Service") || Name == TEXT("Withdraw") || Name == TEXT("CancelRequest"))
		return Service();
	if (Name == TEXT("Next"))
		return Next();
	if (Name == TEXT("Cancel"))
	{
		if (Current.Call.Stage != TEXT("Pre") || lua_gettop(L) > 1)
			return luaL_error(L, "Cancel requires an active Pre Hook");
		lua_settop(L, 1);
		lua_pushlightuserdata(L, &Serial);
		lua_insert(L, 1);
		return 2;
	}
	if (Name == TEXT("Source"))
	{
		const auto* Source = Current.bSource && Game ? Game->Channels.Find(Current.Call.OperationId) : nullptr;
		if (!Source || Source->SourceType.IsEmpty())
			return luaL_error(L, "no published source in this callback");
		Object(0, Source->SourceType, true);
		return 1;
	}
	if (Name == TEXT("Subscribe") || Name == TEXT("Unsubscribe"))
		return Subscribe(Name == TEXT("Unsubscribe"));
	const FString Signature = TEXT("umf.sdk.v1");
	if (Name == TEXT("Log"))
	{
		const FString Text = String(L, 1, 4096);
		const FTCHARToUTF8 Line(*Text);
		Invoke({Name, Signature, TEXT("SDK"), {reinterpret_cast<const uint8*>(Line.Get()), Line.Length()}});
		return 0;
	}
	Env::FArguments Args;
	FString Type;
	const bool bReference = Name.EndsWith(TEXT("Reference"));
	if (bReference)
		Args.Add(Token(1));
	else
	{
		Args.AddText(String(L, 1));
		const FString Alias = String(L, 2);
		Type = Game ? ParentId(*Game, Alias) : FString();
		if (Type.IsEmpty())
			return luaL_error(L, "unknown SDK type");
		Args.AddText(Type);
	}
	TArray<uint8> Bytes;
	if (!Args.Finish(Bytes))
		return luaL_error(L, "invalid SDK arguments");
	const auto Reply = Invoke({Name, Signature, TEXT("SDK"), Bytes});
	if (Name == TEXT("ValidateReference"))
	{
		lua_pushboolean(L, Reply.Output.Num() == 1 && Reply.Output[0] != 0);
		return 1;
	}
	if (bReference)
		return 0;
	uint64 Value = 0;
	if (!Env::FArguments::Read(Reply.Output, Value))
		return luaL_error(L, "invalid object reply");
	Object(Value, Type);
	return 1;
}

int FRuntime::Subscribe(bool Remove)
{
	auto& Receiver = Frame().Receiver;
	for (auto It = Receiver.Events.CreateIterator(); It; ++It)
	{
		if (!It.Value().Receipt.IsValid())
		{
			luaL_unref(L, LUA_REGISTRYINDEX, It.Value().Ref);
			It.RemoveCurrent();
		}
	}
	Env::FEventRequest Event;
	if (Remove)
	{
		const auto Id = luaL_checkinteger(L, 1);
		if (Id <= 0 || Id > MAX_uint32 || !Receiver.Events.Contains(static_cast<uint32>(Id)))
			return luaL_error(L, "expired subscription");
		Event.DelegateId = static_cast<uint32>(Id);
	}
	else
	{
		luaL_checktype(L, 2, LUA_TFUNCTION);
		const FString Name = String(L, 1);
		const auto* ChannelDesc = Game ? FindEvent(*Game, Name) : nullptr;
		if (!ChannelDesc || Receiver.LastDelegate == MAX_uint32)
			return luaL_error(L, "unknown event or exhausted delegate IDs");
		Event.DelegateId = ++Receiver.LastDelegate;
		Event.OperationId = ChannelDesc->Id;
		Event.SignatureId = ChannelDesc->Signature;
		Event.Width = Layout(Event.OperationId).Width;
	}
	const auto Result =
	    Invoke({Remove ? TEXT("Unsubscribe") : TEXT("Subscribe"), TEXT("umf.sdk.v1"), TEXT("SDK"), {}, &Event});
	if (Remove)
	{
		FDelegateRef Previous;
		if (Receiver.Events.RemoveAndCopyValue(Event.DelegateId, Previous))
			luaL_unref(L, LUA_REGISTRYINDEX, Previous.Ref);
		return 0;
	}
	if (!Result.Subscription.IsValid())
		return luaL_error(L, "expired registration");
	lua_pushvalue(L, 2);
	Receiver.Events.Add(Event.DelegateId, FDelegateRef{luaL_ref(L, LUA_REGISTRYINDEX), Result.Subscription});
	lua_pushinteger(L, Event.DelegateId);
	return 1;
}
} // namespace Mod::Lua
