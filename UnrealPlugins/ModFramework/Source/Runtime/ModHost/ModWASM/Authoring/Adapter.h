// Copyright (c) 2026 Nelaric Contributors
/** @file Adapter.h
 * @brief C++ to Wasm authoring projection. Compiled only in the generated
 * author editor.
 */
#pragma once

#include "Packaging/ModAuthoring.h"
#include "Packaging/ModNativeCompile.h"
#include "Packaging/ModNativeSources.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"

namespace Mod::Editor
{
/** @brief Prepare a single shared guest module for all C++ implementations
 * of the Mod.
 */
class FWasmAuthoring final : public IModAuthoring
{
public:
	/** @brief Prepare C++ declarations and SDK resources for the compiler.
	 * @param Error Receives a diagnostic on failure.
	 * @param Job Shared SDK inputs and declarations for this executor.
	 * @return True if the source inventory was collected.
	 */
	bool Collect(FModAuthoringJob& Job, FString& Error) override
	{
		if (!PrepareModNativeSources(Job.SDK, Job.Work, Job.Services, Native, Job.Inventory, Error))
		{
			return false;
		}
		if (!Native.Implementations.IsEmpty())
		{
			Job.Classes.Append(Native.Implementations);
			Job.Requirements = DeclareNativeContracts(Native, Job.Settings);
			Job.Requirements->RemoveField(TEXT("implementations"));
		}
		return true;
	}

	/// @copydoc IModAuthoring::CollectAssetReferences
	bool CollectAssetReferences(const FString& SDK, FAssetReferences& Out, FString& Error) override
	{
		return CollectNativeAssetReferences(SDK, Native, Out, Error);
	}

	/// @copydoc IModAuthoring::AssetExpression
	FString AssetExpression(const FAssetReference& Ref, const TCHAR* Prefix) const override
	{
		return FString::Printf(TEXT("TMod%s%sRef<class %s%s>{\"%s\"}"), Ref.bSoft ? TEXT("Soft") : TEXT(""),
		                       Ref.bClass ? TEXT("Class") : TEXT("Object"), Prefix, *Ref.Type, *Ref.Source);
	}

	/** @brief Build the shared guest module and its runtime descriptor.
	 * @param Error Receives a diagnostic on failure.
	 * @param Files Receives the emitted logical files and their bytes.
	 * @param Job Shared SDK inputs and declarations for this executor.
	 * @return True if the guest files are ready for packaging.
	 */
	bool Compile(FModAuthoringJob& Job, TArray<FProgramOutput>& Files, FString& Error) override
	{
		if (Native.Implementations.IsEmpty())
		{
			return true;
		}
		FString Module;
		if (!WriteServiceHeaders(Job.Services, Native.Generated, Error) ||
		    !CompileModWasm(Native, Job.SDK, Job.Work, Job.Deadline, Module, Error))
		{
			return false;
		}
		if (!CollectWasmFiles(Job.Settings, Module, Files))
		{
			Error = TEXT("Invalid Wasm module or unsupported SDK protocol.");
			return false;
		}
		return true;
	}

private:
	FModNativeSources Native;

	static bool CollectWasmFiles(const FJsonObject& Settings, const FString& ModulePath, TArray<FProgramOutput>& Files)
	{
		const TSharedPtr<FJsonObject>* Wasm = nullptr;
		FString Target, Module;
		double Version = 0;
		if (!Settings.TryGetObjectField(TEXT("wasm"), Wasm) || !*Wasm ||
		    !PackageWire::ReadToken(**Wasm, TEXT("target"), Target) ||
		    !PackageWire::ReadToken(**Wasm, TEXT("module"), Module) ||
		    !(*Wasm)->HasTypedField<EJson::Number>(TEXT("version")) ||
		    !(*Wasm)->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
		    !Target.Equals(TEXT("wasm32"), ESearchCase::CaseSensitive) ||
		    !Module.Equals(TEXT("umf.v1"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		// Store only the runtime descriptor. Author tool locations stay outside the archive.
		const auto Program = MakeShared<FJsonObject>();
		Program->SetStringField(TEXT("target"), Target);
		Program->SetNumberField(TEXT("abiVersion"), Version);
		Program->SetStringField(TEXT("module"), Module);
		const FString Json = PackageJson(Program);
		const FTCHARToUTF8 Descriptor(*Json);
		auto& Metadata = Files.AddDefaulted_GetRef();
		Metadata.Path = TEXT("Program.json");
		Metadata.Bytes.Append(reinterpret_cast<const uint8*>(Descriptor.Get()), Descriptor.Length());

		auto& Code = Files.AddDefaulted_GetRef();
		Code.Path = TEXT("Main.wasm");
		constexpr uint8 Magic[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
		return IFileManager::Get().FileSize(*ModulePath) <= PackageWire::MaxProgramBytes &&
		       FFileHelper::LoadFileToArray(Code.Bytes, *ModulePath) && Code.Bytes.Num() >= int32(sizeof(Magic)) &&
		       FMemory::Memcmp(Code.Bytes.GetData(), Magic, sizeof(Magic)) == 0;
	}
};
} // namespace Mod::Editor
