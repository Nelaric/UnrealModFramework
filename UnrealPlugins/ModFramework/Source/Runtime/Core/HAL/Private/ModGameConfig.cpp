// Copyright (c) 2026 Nelaric Contributors
// Load the custom hierarchy once, keeping UE platform layers and command-line overrides.
#include "ModGameConfig.h"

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
} // namespace Mod
