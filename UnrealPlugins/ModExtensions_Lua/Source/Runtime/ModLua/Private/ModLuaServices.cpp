// Copyright (c) 2026 Nelaric Contributors
// Service proxies retain only a registration number. Every invocation and completion is authorized by ModEnv.
#include "ModLuaRuntime.h"

namespace Mod::Lua
{
namespace
{
using Env::EServiceOperation;
const Env::FServiceDesc& Resolve(lua_State* L, const FReceiver& Receiver, const FString& Name, bool bProvider)
{
	const auto& Type = Receiver.Type->Class;
	const auto& Items = bProvider ? Type.Services : Type.Imports;
	const auto* Found = Items.FindByPredicate([&](const auto& Item)
	                                          { return Item && Item->Name.Equals(Name, ESearchCase::CaseSensitive); });
	if (!Found)
		luaL_error(L, "undeclared service: %s", TCHAR_TO_UTF8(*Name));
	return **Found;
}

const Env::FOperationDesc& MethodFor(lua_State* L, const Env::FServiceDesc& Service, const FString& Name)
{
	const auto* Method = Service.FindMethod(Name);
	if (!Method)
		luaL_error(L, "unknown service method: %s", TCHAR_TO_UTF8(*Name));
	return *Method;
}

uint64 ReadId(lua_State* L, const Env::FReply& Reply)
{
	uint64 Value = 0;
	if (!Env::FArguments::Read(Reply.Output, Value) || !Value)
		luaL_error(L, "invalid service identity");
	return Value;
}
} // namespace

int FRuntime::Service()
{
	auto& Receiver = Frame().Receiver;
	const auto Op = String(L, lua_upvalueindex(1));
	if (Op == TEXT("CancelRequest"))
	{
		const uint64 Id = static_cast<uint64>(luaL_checkinteger(L, 1));
		if (!Receiver.Pending.Contains(Id))
			return luaL_error(L, "unknown pending request");
		const Env::FServiceMessage Message{EServiceOperation::Cancel, {}, Id};
		Invoke({TEXT("Cancel"), TEXT("umf.sdk.v1"), TEXT("Service"), {}, nullptr, &Message});
		return 0;
	}
	const bool bWithdraw = Op == TEXT("Withdraw");
	const auto& Schema = Resolve(L, Receiver, String(L, 1), bWithdraw);
	const Env::FServiceMessage Message{bWithdraw ? EServiceOperation::Withdraw : EServiceOperation::Acquire, {}, 0};
	auto Reply = Invoke({Schema.Name, Schema.Signature, TEXT("Service"), {}, nullptr, &Message});
	if (bWithdraw)
		return 0;
	const uint64 Handle = ReadId(L, Reply);
	lua_createtable(L, 0, Schema.Methods.Num());
	for (const auto& Item : Schema.Methods)
	{
		Push(L, Schema.Name);
		Push(L, Item.Name);
		lua_pushinteger(L, static_cast<lua_Integer>(Receiver.Id));
		lua_pushinteger(L, static_cast<lua_Integer>(Handle));
		lua_pushvalue(L, -5);
		lua_pushcclosure(L, [](lua_State* State) { return Get(State).CallService(); }, 5);
		lua_setfield(L, -2, TCHAR_TO_UTF8(*Item.Name));
	}
	return 1;
}

int FRuntime::CallService()
{
	auto& Receiver = Frame().Receiver;
	if (Receiver.Id != static_cast<uint64>(lua_tointeger(L, lua_upvalueindex(3))) ||
	    !lua_rawequal(L, 1, lua_upvalueindex(5)))
		return luaL_error(L, "invalid service receiver");
	const auto& Schema = Resolve(L, Receiver, String(L, lua_upvalueindex(1)), false);
	const auto& Desc = MethodFor(L, Schema, String(L, lua_upvalueindex(2)));
	const int Count = Desc.Inputs.Num();
	if (lua_gettop(L) != 1 + Count + int(Desc.bAsync))
		return luaL_error(L, "incorrect service argument count");
	if (Desc.bAsync)
		luaL_checktype(L, Count + 2, LUA_TFUNCTION);
	Env::FArguments Args;
	for (int I = 0; I < Count; ++I)
		Encode(Desc.Inputs[I].Type, I + 2, Args, Schema);
	TArray<uint8> Input;
	if (!Args.Finish(Input))
		return luaL_error(L, "invalid service parameters");
	Env::FServiceMessage Message{EServiceOperation::Invoke, Desc.Name, 0};
	Message.Target.Value = static_cast<uint64>(lua_tointeger(L, lua_upvalueindex(4)));
	const auto Reply = Invoke({Schema.Name, Desc.Signature, TEXT("Service"), Input, nullptr, &Message});
	if (Desc.bAsync)
	{
		const uint64 Ticket = ReadId(L, Reply);
		Receiver.Pending.Add(Ticket, luaL_ref(L, LUA_REGISTRYINDEX));
		lua_pushinteger(L, static_cast<lua_Integer>(Ticket));
		return 1;
	}
	TConstArrayView<uint8> Bytes = Reply.Output;
	Decode(Desc.Result, Bytes, Schema);
	if (!Bytes.IsEmpty())
		return luaL_error(L, "trailing service bytes");
	return Desc.Result == TEXT("void") ? 0 : 1;
}

int FRuntime::Respond()
{
	const auto& Receiver = Frame().Receiver;
	if (Receiver.Id != static_cast<uint64>(lua_tointeger(L, lua_upvalueindex(3))))
		return luaL_error(L, "invalid completion receiver");
	const auto& Schema = Resolve(L, Receiver, String(L, lua_upvalueindex(1)), true);
	const auto& Desc = MethodFor(L, Schema, String(L, lua_upvalueindex(2)));
	const bool bFail = lua_toboolean(L, 2) != 0;
	const uint64 Id = static_cast<uint64>(lua_tointeger(L, lua_upvalueindex(4)));
	if (!Id)
		return luaL_error(L, "completion already used");
	Env::FArguments Args;
	if (!bFail && Desc.Result != TEXT("void"))
		Encode(Desc.Result, 1, Args, Schema);
	TArray<uint8> Input;
	if (!Args.Finish(Input))
		return luaL_error(L, "invalid async result");
	lua_pushinteger(L, 0);
	lua_replace(L, lua_upvalueindex(4));
	const Env::FServiceMessage Message{bFail ? EServiceOperation::Fail : EServiceOperation::Complete, Desc.Name, Id};
	Invoke({Schema.Name, Desc.Signature, TEXT("Service"), Input, nullptr, &Message});
	return 0;
}

void FRuntime::DeliverService(Env::FReply& Reply)
{
	auto& Current = Frame();
	auto& Receiver = Current.Receiver;
	const auto& Call = Current.Call;
	const auto& Message = *Call.Service;
	const bool bProvider = Message.Operation == EServiceOperation::Invoke;
	const auto& Schema = Resolve(L, Receiver, Call.OperationId, bProvider);
	const auto& Desc = MethodFor(L, Schema, Message.Method);
	if (!Desc.Signature.Equals(Call.SignatureId, ESearchCase::CaseSensitive))
		luaL_error(L, "service signature mismatch");
	auto Bytes = Call.Input;
	if (!bProvider)
	{
		int Ref;
		if (!Receiver.Pending.RemoveAndCopyValue(Message.Ticket, Ref))
			luaL_error(L, "expired service completion");
		lua_rawgeti(L, LUA_REGISTRYINDEX, Ref);
		luaL_unref(L, LUA_REGISTRYINDEX, Ref);
		const bool bFailed = Message.Operation == EServiceOperation::Failure;
		if (bFailed || Desc.Result == TEXT("void"))
			lua_pushnil(L);
		else
			Decode(Desc.Result, Bytes, Schema);
		lua_pushboolean(L, bFailed);
		lua_call(L, 2, 0);
		return;
	}
	const int* Ref = Receiver.Type->Functions.Find(TEXT("Service/") + Schema.Name + TEXT("/") + Desc.Name);
	if (!Ref)
		luaL_error(L, "unbound service method");
	lua_rawgeti(L, LUA_REGISTRYINDEX, *Ref);
	lua_rawgeti(L, LUA_REGISTRYINDEX, Receiver.Self);
	for (const auto& Field : Desc.Inputs)
		Decode(Field.Type, Bytes, Schema);
	if (!Bytes.IsEmpty())
		luaL_error(L, "trailing service arguments");
	if (Desc.bAsync)
	{
		luaL_checkstack(L, 5, "async service");
		Push(L, Schema.Name);
		Push(L, Desc.Name);
		lua_pushinteger(L, static_cast<lua_Integer>(Receiver.Id));
		lua_pushinteger(L, static_cast<lua_Integer>(Message.Ticket));
		lua_pushcclosure(L, [](lua_State* State) { return Get(State).Respond(); }, 4);
	}
	lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
	const int Expected = Desc.bAsync || Desc.Result == TEXT("void") ? 0 : 1;
	if (lua_gettop(L) != Expected)
		luaL_error(L, "incorrect service result count");
	if (Expected)
	{
		Env::FArguments Result;
		Encode(Desc.Result, 1, Result, Schema);
		if (!Result.Finish(Reply.Output))
			luaL_error(L, "invalid service result");
	}
}
} // namespace Mod::Lua
