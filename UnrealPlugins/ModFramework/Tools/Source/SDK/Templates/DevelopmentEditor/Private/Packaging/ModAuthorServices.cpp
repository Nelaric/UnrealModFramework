// Copyright (c) 2026 Nelaric Contributors
// Public exchange files contain declarations only. The consumer's archive embeds the used contracts.
#include "ModAuthorServices.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ModArchiveWriter.h"
#include "Serialization/JsonSerializer.h"

namespace Mod::Editor
{
namespace
{
using FServiceEntries = TArray<TSharedPtr<FJsonValue>>;

bool ServiceName(const FString& Name, bool bObject)
{
	if (Name.IsEmpty() || Name.Len() > (bObject ? 128 : 95) || Name == TEXT("None") ||
	    (!bObject && FChar::IsDigit(Name[0])))
	{
		return false;
	}
	for (const TCHAR Ch : Name)
	{
		if (bObject && (Ch == '.' || Ch == '-'))
		{
			continue;
		}
		if (Ch != '_' && !(Ch >= 'a' && Ch <= 'z') && !(Ch >= 'A' && Ch <= 'Z') && !(Ch >= '0' && Ch <= '9'))
		{
			return false;
		}
	}
	return true;
}

TSharedRef<FJsonObject> Declaration(const Env::FServiceDesc& Service)
{
	auto Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("id"), Service.Name);
	Record->SetStringField(TEXT("typeId"), Service.TypeId);
	Record->SetStringField(TEXT("scope"), Service.bGameInstance ? TEXT("GameInstance") : TEXT("World"));
	Record->SetStringField(TEXT("signature"), Service.Signature);
	Record->SetObjectField(TEXT("interface"), Env::Contract::Write(Service));
	return Record;
}

bool ReadDeclaration(const FJsonObject& Record, Env::FServiceDesc& Service, FString& Error)
{
	const TSharedPtr<FJsonObject>* Interface = nullptr;
	FString Scope;
	if (Record.Values.Num() != 5 || !Record.TryGetStringField(TEXT("id"), Service.Name) ||
	    !ServiceName(Service.Name, true) || !Record.TryGetStringField(TEXT("typeId"), Service.TypeId) ||
	    !Record.TryGetStringField(TEXT("scope"), Scope) || (Scope != TEXT("GameInstance") && Scope != TEXT("World")) ||
	    !Record.TryGetStringField(TEXT("signature"), Service.Signature) || Service.Signature.Len() != 64 ||
	    !Record.TryGetObjectField(TEXT("interface"), Interface) || !*Interface)
	{
		return false;
	}
	Service.bGameInstance = Scope == TEXT("GameInstance");
	return Env::Contract::Read(**Interface, Service, &PackageTextDigest, Error);
}

bool AddBinding(FJsonObject& Extensions, const TCHAR* Field, const TSharedRef<FJsonObject>& Record, FString& Error)
{
	FServiceEntries Entries;
	const FServiceEntries* Existing = nullptr;
	if (Extensions.TryGetArrayField(Field, Existing))
	{
		Entries = *Existing;
	}
	const FString Id = Record->GetStringField(TEXT("id"));
	for (const auto& Value : Entries)
	{
		const auto& Entry = Value->AsObject();
		if (Entry && Entry->GetStringField(TEXT("id")) == Id)
		{
			Error = TEXT("Conflicting automatic and manual service declarations: ") + Id;
			return false;
		}
	}
	if (Entries.Num() >= 256)
	{
		Error = TEXT("Too many service declarations.");
		return false;
	}
	Entries.Add(MakeShared<FJsonValueObject>(Record));
	Extensions.SetArrayField(Field, MoveTemp(Entries));
	return true;
}
} // namespace

bool FAuthorServices::Discover(FString& Error)
{
	Imports.Reset();
	GameInterfaces.Reset();
	Env::FGameCatalog Game;
	if (!ReadAuthorCatalog(Game, Error))
	{
		return false;
	}
	for (const auto& Pair : Game.Services)
	{
		GameInterfaces.Add(TEXT("Game_") + Pair.Value.Name, FServiceImport{{}, Pair.Value});
	}
	const FString Root = FPaths::ProjectDir() / TEXT("Services");
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Root / TEXT("*.modservice")), true, false);
	Files.Sort();
	TMap<FString, FString> Interfaces;
	int64 Remaining = PackageWire::MaxManifestSize * 16;
	for (const auto& File : Files)
	{
		const FString Path = Root / File;
		const int64 Size = IFileManager::Get().FileSize(*Path);
		FString Text, Format, Provider;
		FGuid Guid;
		double Version = 0;
		TSharedPtr<FJsonObject> Document;
		const FServiceEntries* Services = nullptr;
		if (Size < 1 || Size > PackageWire::MaxManifestSize || Size > Remaining ||
		    !FFileHelper::LoadFileToString(Text, *Path) ||
		    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Document) || !Document ||
		    Document->Values.Num() != 4 || !Document->TryGetStringField(TEXT("format"), Format) ||
		    Format != TEXT("UMF.ModService") || !Document->TryGetNumberField(TEXT("schemaVersion"), Version) ||
		    Version != 1 || !Document->TryGetStringField(TEXT("provider"), Provider) ||
		    !FGuid::ParseExact(Provider, EGuidFormats::Digits, Guid) || !Guid.IsValid() ||
		    !Provider.Equals(Guid.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) ||
		    Provider == ModId || !Document->TryGetArrayField(TEXT("services"), Services) || Services->IsEmpty() ||
		    Services->Num() > 256)
		{
			Error = TEXT("Invalid service exchange file: ") + Path;
			return false;
		}
		Remaining -= Size;
		for (const auto& Value : *Services)
		{
			const TSharedPtr<FJsonObject>* Record = nullptr;
			FServiceImport Import;
			Import.Provider = Provider;
			auto& Descriptor = Import.Contract;
			if (!Value || !Value->TryGetObject(Record) || !*Record || !ReadDeclaration(**Record, Descriptor, Error) ||
			    FindInterface(Descriptor.Name) ||
			    (Descriptor.bGameInterface && !Env::Contract::MatchesGame(Game, Descriptor)) ||
			    Interfaces.FindOrAdd(Descriptor.TypeId, Descriptor.Signature) != Descriptor.Signature)
			{
				Error = Path + TEXT(": duplicate or inconsistent service ") + Descriptor.Name + TEXT(". ") + Error;
				return false;
			}
			const FString Name = Descriptor.Name;
			Imports.Add(Name, MoveTemp(Import));
		}
	}
	return true;
}

bool FAuthorServices::Publish(FServiceExport Item, const FString& Implements, FString& Error)
{
	auto& Service = Item.Contract;
	if (!ServiceName(Service.Name, false) || Item.ClassId.IsEmpty() ||
	    Exports.ContainsByPredicate([&](const auto& Entry) { return Entry.Contract.Name == Service.Name; }))
	{
		Error = TEXT("Invalid or duplicate service name: ") + Service.Name;
		return false;
	}
	const FServiceImport* Imported = Implements.IsEmpty() ? nullptr : FindInterface(Implements);
	if (!Implements.IsEmpty() && !Imported)
	{
		Error = TEXT("Missing interface in Services/: ") + Implements;
		return false;
	}
	Service.TypeId = Imported ? Imported->Contract.TypeId : ModId + TEXT(".") + Service.Name;
	if (Imported)
	{
		if (!Imported->Contract.MatchesTypes(Service.Types))
		{
			Error = TEXT("Local record or enum differs from the published contract: ") + Implements;
			return false;
		}
		Service.bGameInterface = Imported->Contract.bGameInterface;
		Service.Signature = Imported->Contract.Signature;
		// The actual language binding must implement every method, including completion mode.
		if (Service.Methods.Num() != Imported->Contract.Methods.Num() ||
		    (Service.bGameInterface && Service.bGameInstance))
		{
			Error = TEXT("Incomplete implementation of ") + Implements;
			return false;
		}
		for (auto& Method : Service.Methods)
		{
			const auto* Expected = Imported->Contract.FindMethod(Method.Name);
			if (!Expected || Expected->bAsync != Method.bAsync || Expected->Inputs.Num() != Method.Inputs.Num() ||
			    !Expected->Result.Equals(Method.Result, ESearchCase::CaseSensitive))
			{
				Error = TEXT("Incompatible method ") + Method.Name + TEXT(" on ") + Implements;
				return false;
			}
			for (int32 Index = 0; Index < Method.Inputs.Num(); ++Index)
			{
				if (!Method.Inputs[Index].Type.Equals(Expected->Inputs[Index].Type, ESearchCase::CaseSensitive))
				{
					Error = TEXT("Incompatible service parameter: ") + Method.Name;
					return false;
				}
			}
			Method = *Expected;
		}
		Service.Types = Imported->Contract.Types;
	}
	if (!Env::Contract::Finalize(Service, &PackageTextDigest, Error))
	{
		return false;
	}
	Exports.Add(MoveTemp(Item));
	return true;
}

bool FAuthorServices::CollectObjectOffers(const FJsonObject& Extensions, FString& Error)
{
	const FServiceEntries* Offers = nullptr;
	if (!Extensions.TryGetArrayField(TEXT("provides"), Offers))
	{
		return true;
	}
	for (const auto& Value : *Offers)
	{
		const auto& Entry = Value->AsObject();
		if (!Entry || Entry->HasField(TEXT("classId")))
		{
			continue;
		}
		const FString Id = Entry->GetStringField(TEXT("id"));
		const FString TypeId = Entry->GetStringField(TEXT("typeId"));
		const FString Signature = Entry->GetStringField(TEXT("signature"));
		for (const auto& Pair : GameInterfaces)
		{
			const auto& Interface = Pair.Value.Contract;
			if (TypeId != Interface.TypeId || Signature != Interface.Signature)
			{
				continue;
			}
			if (!ServiceName(Id, true) ||
			    Exports.ContainsByPredicate([&](const auto& Item) { return Item.Contract.Name == Id; }))
			{
				Error = TEXT("Invalid or duplicate object service name: ") + Id;
				return false;
			}
			// The existing manifest retains the object or patch binding. Only declarations are exchanged.
			auto& Offer = Exports.AddDefaulted_GetRef();
			Offer.Contract = Interface;
			Offer.Contract.Name = Id;
			break;
		}
	}
	return true;
}

bool FAuthorServices::WriteDeclarations(const FString& Filename, FString& Error) const
{
	if (Exports.IsEmpty())
	{
		return true;
	}
	auto Document = MakeShared<FJsonObject>();
	Document->SetStringField(TEXT("format"), TEXT("UMF.ModService"));
	Document->SetNumberField(TEXT("schemaVersion"), 1);
	Document->SetStringField(TEXT("provider"), ModId);
	FServiceEntries Services;
	for (const auto& Export : Exports)
	{
		Services.Add(MakeShared<FJsonValueObject>(Declaration(Export.Contract)));
	}
	Document->SetArrayField(TEXT("services"), MoveTemp(Services));
	const FString Text = PackageJson(Document);
	const FString Temp = Filename + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".partial");
	auto& Files = IFileManager::Get();
	if (FTCHARToUTF8(*Text).Length() > PackageWire::MaxManifestSize ||
	    !Files.MakeDirectory(*FPaths::GetPath(Filename), true) ||
	    !FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
	    !Files.Move(*Filename, *Temp, true))
	{
		Files.Delete(*Temp, false, false, true);
		Error = TEXT("Cannot publish service declarations: ") + Filename;
		return false;
	}
	return true;
}

bool FAuthorServices::Merge(const FString& Version, TSharedPtr<FJsonObject>& Extensions, FString& Error) const
{
	if (Used.IsEmpty() && Exports.IsEmpty())
	{
		return true;
	}
	if (!Extensions)
	{
		Extensions = MakeShared<FJsonObject>();
		Extensions->SetNumberField(TEXT("schemaVersion"), 3);
	}
	for (const auto& Export : Exports)
	{
		if (Export.ClassId.IsEmpty())
		{
			continue;
		}
		auto Offer = Declaration(Export.Contract);
		Offer->SetStringField(TEXT("classId"), Export.ClassId);
		Offer->SetStringField(TEXT("version"), Version);
		if (!AddBinding(*Extensions, TEXT("provides"), Offer, Error))
		{
			return false;
		}
	}
	auto Names = Used.Array();
	Names.Sort();
	for (const auto& Name : Names)
	{
		const auto* Import = Imports.Find(Name);
		if (!Import)
		{
			Error = TEXT("Missing imported service: ") + Name;
			return false;
		}
		auto Need = Declaration(Import->Contract);
		Need->SetStringField(TEXT("provider"), Import->Provider);
		Need->SetBoolField(TEXT("required"), true);
		if (!AddBinding(*Extensions, TEXT("services"), Need, Error))
		{
			return false;
		}
	}
	return true;
}
} // namespace Mod::Editor
