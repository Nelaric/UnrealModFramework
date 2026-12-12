// Copyright (c) 2026 Nelaric Contributors
/** @file ModGameConfig.cpp
 * @brief Resolves runtime config layers and automatic startup policy.
 */
#include "ModGameConfig.h"

#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"

namespace Mod
{
const FString& GameModIni()
{
	static const FString Filename = []
	{
		FString Path;
		FConfigContext::ReadIntoGConfig().Load(TEXT("GameMod"), Path);
		return Path;
	}();
	return Filename;
}

namespace
{
// Restrict Game.ini compatibility to these three startup decisions.
// Trust, grants and package selection must still come from GameMod.
bool StartupFlag(const TCHAR* Key)
{
	if (!GConfig)
	{
		return true;
	}
	bool bEnabled;
	if (GConfig->GetBool(TEXT("ModLoader"), Key, bEnabled, GameModIni()))
	{
		return bEnabled;
	}
	return GConfig->GetBoolOrDefault(TEXT("ModLoader"), Key, true, GGameIni);
}
} // namespace

bool ShouldLoadModsAtStartup()
{
	return StartupFlag(TEXT("bLoadAtStartup"));
}

bool ShouldWatchForModChanges()
{
	return StartupFlag(TEXT("bWatchForChanges"));
}

bool ShouldPrepareModWorldAtStartup()
{
	return GConfig && StartupFlag(TEXT("bPrepareWorldAtStartup"));
}
} // namespace Mod
