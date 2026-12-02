// Copyright (c) 2026 Nelaric Contributors
#include "ModExportOptionsCommandlet.h"

#include "MetadataOptionsExporter.h"
#include "Misc/Parse.h"
#include "ModExportMetadataSchema.h"

UModExportOptionsCommandlet::UModExportOptionsCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UModExportOptionsCommandlet::Main(const FString& Params)
{
	FString Output(UTF8_TO_TCHAR(Mod::ExportMetadata::Schema::SnapshotPath));
	FParse::Value(*Params, TEXT("Output="), Output);
	FString Error;
	if (!Mod::ExportCodeGenerator::FMetadataOptionsExporter::Export(Output, Error))
	{
		UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
		return 1;
	}
	return 0;
}
