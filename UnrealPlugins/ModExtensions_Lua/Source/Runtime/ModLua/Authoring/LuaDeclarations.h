// Copyright (c) 2026 Nelaric Contributors
/** @file LuaDeclarations.h
 * @brief Tokenize Lua declarations without executing author code in the
 * editor.
 */
#pragma once

#include "LuaNames.h"
#include "Packaging/ModAuthoring.h"

namespace Mod::Lua
{
/** @brief A token carries literal identity separately so quoted text cannot
 * introduce a declaration.
 */
struct FToken
{
	/// Source spelling, excluding short string delimiters.
	FString Text;
	/// One-based line for author diagnostics.
	int32 Line;
	/// Only plain quoted literals can name dependencies.
	bool Literal;
	/** @brief Compare an unquoted token.
	 * @param Name Exact case-sensitive name.
	 * @return True for an exact, unquoted spelling.
	 */
	bool Is(const TCHAR* Name) const
	{
		return !Literal && Text.Equals(Name, ESearchCase::CaseSensitive);
	}
};

/** @brief Ignore comments and literal contents, including arbitrary Lua long-
 * bracket levels.
 * @param Source UTF-8 source converted by the collector.
 * @param Out Tokens in source order with four sentinels on success.
 * @param Line Last source line reached.
 * @return False for unfinished literals or excessive input complexity.
 */
inline bool Lex(const FString& Source, TArray<FToken>& Out, int32& Line)
{
	const int32 N = Source.Len();
	int32 Pos = 0;
	const auto At = [&](int32 I) { return I < N ? Source[I] : TCHAR(0); };
	const auto Step = [&]()
	{
		const TCHAR C = At(Pos++);
		if (C == '\n' || C == '\r')
		{
			++Line;
			if ((C == '\n' && At(Pos) == '\r') || (C == '\r' && At(Pos) == '\n'))
				++Pos;
		}
	};
	while (Pos < N)
	{
		if (Out.Num() >= 1000000)
			return false;
		const int32 Begin = Pos;
		const int32 Row = Line;
		const TCHAR C = At(Pos);
		if (FChar::IsWhitespace(C) || C == 0xfeff)
		{
			Step();
			continue;
		}
		const bool Comment = C == '-' && At(Pos + 1) == '-';
		if (Comment)
			Pos += 2;
		if (At(Pos) == '[')
		{
			int32 End = Pos + 1;
			while (At(End) == '=')
				++End;
			if (At(End) == '[')
			{
				const int32 Level = End - Pos - 1;
				Pos = End + 1;
				for (;;)
				{
					if (Pos >= N)
						return false;
					if (At(Pos) == ']')
					{
						int32 Close = Pos + 1;
						while (At(Close) == '=')
							++Close;
						if (Close - Pos - 1 == Level && At(Close) == ']')
						{
							Pos = Close + 1;
							break;
						}
					}
					Step();
				}
				if (!Comment)
					Out.Add({TEXT("<long string>"), Row, true});
				continue;
			}
		}
		if (Comment)
		{
			while (Pos < N && At(Pos) != '\r' && At(Pos) != '\n')
				++Pos;
			continue;
		}
		if (C == '\'' || C == '"')
		{
			++Pos;
			bool bPlain = true;
			while (Pos < N && At(Pos) != C)
			{
				if (At(Pos) == '\\')
				{
					bPlain = false;
					if (At(++Pos) == 'z')
					{
						++Pos;
						while (Pos < N && FChar::IsWhitespace(At(Pos)))
							Step();
						continue;
					}
				}
				Step();
			}
			if (Pos >= N)
				return false;
			Out.Add({bPlain ? Source.Mid(Begin + 1, Pos - Begin - 1) : FString(TEXT("<escaped string>")), Row, true});
			++Pos;
			continue;
		}
		++Pos;
		if (FChar::IsAlpha(C) || C == '_')
		{
			while (FChar::IsAlnum(At(Pos)) || At(Pos) == '_')
				++Pos;
		}
		Out.Add({Source.Mid(Begin, Pos - Begin), Row, false});
	}
	for (int I = 0; I < 5; ++I)
		Out.Add({{}, Line, false});
	return true;
}

/** @brief Track lexical shadowing of SDK names without executing author code.
 * @details Locals and parameters hide a published class only within their
 * declaring block.
 */
class FLocalNames
{
public:
	/** @brief Look up a Lua name at the current declaration.
	 * @param Name Unqualified class or helper identifier.
	 * @return True if a visible local hides the SDK name.
	 */
	bool Contains(const FString& Name) const
	{
		return Blocks.ContainsByPredicate([&](const auto& Names) { return Names.Contains(Name); });
	}

	/** @brief Enter and leave lexical blocks in token order.
	 * @param Tokens Source tokens including lookahead sentinels.
	 * @param I Current token index.
	 */
	void Visit(const TArray<FToken>& Tokens, int32 I)
	{
		const auto& Token = Tokens[I];
		if (Token.Is(TEXT("end")) || Token.Is(TEXT("until")) || Token.Is(TEXT("else")) || Token.Is(TEXT("elseif")))
		{
			if (Blocks.Num() > 1)
				Blocks.Pop(EAllowShrinking::No);
		}
		if (Token.Is(TEXT("then")) || Token.Is(TEXT("else")) || Token.Is(TEXT("repeat")))
			Blocks.AddDefaulted();
		else if (Token.Is(TEXT("do")))
		{
			Blocks.Add(MoveTemp(LoopNames));
			LoopNames.Reset();
		}
		else if (Token.Is(TEXT("function")))
		{
			Blocks.AddDefaulted();
			++I;
			if (!Tokens[I].Is(TEXT("(")))
			{
				++I;
				while (Tokens[I].Is(TEXT(".")) || Tokens[I].Is(TEXT(":")))
					I += 2;
			}
			if (Tokens[I].Is(TEXT("(")))
				Names(Tokens, I + 1, Blocks.Last());
		}
		else if (Token.Is(TEXT("for")))
			Names(Tokens, I + 1, LoopNames);
		else if (Token.Is(TEXT("local")))
		{
			if (Tokens[I + 1].Is(TEXT("function")))
				Blocks.Last().Add(Tokens[I + 2].Text);
			else
				Names(Tokens, I + 1, Blocks.Last());
		}
	}

private:
	/// Source block followed by the current function and statement blocks.
	TArray<TSet<FString>> Blocks{TSet<FString>{}};
	/// Names become visible only inside the loop body.
	TSet<FString> LoopNames;

	/** @brief Collect comma-separated bindings, including attributed locals.
	 * @param Tokens Source tokens including lookahead sentinels.
	 * @param I First binding.
	 * @param Out Destination lexical block.
	 */
	static void Names(const TArray<FToken>& Tokens, int32 I, TSet<FString>& Out)
	{
		while (I < Tokens.Num() - 5 && !Tokens[I].Literal && !Tokens[I].Text.IsEmpty() &&
		       (FChar::IsAlpha(Tokens[I].Text[0]) || Tokens[I].Text[0] == '_'))
		{
			Out.Add(Tokens[I++].Text);
			if (Tokens[I].Is(TEXT("<")) && Tokens[I + 2].Is(TEXT(">")))
				I += 3;
			if (!Tokens[I++].Is(TEXT(",")))
				break;
		}
	}
};

/** @brief A Lua implementation may have only service methods and no automatic
 * callbacks.
 */
struct FDeclaration
{
	/// Exact published SDK parent.
	FString Parent;
	/// Executor-local entry unique to the source and the parent.
	FString Entry;
	/// Published callback triples in source order.
	TArray<TSharedPtr<FJsonValue>> Callbacks;
	/// Method names used to reject duplicate Lua declarations.
	TSet<FString> Methods;
	/// Bound service offers, waiting for all method definitions in the file.
	TArray<TPair<Env::FServiceDesc, FString>> Offers;
	/** @brief Build a package-wide implementation key.
	 * @return Class ID unique even in mixed-language packages.
	 */
	FString Id() const
	{
		return TEXT("Lua/") + Entry;
	}

	/** @brief Resolve an automatic override from the authoritative catalog.
	 * @param Game Compiled game contract.
	 * @param Name Exact case-sensitive name.
	 * @return False for duplicate or unknown reserved callback names.
	 */
	bool Method(const Env::FGameCatalog& Game, const FString& Name)
	{
		if (Methods.Contains(Name))
			return false;
		Methods.Add(Name);
		FString Op, Signature, Stage;
		if (Parent == SessionParent && IsLifecycle(Name))
		{
			Op = Name;
			Signature = TEXT("umf.lifecycle.v1");
			Stage = TEXT("Lifecycle");
		}
		else if (Name.StartsWith(TEXT("Hook_")) || Name.StartsWith(TEXT("Event_")))
		{
			for (const auto& Pair : Game.Channels)
			{
				const auto& Channel = Pair.Value;
				if (!Supports(Game, Parent, Channel.SourceType))
					continue;
				for (const auto& Phase : Channel.Stages)
				{
					if (Phase == TEXT("On") && !Channel.bWrap)
						continue;
					if (Name.Equals(CallbackName(Channel, Phase), ESearchCase::CaseSensitive))
					{
						if (!Op.IsEmpty())
							return false;
						Op = Channel.Id;
						Signature = Channel.Signature;
						Stage = Phase;
					}
				}
			}
			if (Op.IsEmpty())
				return false;
		}
		else
			return !Name.StartsWith(TEXT("OnMod"));
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("operationId"), Op);
		Item->SetStringField(TEXT("signatureId"), Signature);
		Item->SetStringField(TEXT("stage"), Stage);
		Callbacks.Add(MakeShared<FJsonValueObject>(Item));
		return true;
	}

	/** @brief Publish an existing interface or a typed table of methods.
	 * @details A method declaration has the form "async int32,string -> bool".
	 * @param I Offset immediately following the owner name.
	 * @param Services Published and imported service contracts.
	 * @param Tokens Tokens from the current source snapshot.
	 * @return False on a missing interface or invalid literal signature.
	 */
	bool Offer(const TArray<FToken>& Tokens, int32 I, const Editor::FAuthorServices& Services)
	{
		if (!Tokens[I].Is(TEXT(",")) || !Tokens[I + 1].Literal || !Tokens[I + 2].Is(TEXT(",")))
			return false;
		Env::FServiceDesc Schema;
		FString Implements;
		const FString Name = Tokens[I + 1].Text;
		I += 3;
		if (Tokens[I].Literal)
		{
			Implements = Tokens[I++].Text;
			const auto* Published = Services.FindInterface(Implements);
			if (!Published)
				return false;
			Schema = Published->Contract;
		}
		else
		{
			if (!Tokens[I++].Is(TEXT("{")))
				return false;
			while (!Tokens[I].Is(TEXT("}")))
			{
				if (Tokens[I].Text.IsEmpty() || !Tokens[I + 1].Is(TEXT("=")) || !Tokens[I + 2].Literal)
					return false;
				auto& Desc = Schema.Methods.AddDefaulted_GetRef();
				Desc.Name = Tokens[I].Text;
				FString Args;
				if (!Tokens[I + 2].Text.Split(TEXT("->"), &Args, &Desc.Result))
					return false;
				Desc.Result.TrimStartAndEndInline();
				Args.TrimStartAndEndInline();
				Desc.bAsync = Args.RemoveFromStart(TEXT("async "), ESearchCase::CaseSensitive);
				if (Args == TEXT("async"))
				{
					Desc.bAsync = true;
					Args.Reset();
				}
				TArray<FString> Params;
				Args.ParseIntoArray(Params, TEXT(","), false);
				for (const auto& Param : Params)
					Desc.Inputs.Add({FString::Printf(TEXT("Arg%d"), Desc.Inputs.Num()), Param.TrimStartAndEnd()});
				I += 3;
				if (Tokens[I].Is(TEXT(",")))
					++I;
				else if (!Tokens[I].Is(TEXT("}")))
					return false;
			}
			++I;
		}
		if (!Tokens[I].Is(TEXT(")")))
			return false;
		Schema.Name = Name;
		Schema.bGameInstance = Parent == SessionParent;
		Offers.Emplace(MoveTemp(Schema), MoveTemp(Implements));
		return true;
	}
};
} // namespace Mod::Lua
