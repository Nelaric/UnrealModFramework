// Copyright (c) 2026 Nelaric Contributors
#include "ModEnv.h"
#include "ModEnvironmentHost.h"
#include "ModAPIHostSubsystem.h"
#include "Engine/World.h"
#include "ModBehavior.h"
#include "ModExtensionLibrary.h"
#include "ModExtensionSubsystem.h"
#include "ModInstance.h"
#include "ModLoader.h"
#include "ModSdkBindings.h"
#include "Modules/ModuleManager.h"

namespace Mod::Env
{
using API::EError;

namespace
{
UModExtensionSubsystem* FindExtensions(const UObject& Mod)
{
	auto* World = Mod.GetWorld();
	return World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
}

UModAPIHostSubsystem* FindHost(const UModInstance& Mod)
{
	auto* Game = Mod.GetTypedOuter<UGameInstance>();
	return Game ? Game->GetSubsystem<UModAPIHostSubsystem>() : nullptr;
}
} // namespace

/** @brief Installs the host's admission and gameplay bridges for all active
 * environments.
 */
class FModEnvModule final : public IModuleInterface
{
public:
	// Live sessions retain callbacks and receiver tables in this module.
	bool SupportsDynamicReloading() override
	{
		return false;
	}

	virtual void StartupModule() override
	{
		auto& LoaderModule = Mod::Loader::IModLoaderModule::Get();
		// Validate the declared SDK parent before mounting the package.
		// The loader can also encounter ordinary game Blueprint classes.
		LoaderModule.ValidateGeneratedClass().BindLambda(
		    [](const Mod::Loader::FModImplementation* Implementation, const UClass* NativeParent)
		    {
			    if (!IsValid(NativeParent) || !NativeParent->HasAnyClassFlags(CLASS_Native))
			    {
				    return false;
			    }
			    if (!Implementation)
			    {
				    return !NativeParent->IsChildOf(UModInstance::StaticClass()) &&
				           !NativeParent->IsChildOf(UModBehavior::StaticClass());
			    }
			    const auto Scope = Implementation->Scope == TEXT("World") ? EScope::World : EScope::GameInstance;
			    return Implementation->Entry.StartsWith(TEXT("/")) &&
			           NativeParent == FindParent(Implementation->ParentTypeId, Scope);
		    });
		LoaderModule.ValidateExtensions().BindLambda(
		    [](const Mod::Loader::FMountedPackage& Package, FString& OutError)
		    {
			    if (!Mod::Extension::AdmitExecutors(Package, OutError))
			    {
				    return false;
			    }
			    TArray<Mod::Extension::FDefinition> Definitions;
			    Mod::Extension::FGeneratedRegistration::DescribeAll(Definitions);
			    for (const auto& Requirement : Package.Extensions.Contracts)
			    {
				    const auto* Definition =
				        Definitions.FindByPredicate([&](const auto& Entry) { return Entry.Id == Requirement.Id; });
				    if (!Definition || Definition->Signature != Requirement.Signature)
				    {
					    OutError = Package.ModId + TEXT(": incompatible extension ") + Requirement.Id.ToString();
					    return false;
				    }
			    }
			    return UModAPIHostSubsystem::ValidateServiceOffers(Package, OutError);
		    });
		UModInstance::SetServiceBridge(
		    [](UModInstance& Mod, FName Id, FName TypeId, const TCHAR* Signature, uint64& Context, uint64& Object)
		    {
			    auto* Extensions = FindExtensions(Mod);
			    return Extensions && Extensions->AcquireNativeService(Mod, Id, TypeId, Signature, Context, Object);
		    });
		UModExtensionLibrary::SetBridge(
		    {[](UModInstance& Mod, FName Id, FName Key, FName Function, EModExtensionStage Stage,
		        EModExtensionOperation Operation, int32 Priority, const TArray<FString>& Before,
		        const TArray<FString>& After, float CancelValue, FModExtensionToken& Token)
		     {
			     auto* Extensions = FindExtensions(Mod);
			     if (!Extensions || Stage > EModExtensionStage::On || Operation > EModExtensionOperation::Replace)
			     {
				     return static_cast<int32>(EError::InvalidArgument);
			     }
			     using namespace Mod::Extension;
			     constexpr EOperation Operations[]{EOperation::None, EOperation::ModifyInputs, EOperation::Cancel,
			                                       EOperation::ModifyResult, EOperation::Replace};
			     const auto Result = Extensions->RegisterBlueprint(Mod, Id, Key, Function, static_cast<EStage>(Stage),
			                                                       Operations[static_cast<uint8>(Operation)],
			                                                       {Priority, Before, After}, CancelValue);
			     if (Result.IsSuccess())
			     {
				     const auto& Value = Result.GetValue();
				     Token.Id = Value.Id;
				     Token.Generation = Value.Generation;
				     Token.Serial = Value.Serial;
			     }
			     return static_cast<int32>(Result.GetError());
		     },
		     [](UModInstance& Mod, const FModExtensionToken& Token)
		     {
			     if (auto* Extensions = FindExtensions(Mod))
			     {
				     Extensions->Unregister(Mod, {Token.Id, Token.Generation, Token.Serial});
			     }
		     },
		     [](UModInstance& Mod, FName Id, FName TypeId, const FString& Signature, const FString& Version,
		        FName Permission, UObject* Instance)
		     {
			     auto* Extensions = FindExtensions(Mod);
			     return static_cast<int32>(
			         Extensions
			             ? Extensions->Provide(Mod, {Id, TypeId, Version, Signature, Permission}, Instance).GetError()
			             : EError::NotReady);
		     },
		     [](UModInstance& Mod, FName Id)
		     {
			     if (auto* Extensions = FindExtensions(Mod))
			     {
				     Extensions->Withdraw(Mod, Id);
			     }
		     },
		     [](UObject& Mod, FName Id, const TCHAR* Signature, FName Function, EModExtensionStage Stage,
		        FName SourceType)
		     {
			     auto* Extensions = FindExtensions(Mod);
			     return static_cast<int32>(
			         Extensions && Stage <= EModExtensionStage::On
			             ? Extensions->RegisterBlueprintBehavior(Mod, Id, Signature, Function,
			                                                     static_cast<Mod::Extension::EStage>(Stage), SourceType)
			             : EError::NotReady);
		     },
		     [](UObject& Mod, FName TypeId, const TCHAR* Signature, FModPayloadObject& OutSource)
		     {
			     auto* Extensions = FindExtensions(Mod);
			     return Extensions && Extensions->GetBlueprintBehaviorSource(Mod, TypeId, Signature, OutSource);
		     },
		     [](UObject& Mod)
		     {
			     auto* Extensions = FindExtensions(Mod);
			     return static_cast<int32>(Extensions ? Extensions->ContinueBlueprintBehavior(Mod) : EError::NotReady);
		     },
		     [](UObject& Mod, FName Alias, FName TypeId, bool bPlayerProvider, uint64& Context, uint64& Object)
		     {
			     auto* Extensions = FindExtensions(Mod);
			     return Extensions &&
			            Extensions->FindBlueprintBehaviorObject(Mod, Alias, TypeId, bPlayerProvider, Context, Object);
		     },
		     [](UModBehavior& Behavior, FName Id, const TCHAR* Signature, FName SourceType,
		        const FModBehaviorEvent& Delegate, FModExtensionToken& Token)
		     {
			     auto* Extensions = FindExtensions(Behavior);
			     return static_cast<int32>(Extensions ? Extensions->BindBlueprintBehaviorEvent(
			                                                Behavior, Id, Signature, SourceType, Delegate, Token)
			                                          : EError::NotReady);
		     },
		     [](UModBehavior& Behavior, const FModExtensionToken& Token)
		     {
			     if (auto* Extensions = FindExtensions(Behavior))
			     {
				     Extensions->UnbindBlueprintBehaviorEvent(Behavior, Token);
			     }
		     }});
		UModInstance::SetHostAPIBridge(
		    [](UModInstance& Mod, FName TypeId, const TCHAR* Signature, uint64& Context, uint64& Object)
		    {
			    auto* Host = FindHost(Mod);
			    if (!Host)
			    {
				    return false;
			    }
			    const auto Result = Host->AuthorizeWorldCaller(Mod, TypeId, Signature);
			    if (!Result.IsSuccess())
			    {
				    return false;
			    }
			    Context = Result.GetValue().Native.Context;
			    Object = Result.GetValue().Object;
			    return true;
		    },
		    nullptr,
		    [](UModInstance& Mod)
		    {
			    if (auto* Host = FindHost(Mod))
			    {
				    Host->RevokeModCallers(Mod);
			    }
		    });
	}

	virtual void ShutdownModule() override
	{
		if (auto* Loader = FModuleManager::GetModulePtr<Mod::Loader::IModLoaderModule>(TEXT("ModLoader")))
		{
			Loader->ValidateGeneratedClass().Unbind();
			Loader->ValidateExtensions().Unbind();
		}
		UModInstance::SetServiceBridge(nullptr);
		UModExtensionLibrary::SetBridge({});
		UModInstance::SetHostAPIBridge(nullptr, nullptr, nullptr);
	}
};
} // namespace Mod::Env

IMPLEMENT_MODULE(Mod::Env::FModEnvModule, ModEnv);
