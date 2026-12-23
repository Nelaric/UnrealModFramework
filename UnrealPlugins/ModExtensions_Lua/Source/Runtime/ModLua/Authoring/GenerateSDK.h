// Copyright (c) 2026 Nelaric Contributors
/** @file GenerateSDK.h
 * @brief Emit non-executable LuaLS declarations from the game's compiled
 * operation catalog.
 */
#pragma once
#include "LuaNames.h"
#include "LuaLayout.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace Mod::Lua
{
/** @brief Map a wire field to a LuaLS annotation.
 * @param Game Compiled game contract.
 * @param Type Declared wire type.
 * @return The Lua-facing type for one field of a published operation.
 */
inline FString HintType(const Env::FGameCatalog& Game, const FString& Type)
{
	if (Type == TEXT("bool"))
		return TEXT("boolean");
	if (Type == TEXT("float") || Type == TEXT("double"))
		return TEXT("number");
	if (Type == TEXT("string"))
		return Type;
	if (Type.StartsWith(TEXT("object:")))
	{
		const FString Name = ClassName(Game.ClassNames.FindRef(Type.Mid(7)));
		return Name.IsEmpty() ? FString(TEXT("userdata")) : Name + TEXT("?");
	}
	return WidthOf(Type) ? TEXT("integer") : TEXT("table");
}

/** @brief Write type hints outside the author's executable Scripts tree.
 * @param Game Frozen SDK types, permissions and exact method and callback
 * identities.
 * @param Directory Output directory owned by this adapter.
 * @param Error Receives an output failure.
 * @return True after writing a deterministic declaration file.
 */
inline bool GenerateHints(const Env::FGameCatalog& Game, const FString& Directory, FString& Error)
{
	FString Code = TEXT(R"lua(---@meta
-- Generated from the game SDK. Include this folder in LuaLS workspace.library.
Mod = {}
---@param message string
function Mod.Log(message) end
---@param ... any
---@return any
function Mod.Next(...) end
---@param value any
---@return any
function Mod.Cancel(value) end
---@return userdata
function Mod.Source() end
---@param event string
---@param callback fun(source:userdata, value:any)
---@return integer
function Mod.Subscribe(event, callback) end
---@param handle integer
function Mod.Unsubscribe(handle) end
---@param name string
---@return table
function Mod.Service(name) end
function Mod.Provide(parent, name, methods) end
function Mod.Withdraw(name) end
function Mod.CancelRequest(ticket) end
function Mod.RetainReference(object) end
function Mod.ReleaseReference(object) end
---@return boolean
function Mod.ValidateReference(object) end
---@class ModAsset
---@field GetPath fun(self:ModAsset):string
---@field GetType fun(self:ModAsset):string
---@field IsNull fun(self:ModAsset):boolean
---@field IsValid fun(self:ModAsset):boolean
---@field IsLoaded fun(self:ModAsset):boolean
---@field Get fun(self:ModAsset):ModAsset?
---@field IsChildOf fun(self:ModAsset,base:string):boolean
---@field LoadSynchronous fun(self:ModAsset):ModAsset?
---@field LoadAsync fun(self:ModAsset,callback:fun(asset:ModAsset?,err:string?)):integer?
---@field Release fun(self:ModAsset):boolean
---@return ModAsset
function Mod.ObjectRef(type, path) end
---@return ModAsset
function Mod.SoftObjectRef(type, path) end
---@return ModAsset
function Mod.ClassRef(type, path) end
---@return ModAsset
function Mod.SoftClassRef(type, path) end
---@return boolean
function Mod.CancelAssetRequest(ticket) end
---@class ModInstance
ModInstance = {}
)lua");
	for (const auto* Method : Lifecycle)
		Code += FString::Printf(TEXT("function ModInstance:%s() end\n"), Method);

	TArray<FString> Ids;
	Game.ClassNames.GetKeys(Ids);
	Ids.Sort();
	for (const auto* Helper : {TEXT("FindObject"), TEXT("FindPlayerProvider"), TEXT("LoadClass"), TEXT("CreateObject")})
	{
		for (const auto& Id : Ids)
		{
			const auto Type = ClassName(Game.ClassNames.FindChecked(Id));
			Code += FString::Printf(TEXT("---@overload fun(alias:string, type:'%s'):%s\n"), *Type, *Type);
		}
		Code += FString::Printf(TEXT("function Mod.%s(alias, type) end\n"), Helper);
	}
	TArray<FString> Operations, Channels;
	Game.Operations.GetKeys(Operations);
	Game.Channels.GetKeys(Channels);
	Operations.Sort();
	Channels.Sort();
	TMap<FString, TArray<FString>> Shortcuts;
	for (const auto& Id : Ids)
	{
		const auto& Native = Game.ClassNames.FindChecked(Id);
		const auto Type = ClassName(Native);
		FString Base = ClassName(Game.BaseNames.FindRef(Native));
		if (!Game.ClassNames.FindKey(Game.BaseNames.FindRef(Native)))
			Base.Reset();
		Code += TEXT("\n---@class ") + Type + (Base.IsEmpty() ? FString() : TEXT(" : ") + Base) + TEXT("\n") + Type +
		        TEXT(" = {}\n");
		for (const auto& Key : Operations)
		{
			const auto& Op = Game.Operations.FindChecked(Key);
			if (Op.TargetType != Id)
				continue;
			TArray<FString> Inputs, Typed;
			for (const auto& Field : Op.Method.Inputs)
			{
				auto Value = HintType(Game, Field.Type);
				Code += TEXT("---@param ") + Field.Name + TEXT(" ") + Value + TEXT("\n");
				Inputs.Add(Field.Name);
				Typed.Add(Field.Name + TEXT(":") + Value);
			}
			FString Result;
			if (Op.Method.Result != TEXT("void"))
			{
				Result = HintType(Game, Op.Method.Result);
				Code += TEXT("---@return ") + Result + TEXT("\n");
				Result = TEXT(":") + Result;
			}
			Code += TEXT("function ") + Type + TEXT(":") + Op.Method.Name + TEXT("(") +
			        FString::Join(Inputs, TEXT(", ")) + TEXT(") end\n");
			Shortcuts.FindOrAdd(Op.Method.Name)
			    .AddUnique(TEXT("fun(") + FString::Join(Typed, TEXT(", ")) + TEXT(")") + Result);
		}
		for (const auto& Key : Channels)
		{
			const auto& Channel = Game.Channels.FindChecked(Key);
			if (Channel.SourceType != Id || Channel.Member.IsEmpty())
				continue;
			FLayout Layout;
			if (!Layout.Read(Channel))
				continue;
			for (const auto& Stage : Channel.Stages)
			{
				if (Stage == TEXT("On") && !Channel.bWrap)
					continue;
				TArray<FString> Names;
				auto Parameter = [&](const FString& Name, const FString& FieldType)
				{
					Names.Add(Name);
					Code += TEXT("---@param ") + Name + TEXT(" ") + HintType(Game, FieldType) + TEXT("\n");
				};
				if (Stage == TEXT("Post") && Layout.bNative)
				{
					if (Layout.Method.Result != TEXT("void"))
						Parameter(TEXT("result"), Layout.Method.Result);
				}
				else
					for (const auto& Field : Layout.Method.Inputs)
						Parameter(Field.Name, Field.Type);
				if (Stage != TEXT("Event"))
				{
					if (Stage == TEXT("Pre"))
					{
						for (const auto& Field : Layout.Method.Inputs)
							Code += TEXT("---@return ") + HintType(Game, Field.Type) + TEXT("|nil\n");
					}
					else if ((Stage == TEXT("On") || Channel.bModifyResult) && Layout.Method.Result != TEXT("void"))
						Code += TEXT("---@return ") + HintType(Game, Layout.Method.Result) + TEXT("|nil\n");
				}
				Code += TEXT("function ") + Type + TEXT(":") + CallbackName(Channel, Stage) + TEXT("(") +
				        FString::Join(Names, TEXT(", ")) + TEXT(") end\n");
			}
		}
	}
	for (const auto& Pair : Shortcuts)
	{
		Code += TEXT("\n---Available only on a matching callback source.\n");
		for (const auto& Signature : Pair.Value)
			Code += TEXT("---@overload ") + Signature + TEXT("\n");
		Code += TEXT("function ") + Pair.Key + TEXT("(...) end\n");
	}
	if (!FFileHelper::SaveStringToFile(Code, *(Directory / TEXT("Game.lua")),
	                                   FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Error = TEXT("Could not write LuaLS declarations.");
		return false;
	}
	return true;
}
} // namespace Mod::Lua
