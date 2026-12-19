// Copyright (c) 2026 Nelaric Contributors
/** @file Adapter.h
 * @brief Collect Lua source declarations without a linked VM or author-
 * provided executable.
 */
#pragma once

#include "Packaging/ModAuthoring.h"
#include "GenerateSDK.h"
#include "LuaDeclarations.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace Mod::Editor
{
/// Immutable source snapshot and public catalog for one packaging job.
class FLuaAuthoring final : public IModAuthoring
{
public:
	/** @brief Emit the SDK's Lua language server declarations.
	 * @param Published Approved type and channel directory.
	 * @param Directory Adapter-local output directory.
	 * @param Error Receives a generation failure.
	 * @return True on successful publication.
	 */
	bool GenerateSDK(const Env::FGameCatalog& Published, const FString& Directory, FString& Error) override
	{
		return Lua::GenerateHints(Published, Directory, Error);
	}

	/** @brief Discover implementations and dependencies before the archive is
	 * frozen.
	 * @param Job Shared authoring job and service schemas.
	 * @param Error Receives the offending file and declaration.
	 * @return True on success, including projects without Lua scripts.
	 */
	bool Collect(FModAuthoringJob& Job, FString& Error) override
	{
		auto& IO = IFileManager::Get();
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Scripts/Lua"));
		TArray<FString> Found;
		IO.FindFilesRecursive(Found, *Root, TEXT("*.lua"), true, false);
		if (Found.IsEmpty())
			return true;
		if (!ReadAuthorCatalog(Game, Error))
			return false;
		Found.Sort();
		TSet<FString> Paths;
		int64 Remaining = PackageWire::MaxProgramBytes;
		for (const auto& Path : Found)
		{
			FString File = Path;
			FPaths::NormalizeFilename(File);
			auto& Output = Sources.AddDefaulted_GetRef();
			const int64 Size = IO.FileSize(*Path);
			if (!FPaths::MakePathRelativeTo(File, *(Root + TEXT("/"))) || !Lua::IsSourcePath(File) ||
			    Paths.Contains(File.ToLower()) || Size <= 0 || Size > Remaining ||
			    Sources.Num() > PackageWire::MaxEntries || !FFileHelper::LoadFileToArray(Output.Bytes, *Path) ||
			    Output.Bytes.Num() != Size || !Lua::IsSource(Output.Bytes))
			{
				Error = TEXT("Invalid Lua file. Use UTF-8 source and unique module paths: ") + Path;
				return false;
			}
			Paths.Add(File.ToLower());
			Remaining -= Size;
			Output.Path = File;
			const FString Snapshot = Job.Work / TEXT("Lua") / File;
			if (!IO.MakeDirectory(*FPaths::GetPath(Snapshot), true) ||
			    !FFileHelper::SaveArrayToFile(Output.Bytes, *Snapshot) ||
			    !RecordPackageSource(Snapshot, TEXT("Scripts/Lua/") + File, Job.Inventory))
			{
				Error = TEXT("Cannot freeze Lua source: ") + Path;
				return false;
			}
			if (!CollectFile(Job, Output, Error))
			{
				Error = File + TEXT(": ") + Error;
				return false;
			}
		}
		if (Job.Classes.IsEmpty())
		{
			Error = TEXT("Scripts/Lua contains no SDK overrides or service providers.");
			return false;
		}
		if (!Requirements.IsEmpty())
			Job.Requirements->SetArrayField(TEXT("contracts"), MoveTemp(Requirements));
		return true;
	}

	/** @brief Return the exact source bytes already recorded in the source
	 * inventory.
	 * @param Job Current packaging job.
	 * @param Files Receives only Lua files with executor-local paths.
	 * @param Error Unused for a completed snapshot.
	 * @return True because collection already validated all sources.
	 */
	bool Compile(FModAuthoringJob& Job, TArray<FProgramOutput>& Files, FString& Error) override
	{
		Files = MoveTemp(Sources);
		return true;
	}

private:
	/// Typed public metadata shared with the generated language hints.
	Env::FGameCatalog Game;
	/// Files frozen during Collect.
	TArray<FProgramOutput> Sources;
	/// Additional dynamic event dependencies.
	TArray<TSharedPtr<FJsonValue>> Requirements;

	/** @brief Bind literal Lua SDK declarations for one source, preserving source
	 * order.
	 * @param Job Destination for class and service information.
	 * @param Source Validated UTF-8 file.
	 * @param Error Receives a declaration diagnostic.
	 * @return False when author declarations conflict with published metadata.
	 */
	bool CollectFile(FModAuthoringJob& Job, const FProgramOutput& Source, FString& Error)
	{
		const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Source.Bytes.GetData()), Source.Bytes.Num());
		TArray<Lua::FToken> Tokens;
		int32 Line = 1;
		if (!Lua::Lex(FString(Text.Length(), Text.Get()), Tokens, Line))
		{
			Error = FString::Printf(TEXT("line %d: unterminated Lua literal or token limit exceeded"), Line);
			return false;
		}
		TMap<FString, Lua::FDeclaration> Classes;
		Lua::FLocalNames Locals;
		for (int32 I = 0; I < Tokens.Num() - 5; ++I)
		{
			const auto& Word = Tokens[I];
			const bool bMethod = Word.Is(TEXT("function")) && Tokens[I + 2].Is(TEXT(":")) &&
			                     Tokens[I + 4].Is(TEXT("(")) && !Locals.Contains(Tokens[I + 1].Text);
			const bool bMod = Word.Is(TEXT("Mod")) && Tokens[I + 1].Is(TEXT(".")) && Tokens[I + 3].Is(TEXT("(")) &&
			                  !Locals.Contains(Word.Text) &&
			                  (!I || (!Tokens[I - 1].Is(TEXT(".")) && !Tokens[I - 1].Is(TEXT(":"))));
			Locals.Visit(Tokens, I);
			if (!bMethod && !bMod)
				continue;
			const auto& Id = Tokens[I + 4];
			const auto& Helper = Tokens[I + 2];
			if (bMod && Helper.Is(TEXT("Service")))
			{
				if (!Id.Literal || !Job.Services.Imports.Contains(Id.Text))
				{
					Error = FString::Printf(TEXT("line %d: expected a literal service name imported from Services/"),
					                        Word.Line);
					return false;
				}
				Job.Services.Used.Add(Id.Text);
			}
			if (bMod && Helper.Is(TEXT("Subscribe")))
			{
				const auto* Event = Id.Literal ? Lua::FindEvent(Game, Id.Text) : nullptr;
				if (!Event)
				{
					Error = FString::Printf(TEXT("line %d: expected a literal published event name"), Word.Line);
					return false;
				}
				auto Item = MakeShared<FJsonObject>();
				Item->SetStringField(TEXT("id"), Event->Id);
				Item->SetStringField(TEXT("signature"), Event->Signature);
				Requirements.Add(MakeShared<FJsonValueObject>(Item));
			}
			if (!bMethod && !Helper.Is(TEXT("Provide")))
				continue;
			const auto& Alias = bMethod ? Tokens[I + 1].Text : Id.Text;
			const FString Parent = Lua::ParentId(Game, Alias);
			if (Parent.IsEmpty() || (bMod && Locals.Contains(Alias)))
			{
				if (bMethod)
					continue; // Ordinary user tables have no SDK lifecycle.
				Error = TEXT("Unknown Lua service parent: ") + Alias;
				return false;
			}
			auto& Class = Classes.FindOrAdd(Alias);
			Class.Parent = Parent;
			Class.Entry = Source.Path + TEXT("#") + Alias;
			if (bMethod ? !Class.Method(Game, Tokens[I + 3].Text) : !Class.Offer(Tokens, I + 5, Job.Services))
			{
				Error = FString::Printf(TEXT("line %d: duplicate or invalid SDK method or service declaration for %s"),
				                        Word.Line, *Alias);
				return false;
			}
		}
		for (auto& Pair : Classes)
		{
			auto& Class = Pair.Value;
			if (Class.Callbacks.IsEmpty() && Class.Offers.IsEmpty())
				continue;
			for (auto& Offer : Class.Offers)
			{
				for (const auto& Method : Offer.Key.Methods)
				{
					if (!Class.Methods.Contains(Method.Name))
					{
						Error = TEXT("Missing service method: ") + Method.Name;
						return false;
					}
				}
				if (!Job.Services.Publish({Class.Id(), MoveTemp(Offer.Key)}, Offer.Value, Error))
					return false;
			}
			Job.AddClass(Class.Id(), Class.Parent,
			             Class.Parent == Lua::SessionParent ? TEXT("GameInstance") : TEXT("World"), Class.Entry,
			             MoveTemp(Class.Callbacks));
		}
		return true;
	}
};
} // namespace Mod::Editor
