// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveRelease.cpp
 * @brief Verifies the single cook declared by an asset package against the
 * running game.
 */
#include "ModArchiveReader.h"

#include "Misc/EngineVersion.h"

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
} // namespace Mod::Loader::Private
