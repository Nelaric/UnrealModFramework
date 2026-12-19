// Copyright (c) 2026 Nelaric Contributors
// The module owns a factory. A session owns the interpreter and all Lua registry references.
#include "ModLuaRuntime.h"
#include "Authoring/LuaNames.h"
#include "Modules/ModuleManager.h"

namespace Mod::Lua
{
static const Env::FExecutorId ExecutorId(TEXT("Lua"));

static bool ValidateProgram(const Env::FProgramView& Program, FString& Error)
{
	// This also runs before mounting. Do not parse or execute guest code here.
	TSet<FString> Paths;
	for (const auto& File : Program.Files)
	{
		if (!IsSourcePath(File.Path) || !IsSource(File.Bytes) || Paths.Contains(File.Path))
		{
			Error = TEXT("Expected unique UTF-8 Lua source at ") + File.Path;
			return false;
		}
		Paths.Add(File.Path);
	}
	for (const auto& Class : Program.Classes)
	{
		FString File, Alias;
		if (!Class.Entry.Split(TEXT("#"), &File, &Alias) || Alias.IsEmpty() ||
		    !Class.ClassId.Equals(TEXT("Lua/") + Class.Entry, ESearchCase::CaseSensitive) || !Paths.Contains(File) ||
		    Program.FindFile(*File).IsEmpty() ||
		    (Class.Scope == Env::EScope::GameInstance) != Alias.Equals(TEXT("ModInstance"), ESearchCase::CaseSensitive))
		{
			Error = TEXT("Invalid Lua implementation entry: ") + Class.Entry;
			return false;
		}
	}
	Error.Reset();
	return !Program.Classes.IsEmpty();
}

/// A receiver may outlive a failed activation until the host has drained the whole scope.
class FInstance final : public Env::IModInstance
{
public:
	FInstance(FRuntime& InRuntime, uint64 Id) : Runtime(InRuntime)
	{
		Receiver.Id = Id;
	}
	bool Start(const FString& Id, FString& Error)
	{
		return Runtime.Create(Receiver, Id, Error);
	}
	bool Dispatch(const Env::FCall& Call, Env::IModCallContext& Context, Env::FReply& Reply, FString& Error) override
	{
		return Runtime.Dispatch(Receiver, Call, Context, nullptr, Reply, Error);
	}
	bool DispatchSubscription(const Env::FCall& Call, Env::IModCallContext& Context,
	                          const Env::FEventSubscription& Subscription, Env::FReply& Reply, FString& Error) override
	{
		return Runtime.Dispatch(Receiver, Call, Context, &Subscription, Reply, Error);
	}
	void Close() override
	{
		Runtime.Release(Receiver);
	}

private:
	FRuntime& Runtime;
	FReceiver Receiver;
};

/// One executor per GameInstance and Mod. ModEnv releases instances before their executor.
class FExecutor final : public Env::IModExecutor
{
public:
	Env::FExecutorId GetId() const override
	{
		return ExecutorId;
	}
	bool Prepare(const Env::FProgramView& Program, FString& Error) override
	{
		if (Runtime || !ValidateProgram(Program, Error))
			return false;
		Runtime = MakeUnique<FRuntime>();
		return Runtime->Prepare(Program, Error);
	}
	bool GetCallbackOrder(const FString& Id, const Env::FCallbackDesc& Binding,
	                      Env::FCallbackOrder& Order) const override
	{
		const auto* Impl = Runtime ? Runtime->Find(Id) : nullptr;
		if (!Impl)
			return false;
		Order = Impl->Orders.FindRef(Binding.Stage + TEXT("/") + Binding.OperationId);
		return true;
	}
	bool Create(const Env::FClassDesc& Class, uint64 Id, UObject&, TUniquePtr<Env::IModInstance>& Out,
	            FString& Error) override
	{
		Out.Reset();
		if (!Runtime || Class.ExecutorId != ExecutorId)
			return false;
		auto Instance = MakeUnique<FInstance>(*Runtime, Id);
		if (!Instance->Start(Class.ClassId, Error))
			return false;
		Out = MoveTemp(Instance);
		return true;
	}
	void Close() override
	{
		Runtime.Reset();
	}

private:
	TUniquePtr<FRuntime> Runtime;
};

/// No hot-reload while a lease can still point at code in this module.
class FModLuaModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		bRegistered = Env::RegisterExecutor(
		    {ExecutorId, &ValidateProgram, []() -> TUniquePtr<Env::IModExecutor> { return MakeUnique<FExecutor>(); }});
		if (!bRegistered)
			UE_LOG(LogTemp, Error, TEXT("Could not register the Lua executor."));
	}
	bool SupportsDynamicReloading() override
	{
		return false;
	}
	void ShutdownModule() override
	{
		if (bRegistered && !Env::UnregisterExecutor(ExecutorId))
		{
			UE_LOG(LogTemp, Fatal, TEXT("Cannot unload ModLua while a session is active."));
		}
		bRegistered = false;
	}

private:
	bool bRegistered = false;
};
} // namespace Mod::Lua

IMPLEMENT_MODULE(Mod::Lua::FModLuaModule, ModLua)
