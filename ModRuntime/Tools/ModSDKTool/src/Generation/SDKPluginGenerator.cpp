// Copyright (c) 2026 Nelaric Contributors
#include "SDKPluginGenerator.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/ValueLayout.h"
#include "ModSDKTool/src/Build/StageFiles.h"
#include "ModSDKTool/src/Generation/BlueprintBehaviorWriter.h"
#include "ModSDKTool/src/Generation/CppLiteral.h"
#include "ModSDKTool/src/Generation/GeneratedFile.h"
#include "ModSDKTool/src/Generation/ReferenceWriter.h"
#include "ModSDKTool/src/Generation/TypedMethodWriter.h"
#include "ModSDKTool/src/Generation/WrapperErrors.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
void WritePayloadStruct(std::ostream& Out, const std::string& Type, const std::string& DisplayName,
                        const std::vector<Mod::Tools::ValueField>& Fields)
{
	for (std::size_t Index = 0; Index < Fields.size(); ++Index)
	{
		if (!Fields[Index].Children.empty())
		{
			WritePayloadStruct(Out, Type + "_Field" + std::to_string(Index), Fields[Index].Name,
			                   Fields[Index].Children);
		}
	}
	Out << "USTRUCT(BlueprintType, meta = (DisplayName = " << CppLiteral::Literal(DisplayName) << "))\n"
	    << "struct " << Type << "\n{\n\tGENERATED_BODY()\n";
	for (std::size_t Index = 0; Index < Fields.size(); ++Index)
	{
		const auto& Field = Fields[Index];
		const auto Scalar = Field.Scalar;
		const std::string FieldType = Field.Children.empty() ? (Scalar == "FloatProperty"    ? "float"
		                                                        : Scalar == "DoubleProperty" ? "double"
		                                                        : Scalar == "IntProperty"    ? "int32"
		                                                        : Scalar == "Int64Property"  ? "int64"
		                                                        : Scalar == "BoolProperty"   ? "bool"
		                                                                                     : "uint8")
		                                                     : Type + "_Field" + std::to_string(Index);
		Out << "\n\tUPROPERTY(BlueprintReadWrite, Category = \"Mod|Extension\", meta = (DisplayName = "
		    << CppLiteral::Literal(Field.Name) << "))\n\t" << FieldType << " Field" << Index << "{};\n";
	}
	Out << "};\n\n";
}
} // namespace

void SDKPluginGenerator::GenerateSDKPlugin(const SDKRequest& Request, const fs::path& Directory, bool bGameHost)
{
	using namespace Mod::BuildTool;
	const std::string Plugin = JsonDocument::Text(Request.Document, "pluginName");
	const std::string Module = RuntimeModuleName;
	const int BehaviorVersion = Request.Contract.value("blueprintBehaviorVersion", 0);
	const bool bHasBlueprintBehaviors = BehaviorVersion >= 1;
	const bool bStandaloneBehaviors = BehaviorVersion >= 2;
	const bool bMemberAPIs = BehaviorVersion == 3;
	std::string APIMacro = Module + "_API";
	std::transform(APIMacro.begin(), APIMacro.end(), APIMacro.begin(),
	               [](unsigned char Character) { return static_cast<char>(std::toupper(Character)); });
	const std::string Context = "F" + Plugin + "PlayerContext";
	const std::string Outcome = "E" + Plugin + "CallOutcome";
	const std::string LibraryClass = "U" + Plugin + "Library";
	const WrapperErrors Errors =
	    Request.Contract.contains("errorHeader")
	        ? WrapperErrors{"MOD_ERROR_INVALIDARGUMENT", "MOD_ERROR_WRONGTHREAD", "MOD_ERROR_OBJECTUNAVAILABLE"}
	        : WrapperErrors{"-1", "-3", "-2"};
	std::map<std::string, std::string> Types, ServiceTypes, WorldProviders;
	std::set<std::string> WorldSubsystems;
	for (const Json& Type : Request.Contract.at("types"))
	{
		const std::string Id = JsonDocument::Text(Type, "id");
		Types[Id] = JsonDocument::Text(Type, "cppName");
		if (!Request.LifecycleArtifact.is_null() && Type.contains("serviceSignature"))
		{
			ServiceTypes[Id] = JsonDocument::Text(Type, "serviceSignature");
		}
		if (Type.contains("worldSubsystemSignature"))
		{
			WorldProviders.emplace(Id, JsonDocument::Text(Type, "worldSubsystemSignature"));
			WorldSubsystems.insert(Id);
		}
	}
	std::map<std::string, std::string> PayloadViews;
	if (!Request.LifecycleArtifact.is_null())
	{
		for (const auto& Extension : Request.Contract.value("extensions", Json::array()))
		{
			if (Extension.value("inputType", "") == "Object")
			{
				const auto Id = JsonDocument::Text(Extension.at("payload"), "viewId");
				if (Types.contains(Id))
				{
					PayloadViews.emplace(Id, Types.at(Id));
				}
			}
		}
	}
	for (const auto& API : Request.Contract.at("apis"))
	{
		if (API.contains("hostBlueprint"))
		{
			const auto Id = JsonDocument::Text(API, "targetTypeId");
			const auto Signature = JsonDocument::Text(API.at("hostBlueprint"), "callingTableHash");
			WorldProviders.emplace(Id, Signature);
		}
	}
	std::ostringstream Header;
	Header << "// Copyright (c) 2026 Nelaric Contributors\n/" << "** @file " << Plugin << "API.h */\n#pragma once\n\n"
	       << "#include \"CoreMinimal.h\"\n";
	if (!bMemberAPIs)
	{
		Header << "#include \"Kismet/BlueprintFunctionLibrary.h\"\n";
	}
	std::set<std::string> EngineIncludes;
	std::set<std::string> ExtraModules;
	bool bUsesObjectReference = false;
	for (const auto& API : Request.Contract.at("apis"))
	{
		if (API.at("shape") == "TypedMethod")
		{
			for (const auto& Parameter : API.at("parameters"))
			{
				if (Parameter.at("kind") == "ObjectInput")
				{
					EngineIncludes.insert(JsonDocument::Text(Parameter, "include"));
					const auto Dependency = JsonDocument::Text(Parameter, "module");
					if (Dependency != "Engine" && Dependency != "Core" && Dependency != "CoreUObject")
					{
						ExtraModules.insert(Dependency);
					}
				}
				else if (Parameter.at("kind") == "ObjectReference")
				{
					bUsesObjectReference = true;
				}
				else if (Parameter.at("kind") == "StringInput")
				{
					EngineIncludes.insert("Containers/StringConv.h");
				}
			}
		}
	}
	const bool bUsesModLoader =
	    !Request.LifecycleArtifact.is_null() &&
	    (bUsesObjectReference || !WorldProviders.empty() || !ServiceTypes.empty() || !PayloadViews.empty());
	if (bUsesModLoader)
	{
		Header << "#include \"ModInstance.h\"\n";
	}
	if (!PayloadViews.empty())
	{
		Header << "#include \"ModExtensionLibrary.h\"\n";
	}
	for (const auto& Include : EngineIncludes)
	{
		Header << "#include " << CppLiteral::Literal(Include) << "\n";
	}
	Header << "#include \"" << Plugin << "API.generated.h\"\n\n"
	       << CppLiteral::LineDoc << " Reports native invocation success without hiding an error branch.\n"
	       << "UENUM(BlueprintType)\nenum class " << Outcome << " : uint8\n{\n"
	       << "\t" << CppLiteral::LineDoc << " Call succeeded.\n\tSucceeded,\n\t" << CppLiteral::LineDoc
	       << " Call failed.\n\tFailed,\n};\n\n";
	if (!bMemberAPIs)
	{
		ReferenceWriter::WriteReference(Header, Context, "PlayerScope", APIMacro);
		for (const auto& [Id, Name] : Types)
		{
			ReferenceWriter::WriteReference(Header, Name, "Object", APIMacro);
		}
	}
	for (const auto& Extension : Request.Contract.value("extensions", Json::array()))
	{
		if (Extension.value("inputType", "") == "Struct")
		{
			const auto& Payload = Extension.at("payload");
			const auto Layout = JsonDocument::Text(Payload, "layout");
			WritePayloadStruct(Header, "F" + JsonDocument::Text(Payload, "blueprintType"),
			                   JsonDocument::Text(Extension, "id"), Mod::Tools::ValueLayout::Parse(Layout));
		}
	}
	if (!bMemberAPIs)
	{
		Header << CppLiteral::LineDoc << " Typed game SDK calls; all operations execute on the game thread.\n"
		       << "UCLASS(MinimalAPI)\nclass " << LibraryClass << " : public UBlueprintFunctionLibrary\n"
		       << "{\n\tGENERATED_BODY()\n\npublic:\n";
	}
	std::ostringstream Source;
	Source << "// Copyright (c) 2026 Nelaric Contributors\n#include \"" << Plugin << "API.h\"\n\n"
	       << "#include <cstdint>\n#include <type_traits>\n";
	if (bUsesObjectReference || !EngineIncludes.empty())
	{
		Source << "#include \"Containers/StringConv.h\"\n";
	}
	const auto Game = JsonDocument::Text(Request.Document, "nativeNamespace");
	const bool bConnectHost = !Request.Contract.at("apis").empty() || !WorldProviders.empty() ||
	                          !ServiceTypes.empty() || !PayloadViews.empty();
	std::set<std::string> Includes;
	if (bConnectHost)
	{
		Includes.insert("SDK/Public/" + Game + ".modabi.h");
	}
	if (Request.Contract.contains("errorHeader"))
	{
		Includes.insert(JsonDocument::Text(Request.Contract, "errorHeader"));
	}
	for (const Json& API : Request.Contract.at("apis"))
	{
		Includes.insert(JsonDocument::Text(API.at("native"), "header"));
	}
	const fs::path ModuleRoot = Directory / "Source" / Module;
	if (bMemberAPIs)
	{
		std::ostringstream Internal;
		Internal << "// Copyright (c) 2026 Nelaric Contributors\n#pragma once\n\n#include \"ModInstance.h\"\n"
		         << "#include \"Containers/StringConv.h\"\n\n#include <cstdint>\n#include <type_traits>\n";
		for (const auto& Include : Includes)
		{
			Internal << "#include " << CppLiteral::Literal(Include) << "\n";
		}
		Internal << "\nnamespace Mod::SDK\n{\n";
		if (bConnectHost)
		{
			Internal << "int64 ConnectHost();\n";
			Source << "#include \"GameExportInternal.h\"\n\nint64 Mod::SDK::ConnectHost()\n{\n"
			       << "\treturn UMF_" << Game << "_ConnectHost(&UModInstance::ResolveHostAPI);\n}\n";
		}
		if (bUsesObjectReference)
		{
			Internal << "bool ReadObjectPath(uint64 Context, uint64 Object, bool bWritable, FString& Path);\n";
		}
		Internal << "} // namespace Mod::SDK\n";
		GeneratedFile::WriteSource(ModuleRoot / "Private" / "GameExportInternal.h", Internal.str());
	}
	else
	{
		for (const std::string& Include : Includes)
		{
			Source << "#include " << CppLiteral::Literal(Include) << "\n";
		}
	}
	if (bUsesObjectReference)
	{
		Source << (bMemberAPIs ? "\nbool Mod::SDK::ReadObjectPath" : "\nnamespace\n{\nbool ReadSDKObjectPath")
		       << "(uint64 Context, uint64 Object, bool bWritable, FString& Path)\n"
		          "{\n\tusing FReadPath = bool (*)(uint64, uint64, bool, FString&);\n"
		          "\tconst auto ReadPath = reinterpret_cast<FReadPath>(\n"
		          "\t    UModInstance::ResolveHostAPI(\"ModAPI\", \"UMF_ReadSdkObjectPathV1\"));\n"
		          "\treturn ReadPath && ReadPath(Context, Object, bWritable, Path);\n}\n"
		       << (bMemberAPIs ? "" : "}\n");
	}
	if (!bMemberAPIs)
	{
		if (bConnectHost)
		{
			Header << "\t" << CppLiteral::LineDoc << " Connects the generated client tables on the game thread.\n"
			       << "\tstatic " << APIMacro
			       << " int64 ConnectHost(TFunctionRef<void*(const char*, const char*)> Resolve);\n\n";
			Source << "\nint64 " << LibraryClass
			       << "::ConnectHost(TFunctionRef<void*(const char*, const char*)> Resolve)\n{\n"
			       << "\tif (!IsInGameThread()) { return " << Errors.WrongThread << "; }\n"
			       << "\treturn UMF_" << Game << "_ConnectHost(Resolve);\n}\n\n";
			if (!Request.LifecycleArtifact.is_null())
			{
				for (const auto& [Id, Signature] : WorldProviders)
				{
					const auto& Type = Types.at(Id);
					const bool bSubsystem = WorldSubsystems.contains(Id);
					const auto ModParameter = bSubsystem ? "UModInstance* Mod" : "UModInstance& Mod";
					Header << "\t" << CppLiteral::LineDoc << " Acquires a provider for the active Mod instance.\n";
					if (bSubsystem)
					{
						Header << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|" << Plugin << "\")\n";
					}
					Header << "\tstatic " << APIMacro << " bool Acquire_" << Type << "(" << ModParameter << ", " << Type
					       << "& OutObject);\n\n";
					Source << "bool " << LibraryClass << "::Acquire_" << Type << "(" << ModParameter << ", " << Type
					       << "& OutObject)\n{\n\tOutObject = {};\n\tuint64 Context = 0;\n\tuint64 Object = 0;\n"
					       << "\tif (!IsInGameThread() || " << (bSubsystem ? "!IsValid(Mod) || " : "")
					       << "ConnectHost(&UModInstance::ResolveHostAPI) != 0) { return false; }\n"
					       << "\tif (!" << (bSubsystem ? "Mod->" : "Mod.") << "AcquireWorldAPI(FName(TEXT("
					       << CppLiteral::Literal(Id) << ")), TEXT(" << CppLiteral::Literal(Signature)
					       << "), Context, Object)) { return false; }\n"
					       << "\tOutObject = " << Type << "::FromNative(Context, Object);\n\treturn true;\n}\n\n";
				}
			}
		}
		for (const auto& [Id, Type] : PayloadViews)
		{
			Header << "\t" << CppLiteral::LineDoc << " Converts a callback-borrowed read-only object view.\n"
			       << "\tUFUNCTION(BlueprintPure, Category = \"Mod|Extension\")\n"
			       << "\tstatic " << APIMacro << " bool ProjectPayload_" << Type
			       << "(const FModPayloadObject& Payload, " << Type << "& OutObject);\n\n";
			Source << "\nbool " << LibraryClass << "::ProjectPayload_" << Type << "(const FModPayloadObject& Payload, "
			       << Type << "& OutObject)\n{\n\tOutObject = {};\n"
			       << "\tif (!IsInGameThread() || !Payload.Context || !Payload.Object || Payload.ViewId != FName(TEXT("
			       << CppLiteral::Literal(Id)
			       << ")) || ConnectHost(&UModInstance::ResolveHostAPI) != 0) { return false; }\n\tOutObject = " << Type
			       << "::FromNative(Payload.Context, Payload.Object);\n\treturn true;\n}\n";
		}
		for (const auto& [Id, Signature] : ServiceTypes)
		{
			const auto& Type = Types.at(Id);
			Header << "\t" << CppLiteral::LineDoc << " Binds a declared World service on the game thread.\n"
			       << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|Service\")\n"
			       << "\tstatic " << APIMacro << " bool AcquireService_" << Type
			       << "(UModInstance* Mod, FName ServiceId, " << Type << "& OutObject);\n\n";
			Source << "bool " << LibraryClass << "::AcquireService_" << Type << "(UModInstance* Mod, FName ServiceId, "
			       << Type << "& OutObject)\n{\n\tOutObject = {};\n\tuint64 Context = 0;\n\tuint64 Object = 0;\n"
			       << "\tif (!IsInGameThread() || !IsValid(Mod) || ConnectHost(&UModInstance::ResolveHostAPI) != 0) "
			          "{ return false; }\n"
			       << "\tif (!Mod->AcquireModService(ServiceId, FName(TEXT(" << CppLiteral::Literal(Id) << ")), TEXT("
			       << CppLiteral::Literal(Signature) << "), Context, Object)) { return false; }\n"
			       << "\tOutObject = " << Type << "::FromNative(Context, Object);\n\treturn true;\n}\n\n";
		}
		Source << "\n";
		for (const Json& API : Request.Contract.at("apis"))
		{
			if (API.at("shape") == "TypedMethod")
			{
				TypedMethodWriter::WriteTypedMethod(Header, Source, API, Types, Context, Outcome, LibraryClass,
				                                    APIMacro, Plugin, Errors, nullptr);
				continue;
			}
			const std::string Name = JsonDocument::Text(API, "name");
			const std::string Symbol = JsonDocument::Text(API.at("native"), "symbol");
			const bool bGetter = API.at("shape") == "ObjectGetter";
			const std::string Type = Types.at(JsonDocument::Text(API, bGetter ? "resultTypeId" : "targetTypeId"));
			const std::string Parameter = bGetter ? "" : JsonDocument::Text(API, "parameterName");
			Header << "\t" << CppLiteral::LineDoc
			       << " Invokes the bound API on the game thread; failure has an error pin.\n"
			       << "\tUFUNCTION(BlueprintCallable, Category = \"Mod|" << Plugin
			       << "\", meta = (DisplayName = " << CppLiteral::Literal(JsonDocument::Text(API, "displayName"))
			       << ", ExpandEnumAsExecs = \"Outcome\", Keywords = "
			       << CppLiteral::Literal(JsonDocument::Text(API, "id")) << "))\n"
			       << "\tstatic " << APIMacro << " void " << Name << "(";
			Source << "static_assert(std::is_same_v<decltype(&::" << Symbol << "), std::uint32_t (*)("
			       << "std::uint64_t, std::uint64_t, " << (bGetter ? "std::uint64_t*" : "float, float*")
			       << ")>, \"Generated native client ABI does not match ContextHandlesV1\");\n\n"
			       << "void " << LibraryClass << "::" << Name << "(";
			const std::string Signature =
			    bGetter ? Context + " Context, " + Type + "& Object, " + Outcome + "& Outcome, int64& ErrorCode)"
			            : Type + " Target, float " + Parameter + ", float& Value, " + Outcome +
			                  "& Outcome, int64& ErrorCode)";
			Header << Signature << ";\n\n";
			Source << Signature << "\n{\n\tOutcome = " << Outcome
			       << "::Failed;\n\tErrorCode = " << Errors.InvalidArgument << ";\n"
			       << (bGetter ? "\tObject = " + Type + "();\n" : "\tValue = 0.0f;\n")
			       << "\tif (!IsInGameThread())\n\t{\n\t\tErrorCode = " << Errors.WrongThread
			       << ";\n\t\treturn;\n\t}\n";
			if (bGetter)
			{
				Source << "\tif (Context.GetNativeContext() == 0 || Context.GetNativePlayerScope() == 0)\n\t{\n"
				       << "\t\treturn;\n\t}\n\tstd::uint64_t NativeObject = 0;\n"
				       << "\tconst std::uint32_t Status = ::" << Symbol
				       << "(static_cast<std::uint64_t>(Context.GetNativeContext()),\n"
				       << "\t\tstatic_cast<std::uint64_t>(Context.GetNativePlayerScope()), &NativeObject);\n"
				       << "\tErrorCode = static_cast<int64>(Status);\n"
				       << "\tif (Status == 0 && NativeObject == 0)\n\t{\n\t\tErrorCode = " << Errors.ObjectUnavailable
				       << ";\n\t\treturn;\n\t}\n"
				       << "\tif (Status == 0)\n\t{\n\t\tObject = " << Type
				       << "::FromNative(Context.GetNativeContext(), static_cast<uint64>(NativeObject));\n"
				       << "\t\tOutcome = " << Outcome << "::Succeeded;\n\t}\n}\n\n";
			}
			else
			{
				Source << "\tif (Target.GetNativeContext() == 0 || Target.GetNativeObject() == 0)\n\t{\n"
				       << "\t\treturn;\n\t}\n\tfloat NativeValue = 0.0f;\n"
				       << "\tconst std::uint32_t Status = ::" << Symbol
				       << "(static_cast<std::uint64_t>(Target.GetNativeContext()),\n"
				       << "\t\tstatic_cast<std::uint64_t>(Target.GetNativeObject()), " << Parameter
				       << ", &NativeValue);\n\tErrorCode = static_cast<int64>(Status);\n"
				       << "\tif (Status == 0)\n\t{\n\t\tValue = NativeValue;\n"
				       << "\t\tOutcome = " << Outcome << "::Succeeded;\n\t}\n}\n\n";
			}
		}
		Header << "};\n";
	}
	GeneratedFile::WriteSource(ModuleRoot / "Public" / (Plugin + "API.h"), Header.str());
	GeneratedFile::WriteSource(ModuleRoot / "Private" / (Plugin + "API.cpp"), Source.str());
	if (bHasBlueprintBehaviors)
	{
		WriteBlueprintBehaviors(Request.Contract, Plugin, APIMacro, ModuleRoot, Errors, bGameHost);
	}
	GeneratedFile::WriteSource(ModuleRoot / "Private" / (Module + "Module.cpp"),
	                           "// Copyright (c) 2026 Nelaric Contributors\n#include \"Modules/ModuleManager.h\"\n\n"
	                           "IMPLEMENT_MODULE(FDefaultModuleImpl, " +
	                               Module + ");\n");
	std::ostringstream Build;
	Build << "// Copyright (c) 2026 Nelaric Contributors\nusing System.IO;\nusing UnrealBuildTool;\n\n"
	      << "public class " << Module << " : ModuleRules\n{\n\tpublic " << Module
	      << "(ReadOnlyTargetRules Target) : base(Target)\n\t{\n"
	      << "\t\tPCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;\n"
	      << "\t\tPublicDependencyModuleNames.AddRange(new[] { \"Core\", \"CoreUObject\", \"Engine\"";
	for (const auto& Dependency : ExtraModules)
	{
		Build << ", " << CppLiteral::Literal(Dependency);
	}
	if (!Request.LifecycleArtifact.is_null())
	{
		Build << ", \"ModLoader\"";
	}
	Build << " });\n"
	      << "\t\tPublicIncludePaths.Add(Path.Combine(PluginDirectory, \"Source\", \"ThirdParty\", \"ModClient\", "
	         "\"Include\"));\n";
	Build << "\t\tPublicIncludePaths.Add(Path.Combine(PluginDirectory, \"Source\", \"ThirdParty\", "
	         "\"ModClient\", \"Include\", \"SDK\", \"Public\"));\n\t}\n}\n";
	GeneratedFile::WriteSource(ModuleRoot / (Module + ".Build.cs"), Build.str());
	Json Modules = Json::array({{{"Name", Module}, {"Type", "Runtime"}, {"LoadingPhase", "Default"}}});
	if (!bGameHost && !Request.LifecycleArtifact.is_null())
	{
		const Json& Artifact = Request.LifecycleArtifact;
		const std::string Export = Mod::BuildTool::File::ReadFile(
		    Mod::BuildTool::Path::PathFromUtf8(JsonDocument::Text(Artifact, "sourcePath")));
		const Json Projection = Json::parse(Export);
		JsonDocument::RequireFormat(Projection, "UMF.ModLifecycleExport", {1, 2, 3, 4});
		const Json& Declarations = Projection.at("declarations");
		const auto& Lifecycle = Request.Contract.at("modLifecycle");
		const bool bHasExtensions = Lifecycle.value("schemaVersion", 0) >= 2;
		if (Projection.at("schemaVersion") != Lifecycle.at("schemaVersion") || !Declarations.is_object() ||
		    Declarations.size() != (bStandaloneBehaviors ? 4
		                            : bHasExtensions     ? 3
		                                                 : 2))
		{
			throw std::runtime_error("The Mod lifecycle export does not match its SDK contract.");
		}
		// Match the game's /Script/ModLoader package for Blueprint DLC imports.
		const fs::path LifecycleModule = Directory / "Source" / "ModLoader";
		std::map<std::string, std::string> LifecycleIncludes{
		    {"ModInstance", "#include \"Engine/GameInstance.h\"\n#include \"UObject/Object.h\"\n"},
		    {"ModInstanceSubSystem", "#include \"ModInstance.h\"\n"}};
		if (bHasExtensions)
		{
			LifecycleIncludes.emplace("ModExtensionLibrary", "#include \"Kismet/BlueprintFunctionLibrary.h\"\n");
		}
		if (bStandaloneBehaviors)
		{
			LifecycleIncludes.emplace("ModBehavior", bMemberAPIs ? "#include \"ModExtensionLibrary.h\"\n"
			                                                       "#include \"UObject/Object.h\"\n"
			                                                     : "#include \"UObject/Object.h\"\n");
		}
		for (const auto& [Name, LifecycleHeaders] : LifecycleIncludes)
		{
			const std::string& Declaration = Declarations.at(Name).get_ref<const std::string&>();
			if (Declaration.empty() || Declaration.size() > 1024 * 1024)
			{
				throw std::runtime_error("Empty or oversized Mod lifecycle declaration: " + Name);
			}
			const std::string LifecycleHeader = "// Copyright (c) 2026 Nelaric Contributors\n"
			                                    "// Generated by MDT from the host's lifecycle export.\n"
			                                    "/"
			                                    "** @file " +
			                                    Name + ".h */\n#pragma once\n\n" + LifecycleHeaders + "\n#include \"" +
			                                    Name + ".generated.h\"\n\n" + Declaration;
			GeneratedFile::WriteSource(LifecycleModule / "Public" / (Name + ".h"), LifecycleHeader);
		}
		if (Request.Publication != SDKPublication::AuthorRelease)
		{
			Mod::BuildTool::File::WriteFileAtomically(
			    Mod::BuildTool::Path::ResolveGeneratedPath(Directory, JsonDocument::Text(Artifact, "relativePath")),
			    Export);
		}
		GeneratedFile::WriteSource(
		    LifecycleModule / "ModLoader.Build.cs",
		    "// Copyright (c) 2026 Nelaric Contributors\nusing UnrealBuildTool;\n\n"
		    "public class ModLoader : ModuleRules\n{\n\tpublic ModLoader(ReadOnlyTargetRules Target) : "
		    "base(Target)\n\t{\n\t\tPCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;\n"
		    "\t\tPublicDependencyModuleNames.AddRange(new[] { \"Core\", \"CoreUObject\", \"Engine\" });\n"
		    "\t}\n}\n");
		std::string ModuleSource = "// Copyright (c) 2026 Nelaric Contributors\n#include \"ModInstance.h\"\n"
		                           "#include \"Modules/ModuleManager.h\"\n\n"
		                           "IMPLEMENT_MODULE(FDefaultModuleImpl, ModLoader);\n";
		if (bStandaloneBehaviors)
		{
			ModuleSource += "\n#include \"ModBehavior.h\"\n#include \"Engine/World.h\"\n"
			                "UWorld* UModBehavior::GetWorld() const\n{\n"
			                "\treturn bReleased ? nullptr : Cast<UWorld>(GetOuter());\n}\n"
			                "void UModBehavior::ReleaseBehavior()\n{\n\tbReleased = true;\n}\n";
		}
		if (bMemberAPIs)
		{
			ModuleSource +=
			    "\nvoid UModBehavior::UnbindEvent(const FModExtensionToken&) {}\n"
			    "bool UModBehavior::ResolveBehaviorTarget(FName, const TCHAR*, uint64& Context, uint64& Object)\n"
			    "{\n\tContext = 0;\n\tObject = 0;\n\treturn false;\n}\n"
			    "bool UModBehavior::ResolveBehaviorArgument(UObject&, UModBehavior&, FName, const TCHAR*, "
			    "uint64& Context, uint64& Object)\n{\n\tContext = 0;\n\tObject = 0;\n\treturn false;\n}\n"
			    "UModBehavior* UModBehavior::MakeBoundBehavior(UClass*, UObject&, uint64, uint64, bool)"
			    " { return nullptr; }\n"
			    "UModBehavior* UModBehavior::WrapBehaviorResult(UClass*, uint64, uint64) { return nullptr; }\n"
			    "UModBehavior* UModBehavior::FindBoundBehavior(UClass*, UObject*, FName, FName, bool)"
			    " { return nullptr; }\n"
			    "int32 UModBehavior::BindBehaviorEvent(FName, const TCHAR*, FName, const FModBehaviorEvent&, "
			    "FModExtensionToken& Token) { Token = {}; return -1; }\n"
			    "UObject* UModBehavior::GetBehaviorOwner() const { return nullptr; }\n";
		}
		const auto& Instance = Declarations.at("ModInstance").get_ref<const std::string&>();
		if (Instance.find("GetWorld() const override;") != std::string::npos)
		{
			ModuleSource += "\nUWorld* UModInstance::GetWorld() const\n{\n"
			                "\tconst auto* Game = GetTypedOuter<UGameInstance>();\n"
			                "\treturn Game ? Game->GetWorld() : nullptr;\n}\n";
		}
		if (Instance.find("GetModId() const;") != std::string::npos)
		{
			ModuleSource += "\nFString UModInstance::GetModId() const\n{\n\treturn {};\n}\n";
		}
		if (Instance.find("AcquireWorldAPI(") != std::string::npos)
		{
			ModuleSource +=
			    "\nbool UModInstance::AcquireWorldAPI(FName, const TCHAR*, uint64& Context, uint64& Object)\n"
			    "{\n\tContext = 0;\n\tObject = 0;\n\treturn false;\n}\n";
		}
		if (Instance.find("AcquireModService(") != std::string::npos)
		{
			ModuleSource +=
			    "\nbool UModInstance::AcquireModService(FName, FName, const TCHAR*, uint64& Context, uint64& Object)\n"
			    "{\n\tContext = 0;\n\tObject = 0;\n\treturn false;\n}\n";
		}
		if (Instance.find("ResolveHostAPI(") != std::string::npos)
		{
			ModuleSource += "\nvoid* UModInstance::ResolveHostAPI(const char*, const char*)\n{\n\treturn nullptr;\n}\n";
		}
		if (bHasExtensions)
		{
			ModuleSource +=
			    "\n#include \"ModExtensionLibrary.h\"\n"
			    "int32 UModExtensionLibrary::RegisterModExtension(UModInstance*, FName, FName, FName, "
			    "EModExtensionStage, EModExtensionOperation, int32, const TArray<FString>&, "
			    "const TArray<FString>&, float, FModExtensionToken& Token)\n"
			    "{\n\tToken = {};\n\treturn -1;\n}\n"
			    "void UModExtensionLibrary::UnregisterModExtension(UModInstance*, const FModExtensionToken&) {}\n";
			const auto& ExtensionLibrary = Declarations.at("ModExtensionLibrary").get_ref<const std::string&>();
			if (bHasBlueprintBehaviors)
			{
				const std::string Owner = bStandaloneBehaviors ? "UObject" : "UModInstance";
				ModuleSource +=
				    "int32 UModExtensionLibrary::RegisterModBehavior(" + Owner +
				    "&, FName, const TCHAR*, FName, EModExtensionStage, FName) { return -1; }\n" +
				    "bool UModExtensionLibrary::GetModBehaviorSource(" + Owner +
				    "&, FName, const TCHAR*, FModPayloadObject& OutSource) { OutSource = {}; return false; }\n";
			}
			if (ExtensionLibrary.find("NextModHook(UObject*") != std::string::npos)
			{
				ModuleSource += "int32 UModExtensionLibrary::NextModHook(UObject*) { return -1; }\n";
			}
			else if (ExtensionLibrary.find("NextModHook(UModInstance*") != std::string::npos)
			{
				ModuleSource += "int32 UModExtensionLibrary::NextModHook(UModInstance*) { return -1; }\n";
			}
			if (ExtensionLibrary.find("ProvideModService(") != std::string::npos)
			{
				ModuleSource +=
				    "int32 UModExtensionLibrary::ProvideModService(UModInstance*, FName, FName, const FString&, "
				    "const FString&, FName, UObject*) { return -1; }\n"
				    "void UModExtensionLibrary::WithdrawModService(UModInstance*, FName) {}\n";
			}
			if (ExtensionLibrary.find("AcquireModService(") != std::string::npos)
			{
				ModuleSource +=
				    "bool UModExtensionLibrary::AcquireModService(UModInstance*, FName, FName, const FString&, "
				    "int64& Context, int64& Object)\n{\n\tContext = 0;\n\tObject = 0;\n\treturn false;\n}\n";
			}
		}
		GeneratedFile::WriteSource(LifecycleModule / "Private" / "ModLoaderModule.cpp", ModuleSource);
		Modules.push_back({{"Name", "ModLoader"}, {"Type", "Runtime"}, {"LoadingPhase", "Default"}});
	}
	Json Descriptor = {{"FileVersion", 3},
	                   {"Version", 1},
	                   {"VersionName", Request.Document.at("sdkVersion")},
	                   {"FriendlyName", Plugin},
	                   {"Description", "Generated typed authoring SDK."},
	                   {"Category", "Mod SDK"},
	                   {"CanContainContent", false},
	                   {"IsBetaVersion", true},
	                   {"Installed", false},
	                   {"EnabledByDefault", true},
	                   {"UMFSharedRuntimeModule", Module},
	                   {"Modules", Modules}};
	if (bGameHost)
	{
		Descriptor["Plugins"] = Json::array({{{"Name", "ModRuntime"}, {"Enabled", true}}});
	}
	Mod::BuildTool::File::WriteFileAtomically(Directory / (Plugin + ".uplugin"), Descriptor.dump(2) + "\n");
	if (bGameHost || Request.Publication != SDKPublication::AuthorRelease)
	{
		Mod::BuildTool::File::WriteFileAtomically(Directory / "Contract" / "SDKContract.json",
		                                          Request.Contract.dump(2) + "\n");
		if (!Request.ConnectionArtifact.is_null())
		{
			const fs::path SourcePath =
			    Mod::BuildTool::Path::PathFromUtf8(JsonDocument::Text(Request.ConnectionArtifact, "sourcePath"));
			const fs::path Destination = Mod::BuildTool::Path::ResolveGeneratedPath(
			    Directory, JsonDocument::Text(Request.ConnectionArtifact, "relativePath"));
			StageFiles::CopyFile(SourcePath, Destination);
		}
	}
	for (const Json& HeaderFile : Request.Headers)
	{
		const fs::path SourcePath = Mod::BuildTool::Path::PathFromUtf8(JsonDocument::Text(HeaderFile, "sourcePath"));
		const fs::path Destination =
		    Mod::BuildTool::Path::ResolveGeneratedPath(Directory / "Source" / "ThirdParty" / "ModClient" / "Include",
		                                               JsonDocument::Text(HeaderFile, "relativePath"));
		StageFiles::CopyFile(SourcePath, Destination);
	}
}
} // namespace Mod::SDKTool
