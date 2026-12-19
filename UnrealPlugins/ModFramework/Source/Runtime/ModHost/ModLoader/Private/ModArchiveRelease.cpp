// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveRelease.cpp
 * @brief Matches portable or cooked ModLoader assets to this game.
 */
#include "ModArchiveReader.h"

#include "Misc/EngineVersion.h"

namespace Mod::Loader::Private
{
using namespace Mod::PackageWire;

#if defined(UMF_MHT_BUILD_VARIANT)
// The definition is linked from ModLoader.Content.umfhost.cpp. No
// metadata-dependent decision belongs in this reusable object file.
const TCHAR* CompiledHostContentDigest();
#endif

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
	FString ExpectedBackend;
	if (Engine != FEngineVersion::Current().ToString(EVersionComponent::Patch) ||
	    !Release.HasTypedField<EJson::String>(TEXT("backend")) ||
	    !Release.TryGetStringField(TEXT("backend"), ExpectedBackend) ||
	    !Backend.Equals(ExpectedBackend, ESearchCase::CaseSensitive))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Mod assets require a different UE version or backend."));
	}
	Package.Backend = Backend == TEXT("Pak") ? EBackend::Pak : EBackend::IoStore;
	return true;
}
bool MatchPortableContract(const FString& ContractDigest, const FModCookTarget& Host, const FJsonObject& Release,
                           FPreparedPackage& Package, FLoadResult& Result)
{
	if (!SupportsPortableTarget(Host))
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Unsupported portable content target: ") + Host.Name());
	}
#if defined(UMF_MHT_BUILD_VARIANT)
	const TCHAR* LinkedDigest = CompiledHostContentDigest();
	if (!LinkedDigest)
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("The host game has no compiled Mod content contract."));
	}
	// A sidecar can narrow compatibility. Only the compiled host can
	// establish the contract, even for an independently packaged game.
	FString PublishedDigest;
	if (!ContractDigest.Equals(LinkedDigest, ESearchCase::CaseSensitive) ||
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
