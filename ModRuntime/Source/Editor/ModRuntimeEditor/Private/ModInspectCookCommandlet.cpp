// Copyright (c) 2026 Nelaric Contributors
#include "ModInspectCookCommandlet.h"

#include "Misc/Parse.h"
#include "ModCookInspection.h"

int32 UModInspectCookCommandlet::Main(const FString& Params)
{
	FString Directory;
	FString Error(TEXT("A cook inspection directory is required."));
	if (!FParse::Value(*Params, TEXT("Directory="), Directory) || !Mod::Loader::InspectModCook(Directory, Error))
	{
		UE_LOG(LogTemp, Error, TEXT("Mod cook inspection failed: %s"), *Error);
		return 1;
	}
	return 0;
}
