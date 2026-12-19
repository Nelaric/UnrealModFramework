// Copyright (c) 2026 Nelaric Contributors
// Generate C++ caller projections from data-only service declarations.
#include "ModAuthorServices.h"
#include "ModArchiveWriter.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace Mod::Editor
{
namespace
{
// Contract::Finalize validates every type and identifier before it can become source text.
FString NativeValue(const FString& Type, const FString& Prefix)
{
	if (Type == TEXT("string"))
	{
		return TEXT("FString");
	}
	if (Type.StartsWith(TEXT("object:"), ESearchCase::CaseSensitive))
	{
		return TEXT("::Mod::Native::FServiceObject");
	}
	FString Owner, Local;
	return Type.Split(TEXT("."), &Owner, &Local) ? Prefix + Local : Type;
}

bool OrderTypes(const Env::FServiceDesc& Contract, TArray<Env::FTypeDesc>& Ordered)
{
	TSet<FString> Seen;
	TSet<FString> LocalNames;
	while (Seen.Num() < Contract.Types.Num())
	{
		const int32 Previous = Seen.Num();
		for (const auto& Type : Contract.Types)
		{
			if (Seen.Contains(Type.Id) ||
			    Type.Fields.ContainsByPredicate(
			        [&](const auto& Field) { return Contract.FindType(Field.Type) && !Seen.Contains(Field.Type); }))
			{
				continue;
			}
			const FString Local = NativeValue(Type.Id, {});
			if (LocalNames.Contains(Local))
			{
				return false;
			}
			LocalNames.Add(Local);
			Seen.Add(Type.Id);
			Ordered.Add(Type);
		}
		if (Seen.Num() == Previous)
		{
			return false;
		}
	}
	return true;
}

FString Caller(const Env::FServiceDesc& Service, const Env::FOperationDesc& Method, bool bBound)
{
	const FString Result = NativeValue(Method.Result, {});
	TArray<FString> Parameters, Arguments;
	for (const auto& Input : Method.Inputs)
	{
		Parameters.Add(TEXT("const ") + NativeValue(Input.Type, {}) + TEXT("& ") + Input.Name);
		Arguments.Add(Input.Name);
	}
	const FString Return = TEXT("::Mod::Native::TServiceResult<") + Result + TEXT(">");
	if (Method.bAsync)
	{
		Parameters.Add(TEXT("std::function<void(") + Return + TEXT(")> OnCompleted"));
		Arguments.Insert(TEXT("std::move(OnCompleted)"), 0);
	}
	const FString Function = Method.bAsync ? TEXT("RequestAsync") : TEXT("Call");
	const FString Params = FString::Join(Parameters, TEXT(", "));
	const FString Args = Arguments.IsEmpty() ? FString() : TEXT(", ") + FString::Join(Arguments, TEXT(", "));
	const FString Start = bBound ? TEXT(" const\n{\n\tif (!this->Registration) { return {}; }\n") : TEXT("\n{\n");
	const TCHAR* Binding = bBound ? TEXT("this->Registration") : TEXT("0");
	return FString::Printf(TEXT("inline %s %s(%s)%s\treturn ::Mod::Native::Service::%s<%s>(%s, \"%s\", \"%s\", ")
	                           TEXT("\"%s\"%s);\n}\n"),
	                       Method.bAsync ? TEXT("uint64") : *Return, *Method.Name, *Params, *Start, *Function, *Result,
	                       Binding, *Service.Name, *Method.Name, *Method.Signature, *Args);
}
} // namespace

FString NativeServiceName(const FString& Name)
{
	if (FChar::IsDigit(Name[0]) || Name.Contains(TEXT(".")) || Name.Contains(TEXT("-")) ||
	    Name.StartsWith(TEXT("UMF_Binding_")))
	{
		// Keep the runtime name untouched and disambiguate names such as shop.ui and shop-ui.
		return TEXT("UMF_Binding_") + Name.Replace(TEXT("."), TEXT("_")).Replace(TEXT("-"), TEXT("_")) + TEXT("_") +
		       PackageTextDigest(Name).Left(12);
	}
	return Name;
}

FString ServiceCodecs(TConstArrayView<Env::FTypeDesc> Types, const FString& Prefix)
{
	FString Output;
	for (const auto& Type : Types)
	{
		if (Type.Fields.IsEmpty())
		{
			continue;
		}
		const FString Name = NativeValue(Type.Id, Prefix);
		Output += TEXT("\ntemplate <> struct Mod::Native::TServiceCodec<") + Name + TEXT(">\n{\n");
		Output += TEXT("\tstatic void Write(Mod::Native::FBytes& Out, const ") + Name + TEXT("& Value)\n\t{\n");
		for (const auto& Field : Type.Fields)
		{
			Output += TEXT("\t\tMod::Native::TServiceCodec<") + NativeValue(Field.Type, Prefix) +
			          TEXT(">::Write(Out, Value.") + Field.Name + TEXT(");\n");
		}
		Output += TEXT("\t}\n\tstatic ") + Name + TEXT(" Read(Mod::Native::Archive::FReader& In)\n\t{\n\t\t") + Name +
		          TEXT(" Value{};\n");
		for (const auto& Field : Type.Fields)
		{
			Output += TEXT("\t\tValue.") + Field.Name + TEXT(" = Mod::Native::TServiceCodec<") +
			          NativeValue(Field.Type, Prefix) + TEXT(">::Read(In);\n");
		}
		Output += TEXT("\t\treturn Value;\n\t}\n};\n");
	}
	return Output;
}

bool WriteServiceHeaders(const FAuthorServices& Services, const FString& Root, FString& Error)
{
	for (const auto& Pair : Services.Imports)
	{
		const auto& Contract = Pair.Value.Contract;
		TArray<Env::FTypeDesc> Types;
		if (!OrderTypes(Contract, Types))
		{
			Error = TEXT("Conflicting or cyclic service value names in ") + Contract.Name;
			return false;
		}
		const FString Symbol = NativeServiceName(Contract.Name);
		const FString Namespace = TEXT("Mod::Services::") + Symbol;
		FString Code = TEXT("#pragma once\n#include \"ModNativeSDK.h\"\nnamespace ") + Namespace + TEXT("\n{\n");
		for (const auto& Type : Types)
		{
			const FString Name = NativeValue(Type.Id, {});
			if (Type.Fields.IsEmpty())
			{
				Code += TEXT("enum class ") + Name + TEXT(" : int64\n{\n");
				for (const auto& Value : Type.Enumerators)
				{
					Code += TEXT("\t") + Value.Key + TEXT(" = ") + LexToString(Value.Value) + TEXT(",\n");
				}
			}
			else
			{
				Code += TEXT("struct ") + Name + TEXT("\n{\n");
				for (const auto& Field : Type.Fields)
				{
					Code += TEXT("\t") + NativeValue(Field.Type, {}) + TEXT(" ") + Field.Name + TEXT("{};\n");
				}
			}
			Code += TEXT("};\n");
		}
		Code += TEXT("}\n") + ServiceCodecs(Types, TEXT("::") + Namespace + TEXT("::"));
		Code += TEXT("\nnamespace ") + Namespace + TEXT("\n{\n");
		// The typed handle retains one provider identity. Direct functions resolve the current provider.
		Code += TEXT("struct FServiceBinding\n{\n\tuint64 Registration = 0;\n")
		    TEXT("\texplicit operator bool() const { return Registration != 0; }\n");
		for (const auto& Method : Contract.Methods)
		{
			Code += Caller(Contract, Method, true);
		}
		Code += TEXT("};\ninline FServiceBinding AcquireService()\n{\n\treturn {::Mod::Native::Service::Resolve(\"") +
		        Contract.Name + TEXT("\", \"") + Contract.Signature + TEXT("\")};\n}\n");
		for (const auto& Method : Contract.Methods)
		{
			Code += Caller(Contract, Method, false);
		}
		Code += TEXT("}\n");
		const FString Path = Root / TEXT("Services") / (Symbol + TEXT(".h"));
		if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true) ||
		    !FFileHelper::SaveStringToFile(Code, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			Error = TEXT("Cannot generate service header ") + Path;
			return false;
		}
	}
	return true;
}
} // namespace Mod::Editor
