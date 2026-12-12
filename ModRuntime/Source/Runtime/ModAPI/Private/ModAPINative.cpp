// Copyright (c) 2026 Nelaric Contributors
// Tracks native context and object tokens, and resolves them to scoped views.
#include "ModAPINative.h"

#include "ModAPIRegistryState.h"
#include "UObject/Class.h"

namespace Mod::API
{
namespace
{
using Private::CallerAlive;
using Private::CheckBinding;
using Private::FindActiveProvider;
using Private::FindActiveType;
using Private::MakeBinding;
using Private::SelectProviderScope;

struct FNativeContextState
{
	TSharedPtr<FRegistryState> Registry;
	TSharedPtr<FCallerState> Caller;
	uint64 ScopeToken = 0;
	TMap<uint64, FObjectBinding> Objects;
	TMap<FName, FObjectBinding> DefaultProviders;
};

TMap<uint64, FNativeContextState> NativeContexts;
TMap<TPair<FString, FString>, void*>& GetNativeQueries()
{
	// Generated registrations can be destroyed after ordinary static storage.
	static auto* Queries = new TMap<TPair<FString, FString>, void*>();
	return *Queries;
}
uint64 NextNativeToken = 1;

uint64 AllocateNativeToken()
{
	// Tokens are never recycled, including across registry lifetimes.
	return NextNativeToken == MAX_uint64 ? 0 : NextNativeToken++;
}

FNativeContextState* FindNativeContext(uint64 Context)
{
	FNativeContextState* ContextState = NativeContexts.Find(Context);
	if (ContextState && !CallerAlive(ContextState->Registry, ContextState->Caller))
	{
		NativeContexts.Remove(Context);
		return nullptr;
	}
	return ContextState;
}

// A handle to a Blueprint view can also resolve a strictly inherited view.
const TSharedPtr<FTypeState>* FindBlueprintBaseView(const FRegistryState& Registry, const FBindingState& Binding,
                                                    FName TypeId, const TCHAR* Signature)
{
	const auto& Derived = Binding.Type->Descriptor.BlueprintClass;
	const auto* BaseType = FindActiveType(Registry, TypeId);
	if (Derived.IsNull() || !BaseType || (*BaseType)->Descriptor.Scope != EScope::World ||
	    (*BaseType)->Descriptor.Signature != Signature)
	{
		return nullptr;
	}
	const auto* DerivedClass = Derived.ResolveClass();
	const auto& Base = (*BaseType)->Descriptor;
	const auto* BaseClass = Base.Class ? Base.Class : Base.BlueprintClass.ResolveClass();
	return DerivedClass && BaseClass && DerivedClass != BaseClass && DerivedClass->IsChildOf(BaseClass) ? BaseType
	                                                                                                    : nullptr;
}

} // namespace

void Private::PruneNativeContexts()
{
	for (auto It = NativeContexts.CreateIterator(); It; ++It)
	{
		if (!CallerAlive(It.Value().Registry, It.Value().Caller))
		{
			It.RemoveCurrent();
		}
	}
}

void FNativeAccess::StoreHostQuery(const TCHAR* Module, const TCHAR* Symbol, void* Query)
{
	check(IsInGameThread());
	GetNativeQueries().Add(TPair<FString, FString>(Module, Symbol), Query);
}

void* FNativeAccess::FindHostQuery(const TCHAR* Module, const TCHAR* Symbol)
{
	return IsInGameThread() ? GetNativeQueries().FindRef(TPair<FString, FString>(Module, Symbol)) : nullptr;
}

void FNativeAccess::ForgetHostQueries(const TCHAR* Module)
{
	check(IsInGameThread());
	for (auto Iter = GetNativeQueries().CreateIterator(); Iter; ++Iter)
	{
		if (Iter.Key().Key == Module)
		{
			Iter.RemoveCurrent();
		}
	}
}

TModResult<FObjectBinding> FNativeAccess::ResolveAnyObject(uint64 Context, uint64 Object)
{
	using FResult = TModResult<FObjectBinding>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	const auto* ContextState = FindNativeContext(Context);
	const auto* Binding = ContextState ? ContextState->Objects.Find(Object) : nullptr;
	if (const EError Error = CheckBinding(Binding ? Binding->State : nullptr); Error != EError::None)
	{
		return FResult::Failure(Error);
	}
	return FResult::Success(*Binding);
}

bool FNativeAccess::OwnsContext(uint64 Context, const FCaller& Caller)
{
	const auto* ContextState = IsInGameThread() ? FindNativeContext(Context) : nullptr;
	return ContextState && ContextState->Caller == Caller.State;
}

bool FNativeAccess::ReadSDKObjectPath(uint64 Context, uint64 Object, bool bWritable, FString& OutPath)
{
	OutPath.Reset();
	const auto Result = ResolveAnyObject(Context, Object);
	if (!Result.IsSuccess() || (bWritable && Result.GetValue().State->bReadOnly))
	{
		return false;
	}
	OutPath = Result.GetValue().State->Object->GetPathName();
	return true;
}

bool FNativeAccess::MatchesObject(uint64 Context, uint64 Object, const UObject& Source)
{
	const auto Binding = ResolveAnyObject(Context, Object);
	return Binding.IsSuccess() && Binding.GetValue().State->Object.Get() == &Source;
}

TModResult<const UObject*> FNativeAccess::ReadPayloadObject(const FObjectBinding& Binding)
{
	using FResult = TModResult<const UObject*>;
	if (const auto Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return FResult::Failure(Error);
	}
	return Binding.State->bBorrowed ? FResult::Success(Binding.State->Object.Get())
	                                : FResult::Failure(EError::ReadOnly);
}

TModResult<FNativeContext> FNativeAccess::Open(FRegistry& Registry, const FCaller& Caller, bool bExposeScope)
{
	if (!IsInGameThread())
	{
		return TModResult<FNativeContext>::Failure(EError::WrongThread);
	}
	Private::PruneNativeContexts();
	if (!CallerAlive(Registry.State, Caller.State))
	{
		return TModResult<FNativeContext>::Failure(EError::BindingExpired);
	}
	const uint64 Context = AllocateNativeToken();
	const uint64 Scope = AllocateNativeToken();
	if (!Context || !Scope)
	{
		return TModResult<FNativeContext>::Failure(EError::InvalidArgument);
	}
	FNativeContextState ContextState;
	ContextState.Registry = Registry.State;
	ContextState.Caller = Caller.State;
	ContextState.ScopeToken = bExposeScope ? Scope : 0;
	NativeContexts.Add(Context, MoveTemp(ContextState));
	return TModResult<FNativeContext>::Success({Context, bExposeScope ? Scope : 0});
}

TModResult<void> FNativeAccess::Close(uint64 Context)
{
	if (!IsInGameThread())
	{
		return TModResult<void>::Failure(EError::WrongThread);
	}
	return NativeContexts.Remove(Context) ? TModResult<void>::Success()
	                                      : TModResult<void>::Failure(EError::BindingExpired);
}

TModResult<FObjectBinding> FNativeAccess::Resolve(uint64 Context, uint64 Target, FName TypeId, const TCHAR* Signature)
{
	using FResult = TModResult<FObjectBinding>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	auto* ContextState = FindNativeContext(Context);
	if (!ContextState || !Target)
	{
		return FResult::Failure(EError::BindingExpired);
	}

	const bool bScopeToken = Target == ContextState->ScopeToken;
	// Object tokens resolve only in their publishing context. A scope token
	// can cache an explicit default provider for each requested type.
	auto* Binding = bScopeToken ? ContextState->DefaultProviders.Find(TypeId) : ContextState->Objects.Find(Target);
	if (bScopeToken && !Binding)
	{
		const auto* Type = FindActiveType(*ContextState->Registry, TypeId);
		if (!Type)
		{
			return FResult::Failure(EError::NotRegistered);
		}
		const auto Scope = SelectProviderScope((*Type)->Descriptor.Scope, ContextState->Caller->Scope);
		if (const auto Provider = FindActiveProvider(*ContextState->Registry, NAME_None, *Type, Scope))
		{
			FObjectBinding ProviderBinding;
			ProviderBinding.State = MakeBinding(ContextState->Registry, ContextState->Caller, Scope, *Type,
			                                    Provider->Object.Get(), Provider);
			Binding = &ContextState->DefaultProviders.Add(TypeId, MoveTemp(ProviderBinding));
		}
	}
	if (!Binding)
	{
		return FResult::Failure(EError::NotRegistered);
	}

	const auto Calls = Binding->ResolveCalls(TypeId, Signature);
	if (Calls.IsSuccess())
	{
		return FResult::Success(*Binding);
	}
	if (Calls.GetError() != EError::SignatureMismatch || bScopeToken ||
	    Binding->State->Type->Descriptor.TypeId == TypeId)
	{
		return FResult::Failure(Calls.GetError());
	}

	const auto* BaseType = FindBlueprintBaseView(*ContextState->Registry, *Binding->State, TypeId, Signature);
	if (!BaseType)
	{
		return FResult::Failure(EError::SignatureMismatch);
	}
	FObjectBinding BaseBinding;
	BaseBinding.State = MakeShared<FBindingState>(*Binding->State);
	BaseBinding.State->Type = *BaseType;
	const auto BaseCalls = BaseBinding.ResolveCalls(TypeId, Signature);
	return BaseCalls.IsSuccess() ? FResult::Success(MoveTemp(BaseBinding)) : FResult::Failure(BaseCalls.GetError());
}

TModResult<FObjectBinding> FNativeAccess::ResolveObject(uint64 Context, uint64 Target, FName TypeId,
                                                        const TCHAR* Signature)
{
	using FResult = TModResult<FObjectBinding>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	FNativeContextState* ContextState = FindNativeContext(Context);
	if (!ContextState)
	{
		return FResult::Failure(EError::BindingExpired);
	}
	const FObjectBinding* Binding = ContextState->Objects.Find(Target);
	if (!Binding)
	{
		return FResult::Failure(EError::NotRegistered);
	}
	auto Calls = Binding->ResolveCalls(TypeId, Signature);
	return Calls.IsSuccess() ? FResult::Success(*Binding) : FResult::Failure(Calls.GetError());
}

TModResult<uint64> FNativeAccess::Publish(uint64 Context, FObjectBinding Binding)
{
	if (!IsInGameThread())
	{
		return TModResult<uint64>::Failure(EError::WrongThread);
	}
	FNativeContextState* ContextState = FindNativeContext(Context);
	if (!ContextState || !Binding.State || Binding.State->Caller != ContextState->Caller ||
	    Binding.State->Registry != ContextState->Registry)
	{
		return TModResult<uint64>::Failure(EError::ScopeMismatch);
	}
	if (const EError Error = CheckBinding(Binding.State); Error != EError::None)
	{
		return TModResult<uint64>::Failure(Error);
	}
	for (auto It = ContextState->Objects.CreateIterator(); It; ++It)
	{
		const auto& Existing = It.Value().State;
		if (CheckBinding(Existing) != EError::None)
		{
			It.RemoveCurrent();
		}
		else if (Existing->Object == Binding.State->Object && Existing->Type == Binding.State->Type &&
		         Existing->bBorrowed == Binding.State->bBorrowed &&
		         Existing->bWorldOwned == Binding.State->bWorldOwned &&
		         (!Existing->bBorrowed || Existing->BorrowLifetime.Pin() == Binding.State->BorrowLifetime.Pin()) &&
		         Existing->Scope == Binding.State->Scope && Existing->Provider == Binding.State->Provider &&
		         Existing->bReadOnly == Binding.State->bReadOnly)
		{
			return TModResult<uint64>::Success(It.Key());
		}
	}
	const uint64 Token = AllocateNativeToken();
	if (!Token)
	{
		return TModResult<uint64>::Failure(EError::InvalidArgument);
	}
	ContextState->Objects.Add(Token, MoveTemp(Binding));
	return TModResult<uint64>::Success(Token);
}

TModResult<void> FNativeAccess::Release(uint64 Context, uint64 Object)
{
	if (!IsInGameThread())
	{
		return TModResult<void>::Failure(EError::WrongThread);
	}
	FNativeContextState* ContextState = FindNativeContext(Context);
	return ContextState && ContextState->Objects.Remove(Object) ? TModResult<void>::Success()
	                                                            : TModResult<void>::Failure(EError::BindingExpired);
}
} // namespace Mod::API
