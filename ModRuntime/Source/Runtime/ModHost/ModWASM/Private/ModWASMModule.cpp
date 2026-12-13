// Copyright (c) 2026 Nelaric Contributors
// Only the factory is module-scoped. ModEnv owns every execution store.
#include "ModWasmExecutor.h"
#include "ModExecutorModules.h"
#include "ModWasmProtocol.h"
#include "Modules/ModuleManager.h"

namespace Mod::Wasm
{
class FModWASMModule final : public Env::IWasmRuntime
{
public:
	bool SupportsProgram(uint32 Version, const FString& ImportModule) const override
	{
#if UMF_WITH_WASMTIME
		return bRegistered && Version == Protocol::Version &&
		       ImportModule.Equals(ANSI_TO_TCHAR(Protocol::Module), ESearchCase::CaseSensitive);
#else
		return false;
#endif
	}

	void StartupModule() override
	{
		bRegistered = Env::RegisterExecutor(Env::EExecutorKind::Wasm, &MakeExecutor);
		if (!bRegistered)
		{
			UE_LOG(LogTemp, Error, TEXT("ModWASM could not register its executor with ModEnv."));
		}
	}

	// An active factory lease may hold function addresses in this module.
	bool SupportsDynamicReloading() override
	{
		return false;
	}

	void ShutdownModule() override
	{
		if (bRegistered)
		{
			Env::UnregisterExecutor(Env::EExecutorKind::Wasm);
			bRegistered = false;
		}
	}

private:
	bool bRegistered = false;
};
} // namespace Mod::Wasm

IMPLEMENT_MODULE(Mod::Wasm::FModWASMModule, ModWASM)
