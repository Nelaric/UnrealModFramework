// Copyright (c) 2026 Nelaric Contributors
// Only the factory is module-scoped. ModEnv owns every execution store.
#include "ModWasmExecutor.h"
#include "ModWasmProgram.h"
#include "Containers/StringConv.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"

namespace Mod::Wasm
{
bool ValidateProgram(const Env::FProgramView& Program, FString& Error)
{
#if UMF_WITH_WASMTIME
	const auto Metadata = Program.FindFile(TEXT("Program.json"));
	const auto Bytes = Program.FindFile(TEXT("Main.wasm"));
	Error = TEXT("Expected Main.wasm and its wasm32 v1 import contract in Program.json.");
	if (Program.Files.Num() != 2 || Metadata.IsEmpty() || Metadata.Num() > 1024 || Metadata.Contains(0))
	{
		return false;
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Metadata.GetData()), Metadata.Num());
	const auto Reader = TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get()));
	TSharedPtr<FJsonObject> Descriptor;
	FString Target, Module;
	double Version = 0;
	if (!FJsonSerializer::Deserialize(Reader, Descriptor) || !Descriptor || Descriptor->Values.Num() != 3 ||
	    !Descriptor->TryGetStringField(TEXT("target"), Target) ||
	    !Target.Equals(TEXT("wasm32"), ESearchCase::CaseSensitive) ||
	    !Descriptor->TryGetStringField(TEXT("module"), Module) ||
	    !Module.Equals(ANSI_TO_TCHAR(Protocol::Module), ESearchCase::CaseSensitive) ||
	    !Descriptor->HasTypedField<EJson::Number>(TEXT("abiVersion")) ||
	    !Descriptor->TryGetNumberField(TEXT("abiVersion"), Version) || Version != Protocol::Version)
	{
		return false;
	}
	for (const auto& Class : Program.Classes)
	{
		if (!Class.Entry.StartsWith(ANSI_TO_TCHAR(Protocol::FactoryPrefix), ESearchCase::CaseSensitive))
		{
			Error = TEXT("Invalid Wasm factory entry: ") + Class.Entry;
			return false;
		}
	}
	return CheckModule(Bytes, Error);
#else
	Error = TEXT("This game was built without Wasmtime.");
	return false;
#endif
}

class FModWASMModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		bRegistered = Env::RegisterExecutor({ExecutorId, &ValidateProgram, &MakeExecutor});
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
			if (!Env::UnregisterExecutor(ExecutorId))
			{
				UE_LOG(LogTemp, Fatal, TEXT("ModWASM cannot unload with active leases."));
			}
			bRegistered = false;
		}
	}

private:
	bool bRegistered = false;
};
} // namespace Mod::Wasm

IMPLEMENT_MODULE(Mod::Wasm::FModWASMModule, ModWASM)
