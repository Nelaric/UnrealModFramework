// Copyright (c) 2026 Nelaric Contributors
#include "TypedMethodWriter.h"

#include "ModSDKTool/src/Generation/CppLiteral.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <cstddef>
#include <map>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

std::string TypedMethodWriter::NativeScalar(const std::string& Type)
{
	if (Type == "float" || Type == "double")
	{
		return Type;
	}
	return Type == "bool" ? "std::uint8_t" : "std::" + Type + "_t";
}

void TypedMethodWriter::WriteTypedMethod(std::ostringstream& Header, std::ostringstream& Source, const Json& API,
                                         const std::map<std::string, std::string>& Types, const std::string& Context,
                                         const std::string& Outcome, const std::string& Owner,
                                         const std::string& APIMacro, const std::string& Plugin,
                                         const WrapperErrors& Errors,
                                         const std::map<std::string, std::string>* ViewSignatures)
{
	const bool bBehavior = ViewSignatures != nullptr;
	const bool bProvider = API.contains("provider");
	const std::string TargetToken = bProvider ? "GetNativePlayerScope()" : "GetNativeObject()";
	const std::string Target =
	    bBehavior ? "" : (bProvider ? Context : Types.at(JsonDocument::Text(API, "targetTypeId"))) + " Target";
	std::string Signature = Target;
	std::string Inputs, InputNames;
	std::string NativeSignature = "std::uint64_t, std::uint64_t";
	std::string Arguments = bBehavior ? "static_cast<std::uint64_t>(Context), static_cast<std::uint64_t>(Object)"
	                                  : "static_cast<std::uint64_t>(Target.GetNativeContext()), "
	                                    "static_cast<std::uint64_t>(Target." +
	                                        TargetToken + ")";
	const auto Append = [](std::string& List, const std::string& Item)
	{
		if (!List.empty())
		{
			List += ", ";
		}
		List += Item;
	};
	const auto TargetType = [&](const std::string& Id)
	{
		const auto& TypeSignature = ViewSignatures->at(Id);
		return "FName(TEXT(" + CppLiteral::Literal(Id) + ")), " +
		       (TypeSignature.empty() ? "nullptr" : "TEXT(" + CppLiteral::Literal(TypeSignature) + ")");
	};

	std::ostringstream Prepare;
	std::size_t Index = 0;
	bool bUsesOwner = false;
	for (const auto& Parameter : API.at("parameters"))
	{
		const std::string Arg = "Arg" + std::to_string(Index++);
		const auto Kind = JsonDocument::Text(Parameter, "kind");
		const bool bEngineObject = Kind == "ObjectInput";
		std::string Type;
		if (bEngineObject || Kind == "ObjectReference")
		{
			const bool bConst = Parameter.at("const").get<bool>();
			if (bEngineObject)
			{
				Type = (bConst ? "const " : "") + JsonDocument::Text(Parameter, "class") + "*";
				Prepare << "\tif (" << Arg << " && !IsValid(" << Arg << ")) { return; }\n"
				        << "\tconst FString " << Arg << "Path = " << Arg << " ? " << Arg
				        << "->GetPathName() : FString();\n";
			}
			else
			{
				const auto Id = JsonDocument::Text(Parameter, "typeId");
				Type = Types.at(Id) + (bBehavior ? "*" : "");
				Prepare << "\tFString " << Arg << "Path;\n";
				if (bBehavior)
				{
					bUsesOwner = true;
					Prepare << "\tif (" << Arg << ")\n\t{\n"
					        << "\t\tuint64 ArgumentContext = 0;\n\t\tuint64 ArgumentObject = 0;\n"
					        << "\t\tif (!IsValid(" << Arg << ") || !Owner || !ResolveBehaviorArgument(*Owner, *" << Arg
					        << ", " << TargetType(Id) << ", ArgumentContext, ArgumentObject) ||\n"
					        << "\t\t    !Mod::SDK::ReadObjectPath(ArgumentContext, ArgumentObject, "
					        << (bConst ? "false" : "true") << ", " << Arg << "Path))\n"
					        << "\t\t{ ErrorCode = " << Errors.ObjectUnavailable << "; return; }\n\t}\n";
				}
				else
				{
					Prepare << "\tif ((" << Arg << ".GetNativeContext() != 0 || " << Arg
					        << ".GetNativeObject() != 0) &&\n"
					        << "\t    (" << Arg << ".GetNativeContext() != Target.GetNativeContext() ||\n"
					        << "\t     !::ReadSDKObjectPath(Target.GetNativeContext(), " << Arg
					        << ".GetNativeObject(), " << (bConst ? "false" : "true") << ", " << Arg << "Path)))\n"
					        << "\t{ ErrorCode = " << Errors.ObjectUnavailable << "; return; }\n";
				}
			}
			NativeSignature += ", const char*, std::uint32_t";
			Prepare << "\tconst FTCHARToUTF8 " << Arg << "Utf8(*" << Arg << "Path, " << Arg << "Path.Len());\n";
			Arguments += ", " + (bEngineObject ? Arg : "!" + Arg + "Path.IsEmpty()") + " ? " + Arg +
			             "Utf8.Get() : nullptr, static_cast<std::uint32_t>(" + Arg + "Utf8.Length())";
		}
		else if (Kind == "StringInput")
		{
			Type = "const FString&";
			NativeSignature += ", const char*, std::uint32_t";
			Prepare << "\tconst FTCHARToUTF8 " << Arg << "Utf8(*" << Arg << ", " << Arg << ".Len());\n";
			Arguments += ", " + Arg + "Utf8.Get(), static_cast<std::uint32_t>(" + Arg + "Utf8.Length())";
		}
		else
		{
			Type = JsonDocument::Text(Parameter, "cppType");
			NativeSignature += ", " + NativeScalar(Type);
			Arguments += ", static_cast<" + NativeScalar(Type) + ">(" + Arg + ")";
		}
		Append(Signature, Type + " " + Arg);
		Append(Inputs, Type + " " + Arg);
		Append(InputNames, Arg);
	}
	const auto& Result = API.at("result");
	const auto ResultKind = JsonDocument::Text(Result, "kind");
	const bool bObject = ResultKind == "ObjectReference";
	const bool bResult = ResultKind != "Void";
	std::string ResultType = "void", ResultClass, NativeResult;
	if (bResult)
	{
		ResultClass = bObject ? Types.at(JsonDocument::Text(Result, "typeId")) : JsonDocument::Text(Result, "cppType");
		ResultType = ResultClass + (bBehavior && bObject ? "*" : "");
		NativeResult = bObject ? "std::uint64_t" : NativeScalar(ResultType);
		Append(Signature, ResultType + "& Value");
		NativeSignature += ", " + NativeResult + "*";
		Arguments += ", &NativeValue";
	}
	Append(Signature, Outcome + "& Outcome, int64& ErrorCode");
	const auto Name = JsonDocument::Text(API, "name");
	const auto Entry = bBehavior ? "K2_" + Name : Name;
	const auto Symbol = JsonDocument::Text(API.at("native"), "symbol");
	if (bBehavior)
	{
		Append(Inputs, "int64* OutError");
		Header << "\t" << CppLiteral::LineDoc << " Calls the exported game API; optionally returns its error code.\n"
		       << "\t" << APIMacro << " " << ResultType << " " << Name << "(" << Inputs << " = nullptr);\n";
		Source << ResultType << " " << Owner << "::" << Name << "(" << Inputs << ")\n{\n";
		if (bResult)
		{
			Source << "\t" << ResultType << " Value{};\n";
			Append(InputNames, "Value");
		}
		Append(InputNames, "Outcome, ErrorCode");
		Source << "\t" << Outcome << " Outcome = " << Outcome << "::Failed;\n\tint64 ErrorCode = 0;\n"
		       << "\t" << Entry << "(" << InputNames << ");\n"
		       << "\tif (OutError) { *OutError = ErrorCode; }\n";
		if (bResult)
		{
			Source << "\treturn Value;\n";
		}
		Source << "}\n\n";
	}
	Header << "\t" << CppLiteral::LineDoc << " Invokes the bound API on the game thread.\n";
	if (API.at("blueprint").get<bool>())
	{
		Header << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|" << Plugin
		       << "\", meta = (DisplayName = " << CppLiteral::Literal(JsonDocument::Text(API, "displayName"))
		       << ", ExpandEnumAsExecs = \"Outcome\", Keywords = " << CppLiteral::Literal(JsonDocument::Text(API, "id"))
		       << "))\n";
	}
	Header << "\t" << (bBehavior ? "" : "static ") << APIMacro << " void " << Entry << "(" << Signature << ");\n\n";
	Source << "static_assert(std::is_same_v<decltype(&::" << Symbol << "), std::uint32_t (*)(" << NativeSignature
	       << ")>, \"Generated native client ABI does not match ContextHandlesV1\");\n\n"
	       << "void " << Owner << "::" << Entry << "(" << Signature << ")\n{\n\tOutcome = " << Outcome
	       << "::Failed;\n\tErrorCode = " << Errors.InvalidArgument << ";\n";
	if (bResult)
	{
		Source << "\tValue = {};\n";
	}
	Source << "\tif (!IsInGameThread()) { ErrorCode = " << Errors.WrongThread << "; return; }\n";
	if (bBehavior)
	{
		const auto Id = JsonDocument::Text(API, bProvider ? "nativeProviderTypeId" : "targetTypeId");
		Source << "\tuint64 Context = 0;\n\tuint64 Object = 0;\n"
		       << "\tif (!ResolveBehaviorTarget(" << TargetType(Id) << ", Context, Object))\n"
		       << "\t{ ErrorCode = " << Errors.ObjectUnavailable << "; return; }\n";
		if (bUsesOwner)
		{
			Source << "\tUObject* Owner = GetBehaviorOwner();\n";
		}
		Source << "\tconst int64 Connection = Mod::SDK::ConnectHost();\n"
		          "\tif (Connection != 0) { ErrorCode = Connection; return; }\n";
	}
	else
	{
		Source << "\tif (Target.GetNativeContext() == 0 || Target." << TargetToken << " == 0) { return; }\n";
	}
	Source << Prepare.str();
	if (bResult)
	{
		Source << "\t" << NativeResult << " NativeValue = {};\n";
	}
	Source << "\tErrorCode = static_cast<int64>(::" << Symbol << "(" << Arguments << "));\n"
	       << "\tif (ErrorCode != 0) { return; }\n";
	if (bObject)
	{
		if (bBehavior)
		{
			Source << "\tValue = Cast<" << ResultClass << ">(WrapBehaviorResult(" << ResultClass
			       << "::StaticClass(), Context, static_cast<uint64>(NativeValue)));\n"
			       << "\tif (!Value) { ErrorCode = " << Errors.ObjectUnavailable << "; return; }\n";
		}
		else
		{
			Source << "\tif (NativeValue == 0) { ErrorCode = " << Errors.ObjectUnavailable << "; return; }\n"
			       << "\tValue = " << ResultType
			       << "::FromNative(Target.GetNativeContext(), static_cast<uint64>(NativeValue));\n";
		}
	}
	else if (bResult)
	{
		Source << "\tValue = static_cast<" << ResultType << ">(NativeValue);\n";
	}
	Source << "\tOutcome = " << Outcome << "::Succeeded;\n}\n\n";
}
} // namespace Mod::SDKTool
