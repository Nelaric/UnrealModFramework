// Copyright (c) 2026 Nelaric Contributors
#include "ExtensionWriter.h"

#include "Common/NativeHookLayout.h"
#include "Common/ValueLayout.h"
#include "Host/Files/Path.h"

#include "Analysis/Declarations/Generation/Artifacts/GeneratedSource.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <cctype>
#include <set>
#include <stdexcept>
#include <sstream>
#include <vector>

namespace Mod::HeaderTool
{
namespace
{
std::string Name(const std::string& Text)
{
	return Text.empty() ? "NAME_None" : "FName(" + GeneratedSource::Wide(Text) + ")";
}
std::string NativeIdentifier(std::string_view Id)
{
	std::string Symbol = "UMF_Ext_";
	for (const char Ch : Id)
	{
		Symbol.push_back(std::isalnum(static_cast<unsigned char>(Ch)) ? Ch : '_');
	}
	return Symbol;
}

void WriteAutomaticDispatch(const Extension& Entry, std::ostringstream& Header)
{
	const bool bFloating = Entry.Scalar == "float" || Entry.Scalar == "double";
	Header << "    static FValue Dispatch(" << Entry.Owner
	       << "& Source, FValue Value, TFunctionRef<FValue(FValue)> Original)\n"
	       << "    {\n        const auto Validate = "
	       << (bFloating ? "[](FValue Input) { return FMath::IsFinite(Input); }" : "[](FValue) { return true; }")
	       << ";\n        if (!Validate(Value))\n        {\n            return Original(Value);\n        }\n"
	       << "        Mod::Extension::FEndpoint Endpoint;\n"
	       << "        const auto Result = Invoke(Source, Endpoint, Value,\n"
	       << "            [&Original](FValue Effective) { return Mod::Extension::TCoreResult<FValue>"
	          "{Original(Effective), Mod::API::EError::None, true}; },\n"
	       << "            Validate, Validate);\n"
	       << "        if (Result.Error != Mod::API::EError::None)\n"
	       << "        {\n            UE_LOG(LogTemp, Warning, "
	       << GeneratedSource::Wide(Entry.Id + " failed (%d), committed=%d.")
	       << ", static_cast<int32>(Result.Error), Result.bCommitted);\n"
	       << "            return Result.bCommitted && Validate(Result.Value) ? Result.Value : FValue{};\n"
	       << "        }\n        return Result.Value;\n    }\n";
}

void WriteNativeCallDispatch(const Extension& Entry, std::ostringstream& Header)
{
	std::string Types, Parameters, Values;
	for (std::size_t Index = 0; Index < Entry.HookArguments.size(); ++Index)
	{
		const auto& Type = Entry.HookArguments[Index];
		const auto Value = "Arg" + std::to_string(Index);
		if (!Types.empty())
		{
			Types += ", ";
		}
		Types += Type;
		Parameters += Type + " " + Value + ", ";
		Values += ", " + Value;
	}
	Header << "    using FNativeHook = Mod::Extension::TNativeHook<" << Entry.HookReturn;
	if (!Types.empty())
	{
		Header << ", " << Types;
	}
	Header << ">;\n    static " << Entry.HookReturn << " Dispatch(UObject& Source, " << Parameters << "TFunctionRef<"
	       << Entry.HookReturn << "(" << Types << ")> Original)\n"
	       << "    {\n        return FNativeHook::Dispatch(Source, Id(), Original" << Values << ");\n    }\n";
}

void WriteSourceDispatch(const Extension& Entry, std::ostringstream& Declarations, std::ostringstream& Definitions)
{
	std::string Types, Parameters, Values;
	for (std::size_t Index = 0; Index < Entry.HookArguments.size(); ++Index)
	{
		const auto& Type = Entry.HookArguments[Index];
		const auto Argument = "Arg" + std::to_string(Index);
		if (!Types.empty())
		{
			Types += ", ";
		}
		Types += Type;
		Parameters += ", " + Type + " " + Argument;
		Values += Argument + ", ";
	}
	const auto Signature = Entry.HookReturn + " " + Entry.SourceDispatcherName() + "(UObject& Source, TFunctionRef<" +
	                       Entry.HookReturn + "(" + Types + ")> Original" + Parameters + ")";
	Declarations << GeneratedSource::APIMacro(Entry.Module) << " " << Signature << ";\n";
	Definitions << Signature << "\n{\n    return " << Entry.CppHelperName() << "::Dispatch("
	            << (Entry.UsesNativeCall() ? "Source" : "static_cast<" + Entry.Owner + "&>(Source)") << ", " << Values
	            << "Original);\n}\n";
}

std::size_t NativeCallSize(const Extension& Entry)
{
	std::size_t Size = Entry.HookReturn == "void" ? 1 : Mod::Tools::FindNativeHookScalar(Entry.HookReturn)->Size;
	for (const auto& Argument : Entry.HookArguments)
	{
		Size += Mod::Tools::FindNativeHookScalar(Argument)->Size;
	}
	return Size;
}

void WriteWireFields(const std::vector<Mod::Tools::ValueField>& Fields, std::ostringstream& Out, unsigned Depth)
{
	const std::string Indent((Depth + 1) * 4, ' ');
	for (const auto& Field : Fields)
	{
		if (!Field.Children.empty())
		{
			Out << Indent << "struct\n" << Indent << "{\n";
			WriteWireFields(Field.Children, Out, Depth + 1);
			Out << Indent << "} " << Field.Name << ";\n";
			continue;
		}
		const auto Type = Field.Scalar;
		const char* Native = Type == "FloatProperty"    ? "float"
		                     : Type == "DoubleProperty" ? "double"
		                     : Type == "IntProperty"    ? "int32_t"
		                     : Type == "Int64Property"  ? "int64_t"
		                                                : "uint8_t";
		Out << Indent << Native << " " << Field.Name << ";\n";
	}
}

void WriteNativeExtensions(const GenerationModel& Model, std::map<std::string, std::string>& Files)
{
	if (Model.LifecycleSource.empty() || Model.Extensions.empty())
	{
		return;
	}
	const auto HeaderName = Model.Input.NativeNamespace + ".modextensionsabi.h";
	std::ostringstream Header;
	Header << GeneratedSource::Prologue(HeaderName) << "#include \"ModExtensionABI.h\"\n\n#pragma pack(push, 1)\n";
	std::set<std::string> Symbols;
	for (const auto& [Id, Entry] : Model.Extensions)
	{
		const auto Symbol = NativeIdentifier(Id);
		if (!Symbols.insert(Symbol).second)
		{
			throw std::runtime_error("Native extension identifiers collide: " + Id);
		}
		Header << "#define " << Symbol << "_ID \"" << Id << "\"\n"
		       << "#define " << Symbol << "_SIGNATURE \"" << Entry.Signature() << "\"\n";
		if (Entry.UsesNativeCall())
		{
			Header << "typedef struct " << Symbol << "_Value\n{\n";
			for (std::size_t Index = 0; Index < Entry.HookArguments.size(); ++Index)
			{
				Header << "    " << Mod::Tools::FindNativeHookScalar(Entry.HookArguments[Index])->CType << " Arg"
				       << Index << ";\n";
			}
			if (Entry.HookReturn == "void")
			{
				Header << "    uint8_t Reserved;\n";
			}
			else
			{
				Header << "    " << Mod::Tools::FindNativeHookScalar(Entry.HookReturn)->CType << " Result;\n";
			}
			Header << "} " << Symbol << "_Value;\n\n";
		}
		else if (Entry.PayloadKind == "Struct")
		{
			Header << "typedef struct " << Symbol << "_Value\n{\n";
			WriteWireFields(Mod::Tools::ValueLayout::Parse(Entry.PayloadLayout), Header, 0);
			Header << "} " << Symbol << "_Value;\n\n";
		}
		else
		{
			const auto& Scalar = Entry.Scalar;
			const std::string Type = Entry.PayloadKind == "Object"            ? "uint64_t"
			                         : Scalar == "bool" || Scalar == "uint8"  ? "uint8_t"
			                         : Scalar == "int32" || Scalar == "int64" ? Scalar + "_t"
			                                                                  : Scalar;
			Header << "typedef " << Type << " " << Symbol << "_Value;\n\n";
		}
	}
	Header << "#pragma pack(pop)\n";
	Files["SDK/Public/" + HeaderName] = Header.str();
}

void WriteEventMember(const Extension& Entry, const std::string& Symbol, std::ostringstream& Body)
{
	const auto& Host = Entry.HostMember;
	Body << "\n"
	     << Host.ReturnType << " " << Entry.Owner << "::" << Entry.Name << "(" << Host.ParameterType << " Input)"
	     << (Host.bNoexcept ? " noexcept" : "") << "\n{\n    ::Mod::Generated::" << Entry.Module << "::" << Symbol
	     << "::Publish(*this, this->" << Host.Endpoint << ", Input);\n}\n";
}
} // namespace

void WriteExtensions(const GenerationModel& Model, std::map<std::string, std::string>& Files)
{
	WriteNativeExtensions(Model, Files);
	std::ostringstream SourceDispatchers;
	for (const auto& Module : Model.Input.Modules)
	{
		std::set<std::string> Includes, Symbols;
		std::ostringstream Header, Definitions, Members;
		std::ostringstream SourceDeclarations, SourceDefinitions;
		bool bFound = false;
		for (const auto& [Id, Entry] : Model.Extensions)
		{
			if (Entry.Module != Module.Name)
			{
				continue;
			}
			bFound = true;
			Definitions << "    {\n    auto& Entry = Out.AddDefaulted_GetRef();\n"
			            << "    Entry.Id = " << Name(Id) << ";\n"
			            << "    Entry.Version = " << GeneratedSource::Wide(Entry.Version) << ";\n"
			            << "    Entry.Signature = " << GeneratedSource::Wide(Entry.Signature()) << ";\n"
			            << "    Entry.Kind = Mod::Extension::EKind::" << (Entry.bHook ? "Hook" : "Event") << ";\n"
			            << "    Entry.Scalar = Mod::Extension::ScalarType<"
			            << (Entry.PayloadKind.empty() && !Entry.UsesNativeCall() ? Entry.Scalar
			                                                                     : "Mod::Extension::FPayload")
			            << ">();\n"
			            << "    Entry.bQueued = " << (Entry.bQueued ? "true" : "false") << ";\n"
			            << "    Entry.bImmediateUnsubscribe = " << (Entry.bImmediateUnsubscribe ? "true" : "false")
			            << ";\n"
			            << "    Entry.bPre = " << (Entry.bPre ? "true" : "false") << ";\n"
			            << "    Entry.bPost = " << (Entry.bPost ? "true" : "false") << ";\n"
			            << "    Entry.bOn = " << (Entry.bOn ? "true" : "false") << ";\n"
			            << "    Entry.bAuthorityOnly = " << (Entry.bAuthorityOnly ? "true" : "false") << ";\n"
			            << "    Entry.Operations = static_cast<Mod::Extension::EOperation>("
			            << unsigned(Entry.Operations) << ");\n    Entry.Permission = " << Name(Entry.Permission)
			            << ";\n    Entry.PublishPermission = " << Name(Entry.PublishPermission) << ";\n";
			if (!Entry.ReflectedOwnerPath.empty())
			{
				Definitions << "    Entry.NativeSourceClass = FSoftClassPath("
				            << GeneratedSource::Wide(Entry.ReflectedOwnerPath) << ");\n";
			}
			const auto Source = Model.Types.find(Entry.Owner);
			if (Source != Model.Types.end() && Source->second.Identity.Scope == "World")
			{
				Definitions << "    Entry.SourceTypeId = " << Name(Source->second.Identity.Id) << ";\n"
				            << "    Entry.SourceTypeSignature = " << GeneratedSource::Wide(Source->second.Signature)
				            << ";\n";
			}
			if (Entry.UsesNativeCall())
			{
				Definitions << "    Entry.Payload.NativeCallSize = " << NativeCallSize(Entry) << ";\n";
			}
			if (!Entry.DispatchId.empty())
			{
				Definitions << "    Entry.DispatchId = " << Name(Entry.DispatchId) << ";\n    }\n";
				continue;
			}
			if (Entry.PayloadKind == "Struct")
			{
				Definitions << "    Entry.Payload.Struct = FSoftObjectPath("
				            << (Entry.PayloadCpp.empty() ? GeneratedSource::Wide(Entry.PayloadPath)
				                                         : Entry.PayloadCpp + "::StaticStruct()")
				            << ");\n"
				            << "    Entry.Payload.Layout = " << GeneratedSource::Wide(Entry.PayloadLayout) << ";\n"
				            << "    Entry.Payload.BlueprintType = " << Name(Entry.BlueprintPayloadType()) << ";\n";
			}
			else if (Entry.PayloadKind == "Object")
			{
				Definitions << "    Entry.Payload.TypeId = " << Name(Entry.PayloadTypeId) << ";\n";
				if (Entry.PayloadCpp.empty())
				{
					const auto View = std::ranges::find_if(Model.Types,
					                                       [&](const auto& Item) {
						                                       return Item.second.Identity.Id == Entry.PayloadTypeId &&
						                                              Item.second.Identity.Scope == "World";
					                                       });
					if (View == Model.Types.end() ||
					    (!View->second.BlueprintClass.empty() && View->second.BlueprintClass != Entry.PayloadPath))
					{
						throw std::runtime_error(Entry.Location +
						                         ": object payload requires a matching generated World view.");
					}
					Definitions << "    Entry.Payload.Object = FSoftClassPath("
					            << GeneratedSource::Wide(Entry.PayloadPath) << ");\n"
					            << "    Entry.Payload.Signature = " << GeneratedSource::Wide(View->second.Signature)
					            << ";\n";
				}
				else
				{
					Includes.insert(Entry.PayloadHeader);
					Definitions << "    Entry.Payload.Object = FSoftClassPath(" << Entry.PayloadCpp
					            << "::StaticClass()->GetPathName());\n"
					            << "    Entry.Payload.Signature = Mod::API::TBindingTraits<" << Entry.PayloadCpp
					            << ">::Signature;\n";
				}
			}
			if (!Entry.BlueprintClass.empty())
			{
				Definitions << "    Entry.BlueprintClass = FSoftClassPath("
				            << GeneratedSource::Wide(Entry.BlueprintClass) << ");\n";
				if (Entry.bHook)
				{
					Definitions << "    Entry.BlueprintCore = " << Name(Entry.Name) << ";\n"
					            << "    Entry.BlueprintParameter = " << Name(Entry.Input) << ";\n"
					            << "    Entry.BlueprintResult = " << Name(Entry.Output) << ";\n"
					            << "    Entry.BlueprintResultRole = Mod::API::EBlueprintParameter::" << Entry.OutputRole
					            << ";\n";
				}
			}
			else
			{
				Includes.insert(Entry.Header);
				const auto Symbol = Entry.CppHelperName();
				if (!Symbols.insert(Symbol).second)
				{
					throw std::runtime_error(Entry.Location + ": colliding generated extension entry " + Symbol);
				}
				Header << "struct " << Symbol << "\n{\n"
				       << "    static FName Id() { return " << Name(Id) << "; }\n"
				       << "    static const TCHAR* Signature() { return " << GeneratedSource::Wide(Entry.Signature())
				       << "; }\n"
				       << "    using FValue = "
				       << (Entry.UsesNativeCall()          ? "Mod::Extension::FPayload"
				           : Entry.PayloadKind == "Struct" ? Entry.PayloadCpp
				           : Entry.PayloadKind == "Object" ? "const " + Entry.PayloadCpp + "*"
				                                           : Entry.Scalar)
				       << ";\n"
				       << "    using FCallbacks = Mod::Extension::THandlerCalls<"
				       << (Entry.PayloadKind.empty() ? "FValue" : "Mod::Extension::FPayload") << ">;\n";
				if (!Entry.PayloadKind.empty())
				{
					const bool bStruct = Entry.PayloadKind == "Struct";
					Header
					    << "    static Mod::Extension::FPayload Pack(FValue Value) { return Mod::Extension::FPayload::"
					    << (bStruct ? "FromStruct" : "FromObject") << "(Value); }\n"
					    << "    static FValue Unpack(const Mod::Extension::FPayload& Value) { return "
					    << (bStruct
					            ? "Value.GetStruct().GetPtr<FValue>() ? *Value.GetStruct().GetPtr<FValue>() : FValue{}"
					            : "Cast<" + Entry.PayloadCpp + ">(Value.GetObject())")
					    << "; }\n";
				}
				if (Entry.bHook)
				{
					Header << "    static Mod::Extension::THookResult<FValue> Invoke(" << Entry.Owner
					       << "& Source, Mod::Extension::FEndpoint& Endpoint, FValue Value, "
					       << "TFunctionRef<Mod::Extension::TCoreResult<FValue>(FValue)> Core, "
					       << "TFunctionRef<bool(FValue)> ValidateInput, TFunctionRef<bool(FValue)> ValidateResult)\n"
					       << "    {\n        return UModExtensionSubsystem::InvokeScalar<FValue>(Source, Id(), "
					          "Endpoint, Value, Core, "
					          "ValidateInput, ValidateResult);\n    }\n";
				}
				else
				{
					Header << "    static Mod::API::EError Publish(" << Entry.Owner
					       << "& Source, Mod::Extension::FEndpoint& Endpoint, FValue Payload)\n"
					       << "    {\n        return UModExtensionSubsystem::EmitScalar<"
					       << (Entry.PayloadKind.empty() ? "FValue" : "Mod::Extension::FPayload")
					       << ">(Source, Id(), "
					          "Endpoint, "
					       << (Entry.PayloadKind.empty() ? "Payload" : "Pack(Payload)")
					       << ");\n"
					          "    }\n";
				}
				if (!Entry.DefinitionUsr.empty())
				{
					if (Model.Input.bStockSourceCopies)
					{
						WriteSourceDispatch(Entry, SourceDeclarations, SourceDefinitions);
					}
					if (Entry.UsesNativeCall())
					{
						Includes.insert("ModNativeHook.h");
						WriteNativeCallDispatch(Entry, Header);
					}
					else
					{
						Includes.insert("CoreGlobals.h");
						Includes.insert("Logging/LogMacros.h");
						Includes.insert("Math/UnrealMathUtility.h");
						WriteAutomaticDispatch(Entry, Header);
					}
				}
				Header << "};\n\n";
				if (!Entry.HostMember.Endpoint.empty())
				{
					WriteEventMember(Entry, Symbol, Members);
				}
			}
			Definitions << "    }\n";
		}
		if (!bFound)
		{
			continue;
		}
		const std::string Prefix = "Host/" + Module.Name + "/" + Module.Name;
		const std::string HeaderName = Module.Name + ".modextensions.h";
		if (Model.bSDKContract)
		{
			continue;
		}
		Files["SDK/Public/" + HeaderName] =
		    GeneratedSource::Prologue(HeaderName) + "#include \"../../" + Prefix + ".modextensions.h\"\n";
		std::string Output = GeneratedSource::Prologue(HeaderName) + "#include \"ModExtensionSubsystem.h\"\n";
		for (const auto& Include : Includes)
		{
			Output += "#include \"" + Include + "\"\n";
		}
		Files[Prefix + ".modextensions.h"] =
		    Output + "\nnamespace Mod::Generated::" + Module.Name + "\n{\n" + Header.str() + "}\n";
		// Keep the descriptor in the existing retained host translation unit.
		auto& HostSource = Files.at(Prefix + ".modhost.cpp");
		std::string WitnessDeclarations, WitnessCalls;
		std::string HeaderChecks;
		if (const auto Map = Model.HookSources.find("Diagnostics/HookSources.json"); Map != Model.HookSources.end())
		{
			const auto Plan = nlohmann::json::parse(Map->second);
			for (const auto& Unit : Plan.at("units"))
			{
				if (Unit.at("owner") == Module.Name)
				{
					const auto Witness = Unit.at("witness").get<std::string>();
					if (Unit.value("header", false))
					{
						const auto Source = Mod::BuildTool::Path::PathFromUtf8(Unit.at("source").get<std::string>());
						const auto Relative = Mod::BuildTool::Path::PathToUtf8(Source.lexically_relative(Module.Root));
						HeaderChecks += "#ifndef " + Witness + "\n#include " + GeneratedSource::Quote(Relative) +
						                "\n#endif\n#ifndef " + Witness +
						                "\n#error ModFramework did not compile the generated Hook header: " + Relative +
						                "\n#endif\n";
						continue;
					}
					WitnessDeclarations += "extern \"C\" UMF_HOOK_LOCAL void " + Witness + "();\n";
					WitnessCalls += "    " + Witness + "();\n";
				}
			}
		}
		if (!WitnessCalls.empty())
		{
			HostSource += "\n#if defined(__GNUC__) && !defined(_WIN32)\n"
			              "#define UMF_HOOK_LOCAL __attribute__((visibility(\"hidden\")))\n#else\n#define "
			              "UMF_HOOK_LOCAL\n#endif\n" +
			              WitnessDeclarations + "#undef UMF_HOOK_LOCAL\n";
		}
		HostSource +=
		    "\n#include \"" + HeaderName + "\"\n" + HeaderChecks +
		    "\nnamespace\n{\nvoid DescribeExtensions(TArray<Mod::Extension::FDefinition>& Out)\n{\n" + WitnessCalls +
		    Definitions.str() +
		    "}\nconst Mod::Extension::FGeneratedRegistration ExtensionRegistration(&DescribeExtensions);\n}\n";
		const auto MemberCode = Members.str();
		if (!MemberCode.empty())
		{
			HostSource += MemberCode;
		}
		if (SourceDeclarations.tellp() > 0)
		{
			const auto Namespace = "\nnamespace Mod::Generated::" + Module.Name + "\n{\n";
			SourceDispatchers << "#if defined(" << GeneratedSource::APIMacro(Module.Name) << ")\n"
			                  << Namespace << SourceDeclarations.str() << "}\n#endif\n";
			HostSource += Namespace + SourceDefinitions.str() + "}\n";
		}
	}
	if (SourceDispatchers.tellp() > 0)
	{
		const std::string Header = "Host/ModFrameworkHookDispatch.h";
		Files[Header] = GeneratedSource::Prologue(Header) +
		                "#include \"CoreTypes.h\"\n#include \"Templates/Function.h\"\n\nclass UObject;\n" +
		                SourceDispatchers.str();
	}
}
} // namespace Mod::HeaderTool
