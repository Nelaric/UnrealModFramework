// Copyright (c) 2026 Nelaric Contributors
// Hook inputs and outputs are ordinary Lua values. Keep the native call's reserved result slot private.
#include "ModLuaRuntime.h"

namespace Mod::Lua
{
TArray<uint8> FRuntime::Replacement(const FLayout& Shape, int Start, int Count, bool Result)
{
	const auto& Call = Frame().Call;
	Env::FArguments Args;
	TArray<uint8> Output;
	const uint32 Slot = Shape.bNative ? FMath::Max(1u, WidthOf(Shape.Method.Result)) : Shape.Width;
	if (Result)
	{
		if (Count != 1)
			luaL_error(L, "expected a single Hook result");
		if (Shape.Method.Result == TEXT("void"))
		{
			if (!lua_isnil(L, Start))
				luaL_error(L, "unexpected result for a void operation");
			Args.Add(uint8(0));
		}
		else
			Encode(Shape.Method.Result, Start, Args, Shape.Types);
	}
	else
	{
		if (Count != Shape.Method.Inputs.Num())
			luaL_error(L, "expected all Hook parameters");
		for (int32 I = 0; I < Count; ++I)
			Encode(Shape.Method.Inputs[I].Type, Start + I, Args, Shape.Types);
	}
	if (!Args.Finish(Output))
		luaL_error(L, "invalid Hook values");
	if (Shape.bNative)
	{
		if (Result)
		{
			const TConstArrayView<uint8> Base =
			    Active->Downstream.IsEmpty() ? Call.Input : TConstArrayView<uint8>(Active->Downstream);
			Output.Insert(Base.GetData(), Shape.Width - Slot, 0);
		}
		else
			Output.Append(Call.Input.GetData() + Shape.Width - Slot, Slot);
	}
	if (Output.Num() != static_cast<int32>(Shape.Width))
		luaL_error(L, "Hook payload size mismatch");
	return Output;
}

int FRuntime::Next()
{
	auto& Current = Frame();
	const auto& Call = Current.Call;
	if (Call.Stage != TEXT("On") || !Current.Downstream.IsEmpty())
		return luaL_error(L, "Next requires an unused On callback");
	const auto& Shape = Layout(Call.OperationId);
	const auto Input = Replacement(Shape, 1, lua_gettop(L), false);
	Env::FReply Reply;
	FString Error;
	if (!Current.Context.Next({Call.OperationId, Call.SignatureId, Call.Stage, Input}, Reply, Error) ||
	    Reply.Output.Num() != static_cast<int32>(Shape.Width))
		return luaL_error(L, "Next failed: %s", TCHAR_TO_UTF8(*Error));
	Current.Downstream = MoveTemp(Reply.Output);
	if (Shape.Method.Result == TEXT("void"))
		return 0;
	TConstArrayView<uint8> Bytes = Current.Downstream;
	if (Shape.bNative)
		Bytes = Bytes.Right(WidthOf(Shape.Method.Result));
	Decode(Shape.Method.Result, Bytes, Shape.Types);
	return 1;
}

void FRuntime::Channel(const Env::FEventSubscription* Subscription, Env::FReply& Reply)
{
	const auto& Current = Frame();
	const auto& Call = Current.Call;
	const auto& Shape = Layout(Call.OperationId);
	if (Call.Input.Num() != static_cast<int32>(Shape.Width) ||
	    !Call.SignatureId.Equals(Shape.Method.Signature, ESearchCase::CaseSensitive))
		luaL_error(L, "wrong incoming channel projection");
	if (Subscription)
	{
		const auto* Event = Current.Receiver.Events.Find(Subscription->DelegateId);
		if (!Event || Event->Receipt.Pin().Get() != Subscription)
			luaL_error(L, "stale delegate");
		lua_rawgeti(L, LUA_REGISTRYINDEX, Event->Ref);
		const auto& Source = Game->Channels.FindChecked(Call.OperationId).SourceType;
		if (Source.IsEmpty())
			lua_pushnil(L);
		else
			Object(0, Source, true);
	}
	else
	{
		lua_rawgeti(L, LUA_REGISTRYINDEX, Callback());
		lua_rawgeti(L, LUA_REGISTRYINDEX, Current.Receiver.Self);
	}
	auto Input = Call.Input;
	if (Shape.bNative && Call.Stage == TEXT("Post"))
	{
		if (Shape.Method.Result != TEXT("void"))
		{
			Input = Input.Right(WidthOf(Shape.Method.Result));
			Decode(Shape.Method.Result, Input, Shape.Types);
		}
	}
	else
	{
		for (const auto& Field : Shape.Method.Inputs)
			Decode(Field.Type, Input, Shape.Types);
	}
	lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
	const int Count = lua_gettop(L);
	if (!Count)
		return;
	if (Subscription || Call.Stage == TEXT("Event"))
		luaL_error(L, "events cannot return a result");
	const bool Cancel = Count == 2 && lua_islightuserdata(L, 1) && lua_touserdata(L, 1) == &Serial;
	if (Cancel && Call.Stage != TEXT("Pre"))
		luaL_error(L, "only Pre may cancel");
	Reply.Output = Replacement(Shape, Cancel ? 2 : 1, Cancel ? 1 : Count, Cancel || Call.Stage != TEXT("Pre"));
	Reply.Action = Cancel ? Env::ECallbackAction::Cancel : Env::ECallbackAction::Replace;
}
} // namespace Mod::Lua
