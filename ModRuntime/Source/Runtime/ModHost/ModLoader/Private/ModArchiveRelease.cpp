// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveRelease.cpp
 * @brief Matches portable or cooked ModLoader assets to this game.
 */
#include "ModArchiveReader.h"

#include "Misc/EngineVersion.h"

#if defined(UMF_MHT_BUILD_VARIANT) && defined(MOD_API_BOOTSTRAP) && !MOD_API_BOOTSTRAP &&                              \
    __has_include("Contract/ModHostContent.h")
#include "Contract/ModHostContent.h"
#define UMF_HAS_HOST_CONTENT_CONTRACT 1
// Keep the admission path and its link evidence in the same translation unit.
// A bootstrap binary must never satisfy a normal host receipt.
#if PLATFORM_WINDOWS
#define UMF_CONTENT_API __declspec(dllexport)
#else
#define UMF_CONTENT_API __attribute__((visibility("default"), used))
#endif
extern "C" UMF_CONTENT_API const TCHAR* UMF_CONTENT_LINK_WITNESS()
{
	return ModContent::HostContentDigest;
}
#if PLATFORM_ANDROID
static auto* const RetainContentContract __attribute__((used, retain)) = &UMF_CONTENT_LINK_WITNESS;
#endif
#undef UMF_CONTENT_API
#else
#define UMF_HAS_HOST_CONTENT_CONTRACT 0
#endif

namespace Mod::Loader::Private
{
using namespace Mod::PackageWire;

// A mixed package is usable only as a whole. Reject a foreign target before reading its program.
bool MatchCookTarget(const FJsonObject& Target, const FModCookTarget& Host, const FJsonObject& Release,
                     FPreparedPackage& Package, FLoadResult& Result)
{
	FString Platform, Architecture, Cook, Engine, Backend;
	if (Target.Values.Num() != 5 || !ReadToken(Target, TEXT("platform"), Platform) ||
	    !ReadToken(Target, TEXT("architecture"), Architecture) || !ReadToken(Target, TEXT("cookPlatform"), Cook) ||
	    !ReadToken(Target, TEXT("engineVersion"), Engine) || !ReadToken(Target, TEXT("backend"), Backend) ||
	    !(Backend.Equals(TEXT("Pak"), ESearchCase::CaseSensitive) ||
	      Backend.Equals(TEXT("IoStore"), ESearchCase::CaseSensitive)))
	{
		return Fail(Result, ELoadError::InvalidArchive, TEXT("Malformed Mod cook target."));
	}
	if (!Platform.Equals(Host.Platform, ESearchCase::CaseSensitive) ||
	    !Architecture.Equals(Host.Architecture, ESearchCase::CaseSensitive) ||
	    !Cook.Equals(Host.CookPlatform, ESearchCase::CaseSensitive))
	{
		return Fail(Result, ELoadError::Incompatible,
		            FString::Printf(TEXT("Mod assets require %s/%s (%s). This game uses %s/%s (%s)."), *Platform,
		                            *Architecture, *Cook, Host.Platform, Host.Architecture, Host.CookPlatform));
	}
	if (Engine != FEngineVersion::Current().ToString(EVersionComponent::Patch) ||
	    !Backend.Equals(Release.GetStringField(TEXT("backend")), ESearchCase::CaseSensitive))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Mod assets require a different UE version or backend."));
	}
	Package.Backend = Backend == TEXT("Pak") ? EBackend::Pak : EBackend::IoStore;
	return true;
}

bool MatchPortableContract(const FString& ContractDigest, const FJsonObject& Release, FPreparedPackage& Package,
                           FLoadResult& Result)
{
#if UMF_HAS_HOST_CONTENT_CONTRACT
	// The release sidecar may narrow compatibility, but cannot authorize a
	// contract that the running game did not compile into its own binary.
	FString PublishedDigest;
	if (!ContractDigest.Equals(UMF_CONTENT_LINK_WITNESS(), ESearchCase::CaseSensitive) ||
	    (Release.HasField(TEXT("hostContentDigest")) &&
	     (!ReadToken(Release, TEXT("hostContentDigest"), PublishedDigest) ||
	      !ContractDigest.Equals(PublishedDigest, ESearchCase::CaseSensitive))))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("The Mod content contract differs from the host game."));
	}
	Package.Backend = Release.GetStringField(TEXT("backend")) == TEXT("Pak") ? EBackend::Pak : EBackend::IoStore;
	return true;
#else
	return Fail(Result, ELoadError::Incompatible, TEXT("The host game has no compiled Mod content contract."));
#endif
}
} // namespace Mod::Loader::Private

#undef UMF_HAS_HOST_CONTENT_CONTRACT
#undef UMF_CONTENT_LINK_WITNESS
