// Copyright (c) 2026 Nelaric Contributors
#include "ModTestPackageInstance.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#if !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h") && __has_include("UnitTests.modviews.h")
#include "ModTestActor.h"
#include "ModExtensionSubsystem.h"
#include "Engine/World.h"
#include "UnitTests.modviews.h"
#include "UnitTests.modabi.h"
#endif
namespace
{
void Record(const UModTestPackageInstance& M, const FString& S)
{
	auto File = FPlatformMisc::GetEnvironmentVariable(TEXT("UMF_TEST_LIFECYCLE"));
	if (!File.IsEmpty())
		FFileHelper::SaveStringToFile(M.GetModId() + TEXT(" ") + S + TEXT("\n"), *File,
		                              FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(),
		                              FILEWRITE_Append);
}
} // namespace
void UModTestPackageInstance::ExecuteOnModRegister_Implementation()
{
	Super::ExecuteOnModRegister_Implementation();
	Record(*this, TEXT("register"));
#if !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h") && __has_include("UnitTests.modviews.h")
	if (GetModId() == TEXT("provider"))
	{
		using T = Mod::API::TBindingTraits<AModTestActor>;
		auto* A = GetWorld()->SpawnActor<AModTestActor>();
		if (!A)
			return;
		A->DispatchBeginPlay();
		A->Tags.Add(TEXT("UMFServiceReceiver"));
		Mod::Extension::FService Offer{TEXT("testsuite.score"), T::TypeId(), TEXT("1.0.0"), T::Signature,
		                               TEXT("TestWrite")};
		if (GetWorld()->GetSubsystem<UModExtensionSubsystem>()->Provide(*this, Offer, A).IsSuccess())
			Record(*this, TEXT("offered"));
	}
#endif
}
void UModTestPackageInstance::ExecuteOnModBind_Implementation()
{
	Super::ExecuteOnModBind_Implementation();
	Record(*this, TEXT("bind"));
#if !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h") && __has_include("UnitTests.modviews.h")
	using T = Mod::API::TBindingTraits<AModTestActor>;
	if (GetModId() == TEXT("consumer") &&
	    AcquireModService(TEXT("testsuite.score"), T::TypeId(), T::Signature, ServiceContext, ServiceObject))
		Record(*this, TEXT("acquired"));
#endif
}
void UModTestPackageInstance::InvokeBoundServices()
{
#if !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h") && __has_include("UnitTests.modviews.h")
	if (GetModId() != TEXT("consumer"))
		return;
	using T = Mod::API::TBindingTraits<AModTestActor>;
	auto Query = reinterpret_cast<decltype(&UMF_UnitTests_Common_GetHostAPIV0)>(
	    ResolveHostAPI("Common", "UMF_UnitTests_Common_GetHostAPIV0"));
	UMF_UnitTests_Common_FHostAPIV0 Table{};
	if (!Query || Query(UE_UMF_UNITTESTS_ABI_VERSION, sizeof(Table), UE_UMF_UNITTESTS_ABI_HASH, &Table) != 0u)
		return;
	uint64 C = 0, O = 0;
	int32 V = 0;
	if (ServiceContext && Table.A_514f2238acf78973(ServiceContext, ServiceObject, 13, &V) == 0u)
		Record(*this, FString::Printf(TEXT("service %d"), V));
	if (AcquireWorldAPI(T::TypeId(), T::Signature, C, O) && Table.A_514f2238acf78973(C, O, 7, &V) == 0u)
		Record(*this, FString::Printf(TEXT("api %d"), V));
#endif
}
void UModTestPackageInstance::ExecuteOnModBeforeUnload_Implementation()
{
	Record(*this, TEXT("before-unload"));
	Super::ExecuteOnModBeforeUnload_Implementation();
}
