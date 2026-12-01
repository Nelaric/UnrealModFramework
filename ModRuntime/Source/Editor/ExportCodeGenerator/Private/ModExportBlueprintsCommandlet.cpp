// Copyright (c) 2026 Nelaric Contributors
#include "ModExportBlueprintsCommandlet.h"

#include "BlueprintMetadataExporter.h"
#include "MetadataOptionsExporter.h"
#include "Misc/Parse.h"

UModExportBlueprintsCommandlet::UModExportBlueprintsCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UModExportBlueprintsCommandlet::Main(const FString& Params)
{
	FString Output;
	if (!FParse::Value(*Params, TEXT("Output="), Output) || Output.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Expected -Output=<Blueprint export snapshot>."));
		return 1;
	}
	FString Scope, Options, Error;
	FParse::Value(*Params, TEXT("ExportScope="), Scope);
	if ((FParse::Value(*Params, TEXT("OptionsOutput="), Options) &&
	     !Mod::ExportCodeGenerator::FMetadataOptionsExporter::Export(Options, Error)) ||
	    !Mod::ExportCodeGenerator::FBlueprintMetadataExporter::Export(Output, Scope, Error))
	{
		UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
		return 1;
	}
	return 0;
}
