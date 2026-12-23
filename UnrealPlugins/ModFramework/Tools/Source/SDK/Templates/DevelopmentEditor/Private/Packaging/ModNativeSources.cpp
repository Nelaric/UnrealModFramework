// Copyright (c) 2026 Nelaric Contributors
#include "ModNativeSources.h"

#include "Algo/AllOf.h"
#include "Algo/Count.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ModArchiveWriter.h"
#include "ModAuthorServices.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include <stdexcept>

namespace Mod::Editor
{
namespace
{
bool IsUnit(const FString& File)
{
	const FString Type = FPaths::GetExtension(File).ToLower();
	return Type == TEXT("cpp") || Type == TEXT("c");
}

bool IsSource(const FString& File)
{
	const FString Type = FPaths::GetExtension(File).ToLower();
	return IsUnit(File) || Type == TEXT("h") || Type == TEXT("hpp") || Type == TEXT("inl");
}

void Require(bool bValid, const FString& Message)
{
	if (!bValid)
	{
		throw std::runtime_error(TCHAR_TO_UTF8(*Message));
	}
}

FString ReadSource(const FString& File)
{
	FString Text;
	Require(IFileManager::Get().FileSize(*File) <= 16 * 1024 * 1024 && FFileHelper::LoadFileToString(Text, *File),
	        TEXT("Could not read native source: ") + File);
	return Text;
}

void WriteSource(const FString& File, const FString& Source)
{
	Require(IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true) &&
	            FFileHelper::SaveStringToFile(Source, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),
	        TEXT("Could not write generated native source: ") + File);
}

struct FToken
{
	FString Value;
	int32 Line;
};

struct FSourceTokens
{
	TArray<FToken> Tokens;
	TArray<FString> Includes;
};

FSourceTokens Tokenize(const FString& Source)
{
	const FRegexPattern TokenPattern(TEXT(
	    R"lexer((?m)^[ \t]*\#[^\n]*(?<!\\)(?:\\\r?\n[^\n]*)*|//[^\n]*|/\*[\s\S]*?\*/|(?:u8|u|U|L)?R"([^ ()\\\t\r\n]{0,16})\([\s\S]*?\)\1"|"(?:\\[\s\S]|[^"\\])*"|'(?:\\[\s\S]|[^'\\])*'|[A-Za-z_][A-Za-z0-9_]*|::|\S)lexer"));
	const FRegexPattern IncludePattern(TEXT(R"lexer(^[ \t]*\#[ \t]*include[ \t]*["<]([^">]+)[">])lexer"));
	FRegexMatcher Matcher(TokenPattern, Source);
	FSourceTokens Result;
	int32 Line = 1;
	int32 Seek = 0;
	while (Matcher.FindNext())
	{
		const int32 Begin = Matcher.GetMatchBeginning();
		while (Seek < Begin)
		{
			Line += Source[Seek++] == TEXT('\n');
		}
		FString Value = Source.Mid(Begin, Matcher.GetMatchEnding() - Begin);
		if (Value.TrimStart().StartsWith(TEXT("#")))
		{
			Value.ReplaceInline(TEXT("\\\r\n"), TEXT(""));
			Value.ReplaceInline(TEXT("\\\n"), TEXT(""));
			FRegexMatcher Include(IncludePattern, Value);
			if (Include.FindNext())
			{
				Result.Includes.Add(Include.GetCaptureGroup(1));
			}
		}
		else if (!Value.StartsWith(TEXT("//")) && !Value.StartsWith(TEXT("/*")))
		{
			Result.Tokens.Add({MoveTemp(Value), Line});
		}
	}
	return Result;
}

TArray<FString> ModuleIncludePaths(const FString& Root)
{
	TArray<FString> Paths{Root};
	TArray<FString> Modules;
	IFileManager::Get().FindFiles(Modules, *(Root / TEXT("*")), false, true);
	Modules.Sort();
	for (const FString& Module : Modules)
	{
		const FString Directory = Root / Module;
		Paths.Add(Directory);
		for (const TCHAR* Name : {TEXT("Public"), TEXT("Private"), TEXT("Classes")})
		{
			if (FPaths::DirectoryExists(Directory / Name))
			{
				Paths.Add(Directory / Name);
			}
		}
	}
	return Paths;
}

void ExpandFiles(TSet<FString>& Files, const TMap<FString, TArray<FString>>& Edges)
{
	TArray<FString> Pending = Files.Array();
	while (!Pending.IsEmpty())
	{
		if (const auto* Neighbors = Edges.Find(Pending.Pop(EAllowShrinking::No)))
		{
			for (const FString& Neighbor : *Neighbors)
			{
				if (!Files.Contains(Neighbor))
				{
					Files.Add(Neighbor);
					Pending.Add(Neighbor);
				}
			}
		}
	}
}

TArray<FString> FindModuleSources(const FString& Root, const FString& SDKHeaders)
{
	if (!FPaths::DirectoryExists(SDKHeaders))
	{
		return {};
	}
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
	TSet<FString> Candidates;
	for (const FString& File : Files)
	{
		const FString Full = FPaths::ConvertRelativePathToFull(File);
		if (IsSource(Full) && !Full.EndsWith(TEXT(".generated.h")) && FPaths::GetPath(Full) != Root)
		{
			Candidates.Add(Full);
		}
	}
	const TArray<FString> IncludePaths = ModuleIncludePaths(Root);
	TSet<FString> Selected;
	TMap<FString, TArray<FString>> Consumers, Dependencies;
	for (const FString& File : Candidates)
	{
		const auto Includes = Tokenize(ReadSource(File)).Includes;
		// UE-only files can sit next to SDK behaviors. Common Core headers use the Native SDK during packaging.
		if (Includes.ContainsByPredicate(
		        [](const FString& Include)
		        {
			        return Include.StartsWith(TEXT("UObject/")) || Include.StartsWith(TEXT("Engine/")) ||
			               Include.StartsWith(TEXT("GameFramework/")) || Include.StartsWith(TEXT("Modules/"));
		        }))
		{
			continue;
		}
		for (const FString& Include : Includes)
		{
			FString Match = FPaths::ConvertRelativePathToFull(FPaths::GetPath(File), Include);
			if (!Candidates.Contains(Match))
			{
				if (!FPaths::IsRelative(Include))
				{
					continue;
				}
				const FString SDKFile = FPaths::ConvertRelativePathToFull(SDKHeaders, Include);
				if ((Include.StartsWith(TEXT("Services/")) && Include.EndsWith(TEXT(".h"))) ||
				    (FPaths::IsUnderDirectory(SDKFile, SDKHeaders) && FPaths::FileExists(SDKFile)))
				{
					Selected.Add(File);
					continue;
				}
				for (const FString& Directory : IncludePaths)
				{
					Match = FPaths::ConvertRelativePathToFull(Directory, Include);
					if (Candidates.Contains(Match))
					{
						break;
					}
				}
			}
			if (Candidates.Contains(Match))
			{
				Consumers.FindOrAdd(Match).Add(File);
				Dependencies.FindOrAdd(File).Add(Match);
				if (IsUnit(File) && FPaths::GetBaseFilename(File) == FPaths::GetBaseFilename(Match))
				{
					Dependencies.FindOrAdd(Match).Add(File);
				}
			}
		}
	}
	ExpandFiles(Selected, Consumers);
	ExpandFiles(Selected, Dependencies);
	auto Result = Selected.Array();
	Result.Sort();
	return Result;
}

bool IsIdentifier(const FString& Value)
{
	return !Value.IsEmpty() && (FChar::IsAlpha(Value[0]) || Value[0] == TEXT('_')) &&
	       Algo::AllOf(Value, [](TCHAR Letter) { return FChar::IsAlnum(Letter) || Letter == TEXT('_'); });
}

struct FNativeClass
{
	FString Name;
	FString Base;
	int32 BodyLine = 0;
	bool bAbstract = false;
	TMap<FString, FString> Properties;
	TArray<FString> Functions;
	FString ServiceName;
	FString Implements;
	TArray<Env::FOperationDesc> Services;
	// Candidates are filtered against the direct SDK parent's published methods.
	TSet<FString> NullaryMethods;
};

bool IsAnnotation(const FString& Value)
{
	return Value == TEXT("UCLASS") || Value == TEXT("UPROPERTY") || Value == TEXT("UFUNCTION") ||
	       Value == TEXT("GENERATED_BODY");
}

class FReflectionReader
{
public:
	FReflectionReader(const FString& InPath, const TArray<FToken>& InTokens, const TArray<FString>& InModuleAPIs)
	    : Path(InPath), Tokens(InTokens), ModuleAPIs(InModuleAPIs)
	{
	}

	TArray<FNativeClass> Read() const
	{
		TArray<FNativeClass> Result;
		int32 Depth = 0;
		for (int32 Index = 0; Index < Tokens.Num();)
		{
			const FString& Name = Token(Index);
			if (Name == TEXT("UCLASS"))
			{
				Check(Depth == 0, Index, TEXT("Reflected classes must be declared at global scope."));
				Result.Add(ReadClass(Index));
			}
			else
			{
				Check(!IsAnnotation(Name), Index, TEXT("Reflection annotations require a UCLASS declaration."));
				Depth += (Name == TEXT("{")) - (Name == TEXT("}"));
				++Index;
			}
		}
		return Result;
	}

private:
	const FString& Token(int32 Index) const
	{
		static const FString Empty;
		return Tokens.IsValidIndex(Index) ? Tokens[Index].Value : Empty;
	}

	void Check(bool bValid, int32 Index, const TCHAR* Error) const
	{
		if (!bValid)
		{
			const int32 Line = Tokens.IsEmpty() ? 1 : Tokens[FMath::Clamp(Index, 0, Tokens.Num() - 1)].Line;
			Require(false, FString::Printf(TEXT("%s:%d: %s"), *Path, Line, Error));
		}
	}

	void Consume(int32& Index, const TCHAR* Name) const
	{
		Check(Token(Index) == Name, Index, *FString::Printf(TEXT("Expected '%s'."), Name));
		++Index;
	}

	int32 Close(int32 Index, const TCHAR* Open, const TCHAR* End) const
	{
		Consume(Index, Open);
		int32 Depth = 1;
		for (; Index < Tokens.Num(); ++Index)
		{
			const FString& Value = Token(Index);
			Depth += (Value == Open) - (Value == End);
			if (Depth == 0)
			{
				return Index;
			}
		}
		Check(false, Index, TEXT("Unclosed reflection declaration."));
		return Index;
	}

	FString Identifier(int32 Index) const
	{
		const FString& Value = Token(Index);
		Check(IsIdentifier(Value), Index, TEXT("Expected a C++ identifier."));
		return Value;
	}

	FString Specifier(int32& Index, const TCHAR* First = TEXT(""), const TCHAR* Second = TEXT("")) const
	{
		const int32 Begin = ++Index;
		Consume(Index, TEXT("("));
		FString Value;
		if (Token(Index) != TEXT(")"))
		{
			Value = Identifier(Index++);
			Check(Value == First || Value == Second, Begin, TEXT("Unsupported reflection specifier."));
		}
		Consume(Index, TEXT(")"));
		return Value;
	}

	FString ServiceType(int32& Index) const
	{
		const FString Name = Identifier(Index++);
		if (Name == TEXT("TModServiceObject"))
		{
			Consume(Index, TEXT("<"));
			const auto Class = Identifier(Index++);
			Consume(Index, TEXT(">"));
			return TEXT("view:") + Class;
		}
		return Name == TEXT("FString") ? TEXT("string") : Name;
	}

	void ReadService(FNativeClass& Class, int32& Index) const
	{
		const int32 Start = Index;
		Index += 3; // UFUNCTION ( ModService
		bool bAsync = false;
		while (Token(Index) == TEXT(","))
		{
			++Index;
			const FString Key = Identifier(Index++);
			if (Key == TEXT("Async"))
			{
				Check(!bAsync, Index, TEXT("Duplicate async service marker."));
				bAsync = true;
				continue;
			}
			Check(Key == TEXT("Name") || Key == TEXT("Implements"), Index, TEXT("Invalid service specifier."));
			Consume(Index, TEXT("="));
			FString& Value = Key == TEXT("Name") ? Class.ServiceName : Class.Implements;
			FString Current = Token(Index++);
			if (Current.StartsWith(TEXT("\"")) && Current.EndsWith(TEXT("\"")) && Current.Len() > 2)
			{
				Current = Current.Mid(1, Current.Len() - 2);
			}
			Check(IsIdentifier(Current) && (Value.IsEmpty() || Value == Current), Index,
			      TEXT("Expected one stable identifier per service class."));
			Value = Current;
		}
		Consume(Index, TEXT(")"));
		if (Token(Index) == TEXT("virtual"))
		{
			++Index;
		}
		auto& Method = Class.Services.AddDefaulted_GetRef();
		Method.bAsync = bAsync;
		Method.Result = ServiceType(Index);
		Method.Name = Identifier(Index++);
		Consume(Index, TEXT("("));
		bool bCompletion = false;
		while (Token(Index) != TEXT(")"))
		{
			Check(!bCompletion, Index, TEXT("The completion must be the last parameter."));
			if (Token(Index) == TEXT("TModServiceCompletion"))
			{
				Check(bAsync && Method.Result == TEXT("void"), Index,
				      TEXT("Async service methods must return void and accept a typed completion."));
				++Index;
				Consume(Index, TEXT("<"));
				Method.Result = ServiceType(Index);
				Consume(Index, TEXT(">"));
				Identifier(Index++);
				bCompletion = true;
			}
			else
			{
				const bool bConst = Token(Index) == TEXT("const");
				Index += int32(bConst);
				auto& Parameter = Method.Inputs.AddDefaulted_GetRef();
				Parameter.Type = ServiceType(Index);
				if (bConst)
				{
					Consume(Index, TEXT("&"));
				}
				Parameter.Name = Identifier(Index++);
			}
			if (Token(Index) != TEXT(")"))
			{
				Consume(Index, TEXT(","));
			}
		}
		++Index;
		Check(bCompletion == bAsync, Start, TEXT("An async service requires TModServiceCompletion<T>."));
	}

	// Only class-scope void declarations are candidates. Calls in function bodies,
	// unrelated identifiers and methods belonging to siblings do not register.
	void CollectMethod(FNativeClass& Class, int32 Index) const
	{
		if (Token(Index - 2) != TEXT("void") || !IsIdentifier(Token(Index - 1)) || Token(Index - 3) == TEXT("static"))
		{
			return;
		}
		int32 End = Index + 1;
		End += Token(End) == TEXT("void");
		if (Token(End) == TEXT(")") && Token(End + 1) != TEXT("const") && Token(End + 1) != TEXT("&") &&
		    Token(End + 1) != TEXT("volatile"))
		{
			Class.NullaryMethods.Add(Token(Index - 1));
		}
	}

	FNativeClass ReadClass(int32& Index) const
	{
		FNativeClass Class;
		Class.bAbstract = Specifier(Index, TEXT("Abstract")) == TEXT("Abstract");
		Consume(Index, TEXT("class"));
		Index += ModuleAPIs.Contains(Token(Index));
		Class.Name = Identifier(Index++);
		Index += Token(Index) == TEXT("final");
		Consume(Index, TEXT(":"));
		Consume(Index, TEXT("public"));
		Class.Base = Identifier(Index++);
		const int32 End = Close(Index++, TEXT("{"), TEXT("}"));
		while (Index < End)
		{
			const FString& Value = Token(Index);
			if (Value == TEXT("GENERATED_BODY"))
			{
				Check(Class.BodyLine == 0, Index, TEXT("Duplicate GENERATED_BODY."));
				Class.BodyLine = Tokens[Index].Line;
				Specifier(Index);
			}
			else if (Value == TEXT("UPROPERTY"))
			{
				ReadProperty(Class, Index, End);
			}
			else if (Value == TEXT("UFUNCTION"))
			{
				if (Token(Index + 1) == TEXT("(") && Token(Index + 2) == TEXT("ModService"))
				{
					ReadService(Class, Index);
					continue;
				}
				Specifier(Index);
				const int32 Start = Index;
				while (Index < End && Token(Index) != TEXT("(") && Token(Index) != TEXT(";") &&
				       Token(Index) != TEXT("{") && !IsAnnotation(Token(Index)))
				{
					++Index;
				}
				Check(Index > Start && Token(Index) == TEXT("("), Index, TEXT("Expected an instance method."));
				const FString Name = Identifier(Index - 1);
				Check(!Class.Functions.Contains(Name), Index, TEXT("Overloaded UFUNCTION."));
				Class.Functions.Add(Name);
				CollectMethod(Class, Index);
				Index = Close(Index, TEXT("("), TEXT(")")) + 1;
			}
			else if (Value == TEXT("{") || Value == TEXT("("))
			{
				if (Value == TEXT("("))
				{
					CollectMethod(Class, Index);
				}
				Index = Close(Index, *Value, Value == TEXT("{") ? TEXT("}") : TEXT(")")) + 1;
			}
			else
			{
				Check(Value != TEXT("UCLASS"), Index, TEXT("Nested reflected classes are unsupported."));
				++Index;
			}
		}
		Check(Class.BodyLine != 0, Index, TEXT("UCLASS requires GENERATED_BODY."));
		Index = End + 1;
		return Class;
	}

	void ReadProperty(FNativeClass& Class, int32& Index, int32 End) const
	{
		const FString Flag = Specifier(Index, TEXT("SaveGame"), TEXT("Transient"));
		const int32 Start = Index;
		int32 TemplateDepth = 0;
		while (Index < End)
		{
			const FString& Value = Token(Index);
			if (Value == TEXT(";") || Value == TEXT("=") || Value == TEXT("{") || Value == TEXT("(") ||
			    Value == TEXT("["))
			{
				break;
			}
			Check(!IsAnnotation(Value) && (Value != TEXT(",") || TemplateDepth > 0), Index,
			      TEXT("Expected a single reflected property."));
			TemplateDepth += (Value == TEXT("<")) - (Value == TEXT(">"));
			++Index;
		}
		const FString& EndToken = Token(Index);
		Check(Index > Start + 1 && (EndToken == TEXT(";") || EndToken == TEXT("=") || EndToken == TEXT("{")), Index,
		      TEXT("Expected an instance property with an optional initializer."));
		const FString Name = Identifier(Index - 1);
		Check(!Class.Properties.Contains(Name), Index, TEXT("Duplicate reflected property."));
		Class.Properties.Add(Name, Flag.IsEmpty() ? TEXT("None") : Flag);
		if (EndToken == TEXT("{"))
		{
			Index = Close(Index, TEXT("{"), TEXT("}")) + 1;
		}
	}

	const FString& Path;
	const TArray<FToken>& Tokens;
	const TArray<FString>& ModuleAPIs;
};

FString EmitClass(const FNativeClass& Class, const FString& Prefix)
{
	TArray<FString> Lines{
	    FString::Printf(TEXT("#define %s_%d_BODY"), *Prefix, Class.BodyLine),
	    TEXT("public:"),
	    TEXT("using ThisClass = ") + Class.Name + TEXT(";"),
	    TEXT("using Super = ") + Class.Base + TEXT(";"),
	    FString(Class.bAbstract ? TEXT("static constexpr bool UMFAbstract = true;")
	                            : TEXT("static constexpr bool UMFAbstract = false;")),
	    TEXT("static const UClass& StaticClass() {"),
	    TEXT("static const UClass Type = [] {"),
	    FString::Printf(TEXT("UClass Data(\"%s\", &Super::StaticClass());"), *Class.Name),
	};
	for (const auto& Property : Class.Properties)
	{
		Lines.Add(FString::Printf(TEXT("Data.AddProperty<&ThisClass::%s>(\"%s\", EPropertyFlags::%s);"), *Property.Key,
		                          *Property.Key, *Property.Value));
	}
	for (const FString& Name : Class.Functions)
	{
		Lines.Add(FString::Printf(TEXT("Data.AddFunction<&ThisClass::%s>(\"%s\");"), *Name, *Name));
	}
	Lines.Append({TEXT("return Data;"), TEXT("}();"), TEXT("return Type;"), TEXT("}"),
	              TEXT("const UClass& GetClass() const override { return StaticClass(); }"), TEXT("private:"),
	              TEXT("friend struct ::Mod::Native::FExtensionChannels;")});
	return FString::Join(Lines, TEXT(" \\\n")) + TEXT("\n");
}

void Snapshot(const FString& File, const FString& Relative, FModNativeSources& Sources,
              TArray<TSharedPtr<FJsonValue>>& Inventory, TArray<FString>& OutFiles)
{
	FString Normalized = Relative;
	FPaths::NormalizeFilename(Normalized);
	Require(!Normalized.StartsWith(TEXT("../")) && FPaths::IsRelative(Normalized) && !Normalized.Contains(TEXT("\"")) &&
	            !Normalized.Contains(TEXT("\n")) && !Normalized.Contains(TEXT("\r")) && !Normalized.Contains(TEXT(":")),
	        TEXT("Invalid native source path: ") + File);
	const FString Destination = Sources.Root / Normalized;
	auto& Files = IFileManager::Get();
	Require(Files.MakeDirectory(*FPaths::GetPath(Destination), true) &&
	            Files.Copy(*Destination, *File, false) == COPY_OK &&
	            RecordPackageSource(Destination, TEXT("Native/") + Normalized, Inventory),
	        TEXT("Could not snapshot native source: ") + File);
	OutFiles.Add(Destination);
}

// Resolve only records and enums reachable from explicitly marked service methods.
void ResolveValueTypes(Env::FServiceDesc& Service, const FString& Namespace,
                       const TMap<FString, TArray<FToken>>& Declarations, const FServiceImport* Imported)
{
	TSet<FString> Visiting;
	TSet<FString> Resolved;
	auto Resolve = [&](auto& Self, FString& Name) -> void
	{
		const auto* Declaration = Declarations.Find(Name);
		if (!Declaration)
		{
			// A type from the generated Services header already supplies its codec.
			const FString Qualified = Namespace + TEXT(".") + Name;
			if (Imported && Imported->Contract.FindType(Qualified))
			{
				Name = Qualified;
			}
			return;
		}
		const FString Local = Name;
		Name = Namespace + TEXT(".") + Local;
		if (Resolved.Contains(Name))
		{
			return;
		}
		Require(Visiting.Num() < 16 && !Visiting.Contains(Name), TEXT("Recursive service type: ") + Local);
		Visiting.Add(Name);
		Env::FTypeDesc Type;
		Type.Id = Name;
		const auto& Tokens = *Declaration;
		int32 Index = 1;
		auto Next = [&]() -> FString
		{
			Require(Tokens.IsValidIndex(Index), TEXT("Incomplete public value type: ") + Local);
			return Tokens[Index++].Value;
		};
		if (Tokens[0].Value == TEXT("enum"))
		{
			int64 Value = 0;
			while (Index < Tokens.Num())
			{
				const auto Symbol = Next();
				Require(IsIdentifier(Symbol) && !Type.Enumerators.Contains(Symbol),
				        TEXT("Invalid service enum member: ") + Symbol);
				if (Index < Tokens.Num() && Tokens[Index].Value == TEXT("="))
				{
					++Index;
					FString Literal;
					while (Index < Tokens.Num() && Tokens[Index].Value != TEXT(","))
					{
						Literal += Next();
					}
					Require(LexTryParseString(Value, *Literal) && Literal == LexToString(Value),
					        TEXT("Expected an integer enum literal on ") + Symbol);
				}
				Require(Value < MAX_int64, TEXT("Service enum value out of range."));
				Type.Enumerators.Add(Symbol, Value++);
				++Index;
			}
		}
		else
		{
			while (Index < Tokens.Num())
			{
				Env::FFieldDesc Field;
				Field.Type = Next();
				if (Field.Type == TEXT("FString"))
				{
					Field.Type = TEXT("string");
				}
				Field.Name = Next();
				Require(IsIdentifier(Field.Name), TEXT("Expected a data field on ") + Local);
				if (Index < Tokens.Num() && (Tokens[Index].Value == TEXT("=") || Tokens[Index].Value == TEXT("{")))
				{
					while (Index < Tokens.Num() && Tokens[Index].Value != TEXT(";"))
					{
						++Index;
					}
				}
				Require(Next() == TEXT(";"), TEXT("Expected a simple public service value: ") + Local);
				Self(Self, Field.Type);
				Type.Fields.Add(MoveTemp(Field));
			}
		}
		Visiting.Remove(Name);
		Resolved.Add(Name);
		Service.Types.Add(MoveTemp(Type));
	};
	for (auto& Method : Service.Methods)
	{
		for (auto& Input : Method.Inputs)
		{
			Resolve(Resolve, Input.Type);
		}
		Resolve(Resolve, Method.Result);
	}
}

void CollectValueDeclarations(const TArray<FToken>& Tokens, TMap<FString, TArray<FToken>>& Out)
{
	for (int32 I = 0; I + 2 < Tokens.Num(); ++I)
	{
		const bool bEnum = Tokens[I].Value == TEXT("enum");
		if (!bEnum && Tokens[I].Value != TEXT("struct"))
		{
			continue;
		}
		int32 Begin = I + 1;
		if (bEnum && Tokens[Begin].Value == TEXT("class"))
		{
			++Begin;
		}
		const FString Name = Tokens[Begin++].Value;
		if (bEnum && Tokens.IsValidIndex(Begin) && Tokens[Begin].Value == TEXT(":"))
		{
			Begin += 2;
		}
		if (!Tokens.IsValidIndex(Begin) || !IsIdentifier(Name) || Tokens[Begin++].Value != TEXT("{"))
		{
			continue;
		}
		int32 Depth = 1;
		int32 End = Begin;
		while (End < Tokens.Num() && Depth)
		{
			Depth += (Tokens[End].Value == TEXT("{")) - (Tokens[End].Value == TEXT("}"));
			++End;
		}
		if (Depth == 0)
		{
			auto& Body = Out.Add(Name);
			Body.Add(Tokens[I]);
			Body.Append(Tokens.GetData() + Begin, End - Begin - 1);
			I = End - 1;
		}
	}
}

void GenerateReflection(const TArray<FString>& Files, FModNativeSources& Sources, FAuthorServices& Services)
{
	TSet<FString> Names, Headers;
	TArray<FNativeClass> Classes;
	TMap<FString, TArray<FToken>> ValueTypes;
	TSet<FString> UsedHeaders, ReferencedMethods, ImportedNamespaces, Calls;
	FString Includes = TEXT("#define UMF_WASM_REGISTRATION 1\n#include \"GameNativeSDK.h\"\n");
	for (const FString& File : Files)
	{
		const FSourceTokens Lexed = Tokenize(ReadSource(File));
		CollectValueDeclarations(Lexed.Tokens, ValueTypes);
		for (const auto& Header : Lexed.Includes)
		{
			if (Header.StartsWith(TEXT("Services/")) && Header.EndsWith(TEXT(".h")))
			{
				UsedHeaders.Add(FPaths::GetBaseFilename(Header));
			}
		}
		// A header can be included solely for its data types. Do not add a runtime dependency until
		// code actually references a method, qualified or imported by a using declaration.
		for (int32 Index = 0; Index < Lexed.Tokens.Num(); ++Index)
		{
			const auto& Token = Lexed.Tokens[Index];
			const auto& Tokens = Lexed.Tokens;
			if (Index >= 2 && Tokens[Index - 1].Value == TEXT("::") && IsIdentifier(Token.Value))
			{
				ReferencedMethods.Add(Tokens[Index - 2].Value + TEXT("::") + Token.Value);
			}
			if (Index >= 2 && Tokens[Index - 1].Value == TEXT("::") && Tokens[Index - 2].Value == TEXT("Services") &&
			    Index + 1 < Tokens.Num() && Tokens[Index + 1].Value == TEXT(";"))
			{
				ImportedNamespaces.Add(Token.Value);
			}
			if (Index + 1 < Tokens.Num() && Tokens[Index + 1].Value == TEXT("(") && IsIdentifier(Token.Value))
			{
				Calls.Add(Token.Value);
			}
			Require(Token.Value != TEXT("UMF_OpenGameInstanceV0"),
			        File + TEXT(": native Mod entry points are unsupported."));
			if (IsIdentifier(Token.Value))
			{
				Sources.Identifiers.Add(Token.Value);
			}
			else if (Token.Value.StartsWith(TEXT("\"")) && Token.Value.EndsWith(TEXT("\"")))
			{
				Sources.StringLiterals.Add(Token.Value.Mid(1, Token.Value.Len() - 2));
			}
		}
		Require(!Lexed.Includes.Contains(TEXT("ModExtensionABI.h")),
		        File + TEXT(": direct C ABI Mods are unsupported."));
		const auto Reflected = FReflectionReader(File, Lexed.Tokens, Sources.ModuleAPIMacros).Read();
		if (Reflected.IsEmpty())
		{
			if (IsUnit(File))
			{
				Sources.Units.Add(File);
			}
			continue;
		}

		const FString GeneratedName = FPaths::GetBaseFilename(File) + TEXT(".generated.h");
		Require(!Lexed.Includes.IsEmpty() && Lexed.Includes.Last() == GeneratedName &&
		            Algo::Count(Lexed.Includes, GeneratedName) == 1 && !Headers.Contains(GeneratedName.ToLower()),
		        File + TEXT(": include ") + GeneratedName + TEXT(" once after the other headers."));
		Headers.Add(GeneratedName.ToLower());
		FString Relative = File;
		FPaths::MakePathRelativeTo(Relative, *(Sources.Root + TEXT("/")));
		const FString Prefix = FString::Printf(TEXT("UMF_GENERATED_%d"), Headers.Num());
		FString Content = TEXT("#pragma once\n#include \"ModReflection.h\"\n#undef UMF_CURRENT_FILE\n"
		                       "#define UMF_CURRENT_FILE ") +
		                  Prefix + TEXT("\n");
		for (const FNativeClass& Class : Reflected)
		{
			Require(!Names.Contains(Class.Name), File + TEXT(": duplicate reflected class ") + Class.Name);
			Names.Add(Class.Name);
			Classes.Add(Class);
			Sources.ReflectedBases.Add(Class.Base);
			Content += EmitClass(Class, Prefix);
		}
		WriteSource(Sources.Generated / GeneratedName, Content);
		Includes += FString::Printf(TEXT("#include \"%s\"\n"), *Relative);
	}
	TMap<FString, const FServiceImport*> SourcesByHeader;
	for (const auto& Pair : Services.Imports)
	{
		SourcesByHeader.Add(NativeServiceName(Pair.Key), &Pair.Value);
	}
	for (const auto& Name : UsedHeaders)
	{
		const auto* Service = SourcesByHeader.FindRef(Name);
		if (!Service)
		{
			// Publish our own declarations before reporting a missing peer in a mutual dependency.
			Services.Used.Add(Name);
			continue;
		}
		const auto IsUsed = [&](const FString& Method)
		{
			return ReferencedMethods.Contains(Name + TEXT("::") + Method) ||
			       (ImportedNamespaces.Contains(Name) && Calls.Contains(Method));
		};
		if (IsUsed(TEXT("AcquireService")) ||
		    Service->Contract.Methods.ContainsByPredicate([&](const auto& Method) { return IsUsed(Method.Name); }))
		{
			Services.Used.Add(Service->Contract.Name);
		}
	}
	if (Classes.IsEmpty())
	{
		// Files containing only helpers contribute no WASM implementation.
		Sources.Units.Reset();
		return;
	}

	// This registry is generated from the SDK's resolved model. It includes
	// inherited SDK callbacks, lifecycle signatures and channel-only owners.
	TSharedPtr<FJsonObject> Registry;
	const FString RegistryText = ReadSource(Sources.SDKHeaders / TEXT("ModWasmTypes.json"));
	Require(FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RegistryText), Registry) && Registry.IsValid() &&
	            FPaths::FileExists(Sources.SDKHeaders / TEXT("GameNativeSDK.h")),
	        TEXT("Missing or invalid WASM SDK type registry."));
	const FString Prefix = Registry->GetStringField(TEXT("factoryPrefix"));
	const TArray<TSharedPtr<FJsonValue>>* Published = nullptr;
	Require(Registry->TryGetArrayField(TEXT("types"), Published) && !Published->IsEmpty(),
	        TEXT("Missing published WASM SDK classes."));
	Require(IsIdentifier(Prefix), TEXT("Invalid WASM factory prefix."));
	TMap<FString, TSharedPtr<FJsonObject>> SDKTypes;
	for (const auto& Value : *Published)
	{
		const auto Type = Value->AsObject();
		Require(Type.IsValid(), TEXT("Malformed published WASM SDK type."));
		const FString Name = Type->GetStringField(TEXT("class"));
		Require(IsIdentifier(Name) && !SDKTypes.Contains(Name) && !Names.Contains(Name),
		        TEXT("Conflicting SDK class: ") + Name);
		SDKTypes.Add(Name, Type);
	}
	const TSharedPtr<FJsonObject>* Aliases = nullptr;
	Registry->TryGetObjectField(TEXT("aliases"), Aliases);
	TMap<FString, FString> Parents;
	for (const auto& Class : Classes)
	{
		FString Canonical;
		if (!Aliases || !(*Aliases)->TryGetStringField(Class.Base, Canonical))
		{
			Canonical = Class.Base;
		}
		Parents.Add(Class.Name, Canonical);
	}

	FString Definitions = TEXT("\nnamespace Mod::Native\n{\ntemplate <class T> concept IsBehavior = requires { "
	                           "typename T::UMFInterface; };\nvoid RegisterCompiledTypes(FProgram& Program)\n{\n");
	FString Factories;
	TSet<FString> EmittedTypes;
	for (const FNativeClass& Class : Classes)
	{
		Definitions +=
		    FString::Printf(TEXT("\tFWorld::Classes().emplace(%s::StaticClass().GetName(), &%s::StaticClass());\n"),
		                    *Class.Name, *Class.Name);
		const FString& Base = Parents.FindChecked(Class.Name);
		if (!SDKTypes.Contains(Base))
		{
			Require(Class.Services.IsEmpty(), Class.Name + TEXT(": services require a concrete SDK receiver."));
			// A reflected helper may inherit other helpers. It must not hide
			// a second extension layer behind an alias or an abstract class.
			FString Ancestor = Base;
			for (int32 Depth = 0; const auto* Parent = Parents.Find(Ancestor); ++Depth)
			{
				Require(Depth < Parents.Num(), TEXT("Cyclic Mod class hierarchy: ") + Class.Name);
				Ancestor = *Parent;
				Require(!SDKTypes.Contains(Ancestor), Class.Name + TEXT(": inherit the SDK type directly."));
			}
			Definitions +=
			    FString::Printf(TEXT("\tstatic_assert(!std::derived_from<%s, UModInstance> && !IsBehavior<%s>, ")
			                        TEXT("\"An extension must directly inherit a published SDK class\");\n"),
			                    *Class.Name, *Class.Name);
			continue;
		}
		if (Class.bAbstract)
		{
			continue;
		}

		const auto& Type = SDKTypes.FindChecked(Base);
		const FString ParentId = Type->GetStringField(TEXT("id"));
		const FString Scope = Type->GetStringField(TEXT("scope"));
		const FString Id = TEXT("cpp:") + Class.Name;
		const FString Entry = Prefix + Class.Name;
		const bool bPersistent = Scope == TEXT("GameInstance");
		Require(!ParentId.IsEmpty() && (bPersistent || Scope == TEXT("World")),
		        TEXT("Unpublished SDK parent for ") + Class.Name);

		TArray<TSharedPtr<FJsonValue>> Callbacks;
		FString Current = Base;
		for (int32 Depth = 0; const auto* SDKType = SDKTypes.Find(Current); ++Depth)
		{
			Require(Depth < SDKTypes.Num(), TEXT("Cyclic SDK hierarchy: ") + Base);
			for (const auto& Value : (*SDKType)->GetArrayField(TEXT("callbacks")))
			{
				const auto Method = Value->AsObject();
				Require(Method.IsValid(), TEXT("Malformed published WASM callback."));
				const FString MethodName = Method->GetStringField(TEXT("method"));
				FString Checker;
				if (Method->TryGetStringField(TEXT("checker"), Checker))
				{
					Require(IsIdentifier(Checker), TEXT("Invalid SDK channel checker."));
					Checker += TEXT("::");
				}
				Require(IsIdentifier(MethodName), TEXT("Invalid SDK callback name."));
				const bool bOverrides = Class.NullaryMethods.Contains(MethodName);
				// The lexical snapshot is needed before the compiler runs. Fail
				// the generated unit if preprocessing changed the actual override.
				Definitions += FString::Printf(TEXT("\tstatic_assert(FExtensionChannels::%sOverrides_%s<%s>() == %s, ")
				                                   TEXT("\"WASM callback declaration mismatch: %s::%s\");\n"),
				                               *Checker, *MethodName, *Class.Name,
				                               bOverrides ? TEXT("true") : TEXT("false"), *Class.Name, *MethodName);
				if (!bOverrides)
				{
					continue;
				}
				const auto Callback = MakeShared<FJsonObject>();
				for (const TCHAR* Key : {TEXT("operationId"), TEXT("signatureId"), TEXT("stage")})
				{
					Callback->SetStringField(Key, Method->GetStringField(Key));
				}
				Callbacks.Add(MakeShared<FJsonValueObject>(Callback));
			}
			if (!(*SDKType)->TryGetStringField(TEXT("base"), Current))
			{
				break;
			}
		}

		auto Implementation = MakeShared<FJsonObject>();
		Implementation->SetStringField(TEXT("classId"), Id);
		Implementation->SetStringField(TEXT("parentTypeId"), ParentId);
		Implementation->SetStringField(TEXT("scope"), Scope);
		Implementation->SetStringField(TEXT("executorId"), TEXT("Wasm"));
		Implementation->SetStringField(TEXT("entry"), Entry);
		Implementation->SetArrayField(TEXT("callbacks"), MoveTemp(Callbacks));
		Sources.Implementations.Add(MakeShared<FJsonValueObject>(Implementation));

		Definitions +=
		    FString::Printf(TEXT("\t{\n\t\tFClass Descriptor{\"%s\", %s, \"%s\", %s, {}, {}};\n"), *Id,
		                    bPersistent ? TEXT("Wire::InstanceType") : *(Class.Name + TEXT("::Super::GameTypeId")),
		                    *Entry, bPersistent ? TEXT("true") : TEXT("false"));
		Definitions += bPersistent
		                   ? FString::Printf(TEXT("\t\tFExtensionChannels::Lifecycle<%s>(Descriptor);\n"), *Class.Name)
		                   : FString::Printf(TEXT("\t\t%s::UMFRegister<%s>(Descriptor);\n"), *Base, *Class.Name);
		if (!Class.Services.IsEmpty())
		{
			FServiceExport Export;
			Export.ClassId = Id;
			auto& Service = Export.Contract;
			Service.Name = Class.ServiceName.IsEmpty() ? Class.Name.RightChop(1) : Class.ServiceName;
			Service.bGameInstance = bPersistent;
			Service.Methods = Class.Services;
			const auto* Imported = Services.FindInterface(Class.Implements);
			FString Namespace = Services.ModId;
			if (Imported)
			{
				Namespace = Imported->Contract.TypeId.Left(32);
			}
			const auto ResolveView = [&](FString& Type)
			{
				if (Type.StartsWith(TEXT("view:")))
				{
					const auto* View = SDKTypes.Find(Type.RightChop(5));
					Require(View != nullptr, TEXT("Unknown service object projection: ") + Type);
					Type = TEXT("object:") + (*View)->GetStringField(TEXT("id"));
				}
			};
			for (auto& Method : Service.Methods)
			{
				ResolveView(Method.Result);
				for (auto& Field : Method.Inputs)
				{
					ResolveView(Field.Type);
				}
			}
			ResolveValueTypes(Service, Namespace, ValueTypes, Imported);
			TArray<Env::FTypeDesc> Unique;
			for (const auto& TypeDesc : Service.Types)
			{
				if (!EmittedTypes.Contains(TypeDesc.Id))
				{
					EmittedTypes.Add(TypeDesc.Id);
					Unique.Add(TypeDesc);
				}
			}
			FString Error;
			if (!Services.Publish(MoveTemp(Export), Class.Implements, Error))
			{
				Require(false, Error);
			}
			Includes += ServiceCodecs(Unique, TEXT("::"));
			const auto& PublishedService = Services.Exports.Last().Contract;
			for (const auto& Method : PublishedService.Methods)
			{
				Definitions += FString::Printf(
				    TEXT("\t\tDescriptor.Services.push_back(Service::Bind<&%s::%s, %s>(\"%s\", \"%s\", \"%s\"));\n"),
				    *Class.Name, *Method.Name, Method.bAsync ? TEXT("true") : TEXT("false"), *PublishedService.Name,
				    *Method.Name, *Method.Signature);
			}
		}
		Definitions += TEXT("\t\tProgram.Classes.push_back(std::move(Descriptor));\n\t}\n");
		Factories += FString::Printf(TEXT("extern \"C\" __attribute__((export_name(\"%s\"))) int32 %s(uint64 Id)\n")
		                                 TEXT("{\n\treturn FProgram::Get().Create<%s>(Id, \"%s\");\n}\n"),
		                             *Entry, *Entry, *Class.Name, *Entry);
	}
	Sources.bReflected = !Sources.Implementations.IsEmpty();
	if (Sources.bReflected)
	{
		const FString Registration = Sources.Generated / TEXT("ModRegistration.cpp");
		WriteSource(Registration, Includes + Definitions + TEXT("}\n") + Factories + TEXT("}\n"));
		Sources.Units.Add(Registration);
	}
	else
	{
		// Auxiliary types alone have no entry. A blueprint-only package is valid.
		Sources.Units.Reset();
	}
}
} // namespace

bool PrepareModNativeSources(const FString& SDK, const FString& Work, FAuthorServices& Services,
                             FModNativeSources& OutSources, TArray<TSharedPtr<FJsonValue>>& OutInventory,
                             FString& OutError)
{
	OutSources = {};
	OutError.Reset();
	const int32 InitialInventory = OutInventory.Num();
	try
	{
		const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		const FString Native = Project / TEXT("Native");
		const FString Source = Project / TEXT("Source");
		OutSources.SDKHeaders = SDK / TEXT("Native/Include/SDK/Public");
		OutSources.Root = Work / TEXT("Native");
		OutSources.Generated = Work / TEXT("NativeGenerated");
		auto& Files = IFileManager::Get();
		TArray<FString> Candidates, Selected;
		Files.FindFilesRecursive(Candidates, *Native, TEXT("*"), true, false);
		Candidates.Sort();
		for (const FString& File : Candidates)
		{
			FString Relative = File;
			Require(IsSource(File) && FPaths::MakePathRelativeTo(Relative, *(Native + TEXT("/"))),
			        TEXT("Unsupported file in the native source directory: ") + File);
			Snapshot(File, Relative, OutSources, OutInventory, Selected);
		}
		const auto ModuleSources = FindModuleSources(Source, OutSources.SDKHeaders);
		for (const FString& File : ModuleSources)
		{
			FString Relative = File;
			Require(FPaths::MakePathRelativeTo(Relative, *(Source + TEXT("/"))), TEXT("Invalid module source path."));
			FPaths::NormalizeFilename(Relative);
			int32 Separator;
			if (Relative.FindChar(TEXT('/'), Separator))
			{
				const auto ModuleAPI = Relative.Left(Separator).ToUpper() + TEXT("_API");
				if (IsIdentifier(ModuleAPI))
				{
					OutSources.ModuleAPIMacros.AddUnique(ModuleAPI);
				}
			}
			Snapshot(File, TEXT("Source/") + Relative, OutSources, OutInventory, Selected);
		}
		if (!ModuleSources.IsEmpty())
		{
			for (const TCHAR* Header : {TEXT("CoreMinimal.h"), TEXT("CoreTypes.h")})
			{
				WriteSource(OutSources.Generated / Header, TEXT("#pragma once\n#include \"UObject.h\"\n"));
			}
		}
		OutSources.IncludeDirectories = ModuleIncludePaths(OutSources.Root / TEXT("Source"));
		OutSources.IncludeDirectories.AddUnique(OutSources.Root);
		OutSources.IncludeDirectories.AddUnique(OutSources.Generated);
		OutSources.IncludeDirectories.AddUnique(OutSources.SDKHeaders);
		GenerateReflection(Selected, OutSources, Services);
		OutSources.AssetSources = MoveTemp(Selected);
		return true;
	}
	catch (const std::exception& Error)
	{
		OutSources = {};
		OutInventory.SetNum(InitialInventory);
		OutError = UTF8_TO_TCHAR(Error.what());
		return false;
	}
}

bool CollectNativeAssetReferences(const FString& SDK, const FModNativeSources& Native, FAssetReferences& Out,
                                  FString& Error)
{
	try
	{
		TArray<FString> Files = Native.AssetSources;
		if (Native.Root.IsEmpty())
		{
			const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			Files = FindModuleSources(Root / TEXT("Source"), SDK / TEXT("Native/Include/SDK/Public"));
			IFileManager::Get().FindFilesRecursive(Files, *(Root / TEXT("Native")), TEXT("*"), true, false);
		}
		for (const FString& File : Files)
		{
			if (!IsSource(File))
			{
				continue;
			}
			const auto Lexed = Tokenize(ReadSource(File));
			const auto& Tokens = Lexed.Tokens;
			const FString Empty;
			auto At = [&](int32 I) -> const FString& { return Tokens.IsValidIndex(I) ? Tokens[I].Value : Empty; };
			FString Owner;
			int32 Depth = 0;
			for (int32 I = 0; I < Tokens.Num(); ++I)
			{
				const FString& Name = At(I);
				if (!Depth && Name == TEXT("class"))
				{
					const FString Id = TEXT("cpp:") + At(I + 1 + Native.ModuleAPIMacros.Contains(At(I + 1)));
					if (Native.Implementations.ContainsByPredicate(
					        [&](const auto& Item) { return Item->AsObject()->GetStringField(TEXT("classId")) == Id; }))
					{
						Owner = Id;
					}
				}
				Depth += (Name == TEXT("{")) - (Name == TEXT("}"));
				if (!Depth && (Name == TEXT("}") || Name == TEXT(";")))
				{
					Owner.Reset();
				}
				const int32 TypeIndex = I + 2 + (At(I + 2) == TEXT("class"));
				if ((Name != TEXT("TModObjectRef") && Name != TEXT("TModSoftObjectRef") &&
				     Name != TEXT("TModClassRef") && Name != TEXT("TModSoftClassRef")) ||
				    At(I + 1) != TEXT("<") || !IsIdentifier(At(TypeIndex)) || At(TypeIndex + 1) != TEXT(">"))
				{
					continue;
				}
				int32 J = TypeIndex + 2;
				const bool bField = IsIdentifier(At(J));
				J += bField;
				const bool bAssign = At(J) == TEXT("=");
				J += bAssign;
				const bool bBrace = At(J) == TEXT("{");
				const bool bParen = At(J) == TEXT("(");
				if (!bAssign && !bBrace && !bParen)
				{
					continue;
				}
				J += bBrace || bParen;
				const bool bText = At(J) == TEXT("TEXT") && At(J + 1) == TEXT("(");
				J += bText ? 2 : 0;
				if (At(J) == TEXT("}") || At(J) == TEXT(")") || (bField && bParen && !At(J).StartsWith(TEXT("\""))))
				{
					continue;
				}
				const auto& Literal = At(J++);
				FAssetReference Ref;
				Ref.Type = At(TypeIndex);
				if (Ref.Type.Len() > 1 && (Ref.Type[0] == 'U' || Ref.Type[0] == 'A') && FChar::IsUpper(Ref.Type[1]))
				{
					Ref.Type.RightChopInline(1);
				}
				Ref.bClass = Name.EndsWith(TEXT("ClassRef"));
				Ref.bSoft = Name.StartsWith(TEXT("TModSoft"));
				if (bField && Depth == 1 && At(I - 1) != TEXT("static") && At(I - 2) != TEXT("static"))
				{
					Ref.Owner = Owner;
				}
				Ref.Source = Literal.Len() > 2 ? Literal.Mid(1, Literal.Len() - 2) : FString();
				Require(
				    Literal.StartsWith(TEXT("\"")) && Literal.EndsWith(TEXT("\"")) &&
				        (!bText || At(J++) == TEXT(")")) &&
				        At(J) == (bBrace   ? TEXT("}")
				                  : bParen ? TEXT(")")
				                           : TEXT(";")) &&
				        Out.Add(MoveTemp(Ref)),
				    FString::Printf(TEXT("%s:%d: expected a literal /Game asset reference."), *File, Tokens[I].Line));
			}
		}
		return true;
	}
	catch (const std::exception& Exception)
	{
		Error = UTF8_TO_TCHAR(Exception.what());
		return false;
	}
}

TSharedRef<FJsonObject> DeclareNativeContracts(const FModNativeSources& Sources, const FJsonObject& Settings)
{
	TSet<FString> Automatic;
	for (const auto& Implementation : Sources.Implementations)
	{
		for (const auto& Callback : Implementation->AsObject()->GetArrayField(TEXT("callbacks")))
		{
			const auto Entry = Callback->AsObject();
			if (Entry->GetStringField(TEXT("stage")) != TEXT("Lifecycle"))
			{
				Automatic.Add(Entry->GetStringField(TEXT("operationId")));
			}
		}
	}
	TArray<TSharedPtr<FJsonValue>> Contracts;
	for (const auto& Value : Settings.GetArrayField(TEXT("extensions")))
	{
		const auto Entry = Value->AsObject();
		const FString Id = Entry->GetStringField(TEXT("id"));
		FString Symbol = TEXT("UMF_Ext_") + Id;
		for (TCHAR& Letter : Symbol)
		{
			if (!FChar::IsAlnum(Letter))
			{
				Letter = TEXT('_');
			}
		}
		FString Delegate;
		const bool bOverride = Automatic.Contains(Id);
		const bool bDelegate =
		    Entry->TryGetStringField(TEXT("delegate"), Delegate) && Sources.Identifiers.Contains(Delegate);
		if (bOverride || bDelegate || Sources.StringLiterals.Contains(Id) ||
		    Sources.Identifiers.Contains(Symbol + TEXT("_ID")))
		{
			const auto Contract = MakeShared<FJsonObject>();
			Contract->SetStringField(TEXT("id"), Id);
			Contract->SetStringField(TEXT("signature"), Entry->GetStringField(TEXT("signatureHash")));
			Contracts.Add(MakeShared<FJsonValueObject>(Contract));
		}
	}
	const auto Extensions = MakeShared<FJsonObject>();
	Extensions->SetNumberField(TEXT("schemaVersion"), 0);
	Extensions->SetArrayField(TEXT("contracts"), MoveTemp(Contracts));
	Extensions->SetArrayField(TEXT("implementations"), Sources.Implementations);
	return Extensions;
}
} // namespace Mod::Editor
