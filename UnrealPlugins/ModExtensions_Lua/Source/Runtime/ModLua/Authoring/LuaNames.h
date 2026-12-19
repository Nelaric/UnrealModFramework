// Copyright (c) 2026 Nelaric Contributors
/** @file LuaNames.h
 * @brief Shared, deterministic SDK names used by the game and the standalone
 * author editor.
 */
#pragma once

#include "ModContract.h"

/** @brief Lua source identities never depend on a filesystem root or runtime
 * registration order.
 */
namespace Mod::Lua
{
/// Persistent implementation base from the published SDK.
inline constexpr TCHAR SessionParent[] = TEXT("/Script/ModEnv.ModInstance");
/// Methods accepted on the session root.
inline constexpr const TCHAR* Lifecycle[] = {TEXT("OnModLoadCompleted"), TEXT("OnModRegister"),
                                             TEXT("OnModBind"),          TEXT("OnModWorldReady"),
                                             TEXT("OnModWorldClosing"),  TEXT("OnModBeforeUnload")};

/** @brief Recognize an exact session override.
 * @param Name Exact case-sensitive name.
 * @return Whether Name is a lifecycle override of the session root.
 */
inline bool IsLifecycle(const FString& Name)
{
	for (const auto* Id : Lifecycle)
	{
		if (Name.Equals(Id, ESearchCase::CaseSensitive))
			return true;
	}
	return false;
}

/** @brief Convert the public class name to Lua spelling.
 * @param Native Published class name in the native SDK.
 * @return The SDK class identifier exposed to Lua, with the UObject naming
 * prefix removed.
 */
inline FString ClassName(const FString& Native)
{
	return Native.Len() > 1 && Native[0] == 'U' && FChar::IsUpper(Native[1]) ? Native.Mid(1) : Native;
}

/** @brief Map an operation and stage to an SDK override.
 * @param Channel Published game channel.
 * @param Stage Published Hook or Event phase.
 * @return Name used for the declaration of the given stage on an SDK parent.
 */
inline FString CallbackName(const Env::FChannelDesc& Channel, const FString& Stage)
{
	return (Stage == TEXT("Event") ? FString(TEXT("Event_")) : TEXT("Hook_") + Stage) + Channel.Member;
}

/** @brief Resolve a dynamic subscription declaration.
 * @param Game Compiled game contract.
 * @param Name Exact case-sensitive name.
 * @return A unique published event for either a stable ID or its SDK
 * Class.Member name.
 */
inline const Env::FChannelDesc* FindEvent(const Env::FGameCatalog& Game, const FString& Name)
{
	const Env::FChannelDesc* Result = nullptr;
	for (const auto& Pair : Game.Channels)
	{
		const auto& Item = Pair.Value;
		if (!Item.Stages.Contains(TEXT("Event")))
			continue;
		if (Item.Id.Equals(Name, ESearchCase::CaseSensitive))
			return &Item;
		const FString Key = ClassName(Game.ClassNames.FindRef(Item.SourceType)) + TEXT(".") + Item.Member;
		if (Key.Equals(Name, ESearchCase::CaseSensitive))
		{
			if (Result)
				return nullptr;
			Result = &Item;
		}
	}
	return Result;
}

/** @brief Resolve an author-facing type.
 * @param Alias Class name visible to the Lua program.
 * @param Catalog Published game SDK metadata.
 * @return Exact SDK type matching an unqualified Lua class name, empty for
 * unknown or ambiguous names.
 */
inline FString ParentId(const Env::FGameCatalog& Catalog, const FString& Alias)
{
	if (Alias.Equals(TEXT("ModInstance"), ESearchCase::CaseSensitive))
		return SessionParent;
	FString Result;
	for (const auto& Pair : Catalog.ClassNames)
	{
		if (ClassName(Pair.Value).Equals(Alias, ESearchCase::CaseSensitive))
		{
			if (!Result.IsEmpty())
				return {};
			Result = Pair.Key;
		}
	}
	return Result;
}

/** @brief Check membership in a published game view.
 * @param Catalog Published game SDK metadata.
 * @param Owner SDK type declaring the member.
 * @param Parent Direct SDK parent of the implementation.
 * @return True if a published member belongs to Parent or its SDK ancestry.
 */
inline bool Supports(const Env::FGameCatalog& Catalog, const FString& Parent, const FString& Owner)
{
	if (Parent.IsEmpty() || Owner.IsEmpty())
		return false;
	if (Parent.Equals(Owner, ESearchCase::CaseSensitive))
		return true;
	const auto* Type = Catalog.ClassNames.Find(Parent);
	const auto* Base = Catalog.ClassNames.Find(Owner);
	for (int32 I = 0; Type && Base && I < Catalog.BaseNames.Num(); ++I)
	{
		Type = Catalog.BaseNames.Find(*Type);
		if (Type && Type->Equals(*Base, ESearchCase::CaseSensitive))
			return true;
	}
	return false;
}

/** @brief Validate a portable module filename.
 * @param Path File path relative to the executor.
 * @return Canonical Lua module file path. The writer and loader both reject
 * aliasing module names.
 */
inline bool IsSourcePath(const FString& Path)
{
	if (!Path.EndsWith(TEXT(".lua"), ESearchCase::CaseSensitive) || Path.Len() > 512)
		return false;
	bool First = true;
	for (int32 I = 0; I < Path.Len() - 4; ++I)
	{
		const TCHAR C = Path[I];
		if (C == '/' && !First)
			First = true;
		else if (C == '_' || (C >= 'A' && C <= 'Z') || (C >= 'a' && C <= 'z') || (!First && C >= '0' && C <= '9'))
			First = false;
		else
			return false;
	}
	return !First;
}

/** @brief Validate a source buffer before loading.
 * @param Bytes Borrowed input bytes consumed in declaration order.
 * @return Whether Bytes round-trip as nonempty UTF-8 text, without NULs or
 * bytecode.
 */
inline bool IsSource(TConstArrayView<uint8> Bytes)
{
	if (Bytes.IsEmpty() || Bytes[0] == 0x1b || Bytes.Contains(0))
		return false;
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FTCHARToUTF8 Back(Text.Get(), Text.Length());
	return Bytes.Num() == Back.Length() && FMemory::Memcmp(Bytes.GetData(), Back.Get(), Bytes.Num()) == 0;
}
} // namespace Mod::Lua
